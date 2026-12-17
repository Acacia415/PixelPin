#include "ui/overlay/overlay_translate_layer.hpp"

#include <algorithm>

#include <QAbstractTextDocumentLayout>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QMetaObject>
#include <QPainter>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QPointer>
#include <QRectF>
#include <QTextDocument>
#include <QThread>

#include "ui/foundation/theme_manager.hpp"

namespace swooframe::ui {

namespace {

QImage imageView(const contracts::ImageBuffer& image) {
    return {image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888};
}

void drawSingleTranslatedBlock(
    QPainter& painter,
    const QRectF& targetWorldRect,
    const contracts::TranslatedBlock& block,
    const QString& fontFamily) {
    const QString text = QString::fromStdString(block.translatedText);
    if (text.trimmed().isEmpty() || targetWorldRect.isEmpty()) return;

    painter.save();
    painter.setClipRect(targetWorldRect, Qt::IntersectClip);
    painter.fillRect(targetWorldRect, QColor(QStringLiteral("#f8fafc")));

    QTextDocument document;
    document.setDocumentMargin(0);
    QFont font(fontFamily.isEmpty() ? QStringLiteral("Microsoft YaHei UI") : fontFamily);
    const int initialSize = std::clamp(static_cast<int>(targetWorldRect.height() * 0.7), 8, 40);
    for (int size = initialSize; size >= 6; --size) {
        font.setPixelSize(size);
        document.setDefaultFont(font);
        document.setPlainText(text);
        document.setTextWidth(targetWorldRect.width());
        if (document.size().height() <= targetWorldRect.height()) break;
    }
    painter.translate(targetWorldRect.topLeft());
    // This text belongs to the light image patch, independent of the application's palette.
    QAbstractTextDocumentLayout::PaintContext context;
    context.palette.setColor(QPalette::Text, QColor(27, 45, 68));
    context.clip = QRectF(QPointF{}, targetWorldRect.size());
    document.documentLayout()->draw(&painter, context);
    painter.restore();
}

}  // namespace

contracts::TranslateProviderKind parseTranslateProviderKind(const std::string& rawProvider) noexcept {
    if (rawProvider == "openai" || rawProvider == "ai") return contracts::TranslateProviderKind::OpenAiCompatible;
    if (rawProvider == "youdao") return contracts::TranslateProviderKind::YoudaoImage;
    if (rawProvider == "baidu") return contracts::TranslateProviderKind::BaiduImage;
    return contracts::TranslateProviderKind::LocalOllama;
}

contracts::ProxyConfig parseNetworkProxyConfig(const std::string& rawProxy) {
    const auto document = QJsonDocument::fromJson(QByteArray::fromStdString(rawProxy));
    if (document.isObject()) {
        const auto proxy = document.object();
        const int type = proxy.value("type").toInt();
        if (type == 2) return {contracts::ProxyMode::Direct, {}};
        if (type != 1 && type != 3) return {contracts::ProxyMode::System, {}};
        QUrl endpoint;
        endpoint.setScheme(type == 1 ? QStringLiteral("socks5") : QStringLiteral("http"));
        endpoint.setHost(proxy.value("host").toString());
        endpoint.setPort(proxy.value("port").toInt());
        endpoint.setUserName(proxy.value("username").toString());
        endpoint.setPassword(proxy.value("password").toString());
        return {type == 1 ? contracts::ProxyMode::Socks5 : contracts::ProxyMode::Http,
                endpoint.toEncoded().toStdString()};
    }
    if (rawProxy.empty() || rawProxy == "system") return {contracts::ProxyMode::System, {}};
    if (rawProxy == "direct" || rawProxy == "none") return {contracts::ProxyMode::Direct, {}};
    if (rawProxy.rfind("socks5://", 0) == 0) return {contracts::ProxyMode::Socks5, rawProxy};
    return {contracts::ProxyMode::Http, rawProxy};
}

QImage renderInPlaceTranslatedImage(
    const QImage& cleanSelectionImage,
    const std::vector<contracts::TranslatedBlock>& blocks,
    const QString& fontFamily) {
    if (cleanSelectionImage.isNull() || blocks.empty()) return cleanSelectionImage;
    // Windows text rasterization depends on the target format used by QPainter.
    QImage out = cleanSelectionImage.convertToFormat(QImage::Format_ARGB32);
    out.setDevicePixelRatio(1);
    QPainter painter(&out);
    const QRectF imgBounds(out.rect());
    for (const auto& blk : blocks) {
        const QRectF r = QRectF(blk.bounds.x, blk.bounds.y, blk.bounds.width, blk.bounds.height).intersected(imgBounds);
        if (!r.isEmpty()) drawSingleTranslatedBlock(painter, r, blk, fontFamily);
    }
    painter.end();
    out.setDevicePixelRatio(cleanSelectionImage.devicePixelRatio());
    return out;
}

bool hasRenderedTranslation(const QSize& source, const contracts::TranslationOutcome& outcome) {
    const auto& image = outcome.renderedImage;
    return image && !image->empty() && source == QSize(image->width(), image->height());
}

QImage renderTranslationOverlay(const QImage& source, const contracts::TranslationOutcome& outcome) {
    if (!hasRenderedTranslation(source.size(), outcome))
        return renderInPlaceTranslatedImage(source, outcome.blocks);
    auto result = imageView(*outcome.renderedImage).copy();
    result.setDevicePixelRatio(source.devicePixelRatio());
    return result;
}

OverlayTranslateLayer::OverlayTranslateLayer(
    contracts::ITranslatorService* translatorService,
    contracts::IOcrEngine* ocrEngine,
    QObject* parent)
    : QObject(parent) {
    setServices(translatorService, ocrEngine);
}

OverlayTranslateLayer::~OverlayTranslateLayer() {
    stopSource_.request_stop();
}

void OverlayTranslateLayer::setServices(
    contracts::ITranslatorService* translatorService,
    contracts::IOcrEngine* ocrEngine) {
    if (translatorService) {
        translator_ = translatorService;
        fallbackTranslator_.reset();
    } else {
        if (!fallbackTranslator_) fallbackTranslator_ = std::make_unique<fakes::FakeTranslatorService>();
        translator_ = fallbackTranslator_.get();
    }
    if (ocrEngine) {
        ocrEngine_ = ocrEngine;
        fallbackOcr_.reset();
    } else {
        if (!fallbackOcr_) fallbackOcr_ = std::make_unique<fakes::FakeOcrEngine>();
        ocrEngine_ = fallbackOcr_.get();
    }
}

void OverlayTranslateLayer::clear() {
    stopSource_.request_stop();
    stopSource_ = std::stop_source{};
    const bool hadContent = visible_ || hasTranslatedBlocks() || !statusMessage_.isEmpty();
    rendered_.reset();
    blocks_.clear();
    statusMessage_.clear();
    streamedUpdateCount_ = 0;
    visible_ = false;
    translating_ = false;
    fromCache_ = false;
    if (hadContent) emit translationUpdated();
}

void OverlayTranslateLayer::setVisibleOverlay(bool visible) {
    if (visible_ == visible) return;
    visible_ = visible;
    emit translationUpdated();
}

void OverlayTranslateLayer::beginSimulatedStream(const QString& fontFamily) {
    clear();
    fontFamily_ = fontFamily;
    visible_ = true;
    translating_ = true;
    statusMessage_ = QStringLiteral("译 · 流式回填中...");
    emit translationUpdated();
}

void OverlayTranslateLayer::applyStreamBlock(const contracts::TranslatedBlock& block) {
    visible_ = true;
    ++streamedUpdateCount_;
    bool updatedExisting = false;
    for (auto& existing : blocks_) {
        if (existing.blockIndex == block.blockIndex) {
            existing = block;
            updatedExisting = true;
            break;
        }
    }
    if (!updatedExisting) blocks_.push_back(block);
    emit blockStreamed(block);
    emit translationUpdated();
}

void OverlayTranslateLayer::finishSimulatedStream(bool ok, const QString& errorText) {
    translating_ = false;
    if (!ok) {
        statusMessage_ = errorText.isEmpty() ? QStringLiteral("翻译失败，已保留原图") : errorText;
        emit translationFailed(statusMessage_);
    } else {
        statusMessage_.clear();
        emit translationCompleted(fromCache_);
    }
    emit translationUpdated();
}

bool OverlayTranslateLayer::startInPlaceTranslation(
    const contracts::ImageBuffer& selectionBuffer,
    const contracts::SettingsData& settings) {
    if (selectionBuffer.empty() || !translator_) return false;
    stopSource_.request_stop();
    stopSource_ = std::stop_source{};

    rendered_.reset();
    blocks_.clear();
    streamedUpdateCount_ = 0;
    fontFamily_ = QString::fromStdString(settings.theme_font);
    visible_ = true;
    translating_ = true;
    fromCache_ = false;
    statusMessage_ = QStringLiteral("译 · 正在识别并流式翻译...");
    emit translationUpdated();

    const auto outcome = translateScreenshot(
        *translator_, ocrEngine_, selectionBuffer, settings,
        [self = QPointer<OverlayTranslateLayer>(this)](const contracts::TranslatedBlock& block) {
            if (!self) return;
            if (QThread::currentThread() == self->thread()) {
                self->applyStreamBlock(block);
            } else {
                QMetaObject::invokeMethod(self.data(), [self, block]() {
                    if (self) self->applyStreamBlock(block);
                }, Qt::QueuedConnection);
            }
        }, stopSource_.get_token());

    translating_ = false;
    if (!outcome.ok) {
        blocks_.clear();
        statusMessage_ = outcome.errorMessage.empty()
            ? QStringLiteral("翻译失败，已保留原图")
            : QString::fromStdString(outcome.errorMessage);
        emit translationFailed(statusMessage_);
        emit translationUpdated();
        return false;
    }

    if (blocks_.empty() && !outcome.blocks.empty()) {
        blocks_ = outcome.blocks;
    }
    if (hasRenderedTranslation({selectionBuffer.width(), selectionBuffer.height()}, outcome))
        rendered_ = outcome.renderedImage;
    fromCache_ = outcome.fromCache;
    statusMessage_.clear();
    emit translationCompleted(fromCache_);
    emit translationUpdated();
    return hasTranslatedBlocks();
}

void OverlayTranslateLayer::paintInPlaceBlocks(
    QPainter& worldPainter,
    const contracts::PixelRect& selection) const {
    if (!visible_ || !selection.isValid()) return;

    const QRectF selWorld(selection.x, selection.y, selection.width, selection.height);
    if (rendered_) {
        worldPainter.drawImage(selWorld, imageView(*rendered_));
        return;
    }
    for (const auto& blk : blocks_) {
        const QRectF wr = QRectF(selection.x + blk.bounds.x,
                                 selection.y + blk.bounds.y,
                                 blk.bounds.width,
                                 blk.bounds.height)
                              .intersected(selWorld);
        if (!wr.isEmpty()) {
            drawSingleTranslatedBlock(worldPainter, wr, blk, fontFamily_);
        }
    }

    if (translating_ || !statusMessage_.isEmpty()) {
        const QString badgeText = statusMessage_.isEmpty() ? QStringLiteral("译 · 流式回填中...") : statusMessage_;
        const QFont f = labelFont(8.5, true);
        const QFontMetrics fm(f);
        const qreal bw = std::min<qreal>(selWorld.width() - 8.0, fm.horizontalAdvance(badgeText) + 18.0);
        if (bw > 24.0 && selWorld.height() > 24.0) {
            const QRectF pill(selWorld.right() - bw - 6.0, selWorld.top() + 6.0, bw, 20.0);
            worldPainter.save();
            worldPainter.setRenderHint(QPainter::Antialiasing, true);
            worldPainter.setPen(Qt::NoPen);
            worldPainter.setBrush(translating_ ? QColor(22, 119, 255, 215) : QColor(185, 28, 28, 215));
            worldPainter.drawRoundedRect(pill, 5.0, 5.0);
            worldPainter.setFont(f);
            worldPainter.setPen(Qt::white);
            worldPainter.drawText(pill, Qt::AlignCenter, badgeText);
            worldPainter.restore();
        }
    }
}

contracts::ImageBuffer OverlayTranslateLayer::composeTranslatedSelection(
    const contracts::ImageBuffer& cleanSelectionBuffer,
    const contracts::PixelRect& /*selection*/) const {
    if (!visible_ || !hasTranslatedBlocks() || cleanSelectionBuffer.empty()) {
        return cleanSelectionBuffer;
    }
    if (rendered_ && rendered_->width() == cleanSelectionBuffer.width()
        && rendered_->height() == cleanSelectionBuffer.height()) return *rendered_;
    const QImage view(cleanSelectionBuffer.data(), cleanSelectionBuffer.width(),
                      cleanSelectionBuffer.height(), cleanSelectionBuffer.stride(), QImage::Format_RGBA8888);
    const auto rendered = renderInPlaceTranslatedImage(view, blocks_, fontFamily_).convertToFormat(QImage::Format_RGBA8888);
    return contracts::ImageBuffer::fromRaw(rendered.constBits(), rendered.width(), rendered.height(),
                                           static_cast<int>(rendered.bytesPerLine()));
}

}  // namespace swooframe::ui
