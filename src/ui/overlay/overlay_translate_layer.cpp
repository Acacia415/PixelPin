#include "ui/overlay/overlay_translate_layer.hpp"
#include "ui/foundation/ocr_application_language.hpp"

#include <algorithm>
#include <cstring>

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QMetaObject>
#include <QPainter>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QPen>
#include <QPointer>
#include <QRectF>
#include <QTextDocument>
#include <QTextOption>
#include <QThread>

#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

namespace {

void drawSingleTranslatedBlock(
    QPainter& painter,
    const QRectF& targetWorldRect,
    const contracts::TranslatedBlock& block,
    const QString& fontFamily) {
    const QString text = QString::fromStdString(block.translatedText).trimmed();
    if (text.isEmpty() || targetWorldRect.width() < 4.0 || targetWorldRect.height() < 4.0) return;

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setClipRect(targetWorldRect.adjusted(-1.0, -1.0, 1.0, 1.0));

    // Opaque light-slate cover card masks original foreign text directly in-place
    painter.setBrush(QColor(248, 250, 252, 248));
    if (block.isComplete) {
        painter.setPen(QPen(QColor(203, 213, 225, 190), 1.0));
    } else {
        painter.setPen(QPen(QColor(37, 99, 235, 215), 1.2, Qt::DashLine));
    }
    painter.drawRoundedRect(targetWorldRect, 3.0, 3.0);

    const QRectF inner = targetWorldRect.adjusted(3.0, 1.5, -3.0, -1.5);
    if (inner.width() >= 4.0 && inner.height() >= 4.0) {
        QTextDocument doc;
        doc.setDocumentMargin(0.0);
        QTextOption opt;
        opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        doc.setDefaultTextOption(opt);

        QFont font(fontFamily.isEmpty() ? QStringLiteral("Microsoft YaHei UI") : fontFamily);
        const int maxPx = std::clamp(static_cast<int>(inner.height() * 0.72), 8, 38);
        for (int px = maxPx; px >= 7; --px) {
            font.setPixelSize(px);
            doc.setDefaultFont(font);
            doc.setPlainText(text);
            doc.setTextWidth(inner.width());
            if (doc.size().height() <= inner.height() + 2.0 || px == 7) break;
        }

        painter.setClipRect(inner);
        painter.translate(inner.topLeft());
        doc.drawContents(&painter, QRectF(0.0, 0.0, inner.width(), inner.height()));
    }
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
    QImage out = cleanSelectionImage.convertToFormat(QImage::Format_RGBA8888);
    QPainter painter(&out);
    const QRectF imgBounds(out.rect());
    for (const auto& blk : blocks) {
        const QRectF r = QRectF(blk.bounds.x, blk.bounds.y, blk.bounds.width, blk.bounds.height).intersected(imgBounds);
        if (!r.isEmpty()) drawSingleTranslatedBlock(painter, r, blk, fontFamily);
    }
    return out;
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
    const bool hadContent = visible_ || !blocks_.empty() || !statusMessage_.isEmpty();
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

    blocks_.clear();
    streamedUpdateCount_ = 0;
    fontFamily_ = QString::fromStdString(settings.theme_font);
    visible_ = true;
    translating_ = true;
    fromCache_ = false;
    statusMessage_ = QStringLiteral("译 · 正在识别并流式翻译...");
    emit translationUpdated();

    contracts::TranslateRequest req;
    req.image = selectionBuffer;
    req.provider = parseTranslateProviderKind(settings.translate_provider);
    req.sourceLang = settings.translate_source_lang;
    req.targetLang = settings.translate_target_lang;
    req.fallbackLang = settings.translate_fallback_lang;
    req.enableFallback = settings.translate_enable_fallback;
    req.useVisionDirect = settings.ai_use_vision;
    req.apiBaseUrl = settings.ai_api_base_url;
    req.apiKey = settings.ai_api_key;
    req.modelName = (req.provider == contracts::TranslateProviderKind::LocalOllama)
        ? settings.local_model
        : settings.ai_model;
    if (req.provider == contracts::TranslateProviderKind::YoudaoImage) {
        req.appIdOrKey = settings.youdao_app_key;
        req.appSecret = settings.youdao_app_secret;
    } else if (req.provider == contracts::TranslateProviderKind::BaiduImage) {
        req.appIdOrKey = settings.baidu_app_id;
        req.appSecret = settings.baidu_app_secret;
    }
    req.proxy = parseNetworkProxyConfig(settings.network_proxy);

    if (!req.useVisionDirect && ocrEngine_
        && (req.provider == contracts::TranslateProviderKind::LocalOllama
            || req.provider == contracts::TranslateProviderKind::OpenAiCompatible)) {
        contracts::OcrOptions ocrOpts;
        ocrOpts.language = settings.ocr_language;
        ocrOpts.applicationLanguage = ocrApplicationLanguage(settings.app_language);
        ocrOpts.mergeParagraphs = true;
        ocrOpts.detectQrCodes = false;
        const auto ocrRes = ocrEngine_->recognize(selectionBuffer, ocrOpts, stopSource_.get_token());
        if (ocrRes.ok) req.precomputedOcr = ocrRes.paragraphs;
    }

    const contracts::TranslationOutcome outcome = translator_->translate(
        req,
        [self = QPointer<OverlayTranslateLayer>(this)](const contracts::TranslatedBlock& blk) {
            if (!self) return;
            if (QThread::currentThread() == self->thread()) {
                self->applyStreamBlock(blk);
            } else {
                QMetaObject::invokeMethod(
                    self.data(), [self, blk]() { if (self) self->applyStreamBlock(blk); }, Qt::QueuedConnection);
            }
        },
        stopSource_.get_token());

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
    fromCache_ = outcome.fromCache;
    statusMessage_.clear();
    emit translationCompleted(fromCache_);
    emit translationUpdated();
    return !blocks_.empty();
}

void OverlayTranslateLayer::paintInPlaceBlocks(
    QPainter& worldPainter,
    const contracts::PixelRect& selection) const {
    if (!visible_ || !selection.isValid()) return;

    const QRectF selWorld(selection.x, selection.y, selection.width, selection.height);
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
    if (!visible_ || blocks_.empty() || cleanSelectionBuffer.empty()) {
        return cleanSelectionBuffer;
    }
    const QImage view(cleanSelectionBuffer.data(), cleanSelectionBuffer.width(),
                      cleanSelectionBuffer.height(), cleanSelectionBuffer.stride(), QImage::Format_RGBA8888);
    const QImage rendered = renderInPlaceTranslatedImage(view, blocks_, fontFamily_);
    contracts::ImageBuffer out(rendered.width(), rendered.height());
    for (int y = 0; y < rendered.height(); ++y) {
        std::memcpy(out.rowPtr(y), rendered.constScanLine(y), static_cast<std::size_t>(rendered.width()) * 4);
    }
    return out;
}

}  // namespace pixelpin::ui
