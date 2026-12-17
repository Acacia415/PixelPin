#include "ui/pin/pin_window.hpp"
#include "ui/foundation/ocr_application_language.hpp"
#include "ui/foundation/ocr_worker.hpp"
#include "ui/foundation/ocr_window_preferences.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QDialog>
#include <QScreen>
#include <QWindow>

#include "ui/pin/pin_live_window_mirror.hpp"

namespace swooframe::ui {

namespace {

QImage imageFromBuffer(const contracts::ImageBuffer& buf) {
    if (buf.empty()) return {};
    const QImage view(buf.data(), buf.width(), buf.height(), buf.stride(), QImage::Format_RGBA8888);
    return view.copy();
}

contracts::ImageBuffer bufferFromQImage(const QImage& img) {
    if (img.isNull()) return {};
    const QImage rgba = img.convertToFormat(QImage::Format_RGBA8888);
    contracts::ImageBuffer out(rgba.width(), rgba.height());
    for (int y = 0; y < rgba.height(); ++y) {
        std::memcpy(out.rowPtr(y), rgba.constScanLine(y), static_cast<std::size_t>(rgba.width()) * 4);
    }
    return out;
}

}  // namespace

PinWindow::PinWindow(
    const QImage& image,
    const contracts::SettingsData& settings,
    std::optional<contracts::PixelRect> originRect,
    QWidget* parent,
    std::span<const contracts::DisplayGeometry> displays)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      settings_(settings),
      baseImage_(image.isNull() ? QImage(64, 64, QImage::Format_RGBA8888) : image.copy()) {
    if (image.isNull()) baseImage_.fill(QColor(240, 244, 250, 255));
    initCommon();
    positionAtStart(originRect, displays);
    connect(this, &PinWindow::stateChanged, this, [this]() { archiveDirty_ = true; });
}

PinWindow::PinWindow(
    const contracts::ImageBuffer& buffer,
    const contracts::SettingsData& settings,
    std::optional<contracts::PixelRect> originRect,
    QWidget* parent)
    : PinWindow(imageFromBuffer(buffer), settings, originRect, parent) {}

PinWindow::~PinWindow() {
    delete taskbarPrompt_.data();
    if (!penetrationBar_.isNull()) {
        penetrationBar_->hide();
        penetrationBar_->deleteLater();
        penetrationBar_.clear();
    }
}

void PinWindow::initCommon() {
    setObjectName(QStringLiteral("pinWindow"));
    setWindowTitle(QStringLiteral("Swooframe 贴图"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setMouseTracking(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::OpenHandCursor);

    viewport_.opacityPercent = std::clamp(settings_.pin_default_opacity, 10, 100);
    viewport_.topmost = settings_.pin_default_topmost;
    ocr_.selectable = settings_.pin_default_text_selectable;
    setWindowOpacity(viewport_.opacityPercent / 100.0);
    if (!viewport_.topmost) setWindowFlag(Qt::WindowStaysOnTopHint, false);

    markup_ = new PinMarkupBridge(this, settings_, nullptr);
    connect(markup_, &PinMarkupBridge::markupChanged, this, [this]() { update(); });
    toast_ = new PinToastBadge(this);
    connect(this, &PinWindow::stateChanged, this, &PinWindow::updateStateTooltip);

    shadowTimer_.setInterval(kPinShadowFrameIntervalMs);
    connect(&shadowTimer_, &QTimer::timeout, this, [this]() {
        if (++shadowFrame_ >= kPinShadowEntranceFrames) shadowTimer_.stop();
        update();
    });

    rebuildTransformedImage();
    updateStateTooltip();
}

void PinWindow::applySettings(const contracts::SettingsData& settings) {
    if (closed_) return;
    settings_ = settings;
    if (!settings_.pin_show_lock_tips && pinTip_) pinTip_->hide();
    if (thumbnail_.collapsed && !settings_.pin_text_selectable_in_thumbnail) ocrLayer_.clearSelection();
    markup_->applySettings(settings);
    syncWindowChrome();
    if (viewport_.locked) setCursor(settings_.pin_lock_type & 1 ? Qt::ArrowCursor : Qt::OpenHandCursor);
    syncAuxiliaryBars();
    update();
}

void PinWindow::bindServices(
    contracts::IOcrEngine* ocrEngine,
    contracts::IAnnotationEngine* annotationEngine,
    contracts::IPinArchiveStore* archiveStore,
    contracts::ISettingsStore* settingsStore, bool runInitialOcr, std::unique_ptr<contracts::IAnnotationEngine> document,
    OcrWorker* worker, std::shared_ptr<const contracts::IImageCodec> imageCodec) {
    ocr_.cancel();
    ocr_.engine = ocrEngine;
    ocr_.worker = worker;
    archiveStore_ = archiveStore;
    settingsStore_ = settingsStore;
    imageCodec_ = std::move(imageCodec);
    if (document) markup_->canvas().adoptAnnotationDocument(std::move(document));
    else markup_->setAnnotationEngine(annotationEngine);
    markup_->canvas().bindMarkingServices(ocrEngine, settingsStore);
    if (runInitialOcr && ocr_.engine && ocr_.selectable && !isLiveWindowPin()) runSilentOcr();
}
void PinWindow::rebuildTransformedImage() {
    transformedImage_ = applyViewportImageTransform(
        displayImage_.isNull() ? baseImage_ : displayImage_,
        viewport_.rotationDeg, viewport_.flipHorizontal, viewport_.flipVertical);
    if (!grayscale_ && !inverted_ && brightness_ == 0) return;
    transformedImage_ = transformedImage_.convertToFormat(QImage::Format_RGBA8888);
    for (int y = 0; y < transformedImage_.height(); ++y) {
        auto* pixel = transformedImage_.scanLine(y);
        for (int x = 0; x < transformedImage_.width(); ++x, pixel += 4) {
            if (grayscale_) pixel[0] = pixel[1] = pixel[2] = qGray(pixel[0], pixel[1], pixel[2]);
            for (int i = 0; i < 3; ++i)
                pixel[i] = std::clamp((inverted_ ? 255 - pixel[i] : pixel[i]) + brightness_, 0, 255);
        }
    }
}

QRect PinWindow::contentRect() const noexcept {
    return QRect(kShadowMargin, kShadowMargin,
                 std::max(1, width() - kShadowMargin * 2),
                 std::max(1, height() - kShadowMargin * 2));
}

QRect PinWindow::globalContentRect() const noexcept {
    const QRect cr = contentRect();
    return QRect(pos() + cr.topLeft(), cr.size());
}

QRectF PinWindow::visibleSourceRect() const noexcept {
    if (thumbnail_.collapsed && !thumbnail_.sourceCropRect.isEmpty()) return thumbnail_.sourceCropRect;
    return QRectF(0.0, 0.0, std::max(1, transformedImage_.width()), std::max(1, transformedImage_.height()));
}

std::optional<QPointF> PinWindow::mapLocalToSource(const QPointF& localPos, bool clamp) const noexcept {
    const QRectF cr(contentRect());
    if (cr.isEmpty()) return std::nullopt;
    if (!clamp && !cr.contains(localPos)) return std::nullopt;
    const double px = clamp ? std::clamp(localPos.x(), cr.left(), cr.right()) : localPos.x();
    const double py = clamp ? std::clamp(localPos.y(), cr.top(), cr.bottom()) : localPos.y();
    const QRectF src = visibleSourceRect();
    return QPointF(src.left() + (px - cr.left()) * src.width() / cr.width(),
                   src.top() + (py - cr.top()) * src.height() / cr.height());
}

QPointF PinWindow::mapSourceToLocal(const QPointF& sourcePos) const noexcept {
    const QRectF cr(contentRect());
    const QRectF src = visibleSourceRect();
    if (cr.isEmpty() || src.isEmpty()) return cr.topLeft();
    return QPointF(cr.left() + (sourcePos.x() - src.left()) * cr.width() / src.width(),
                   cr.top() + (sourcePos.y() - src.top()) * cr.height() / src.height());
}

void PinWindow::setMarkupToolbarVisible(bool visible) {
    if (visible && thumbnail_.collapsed) setThumbnailCollapsed(false);
    if (visible && viewport_.clickThrough) setClickThrough(false);
    markup_->setToolbarVisible(visible);
    emit stateChanged();
}

bool PinWindow::isOcrLayerActive() const noexcept {
    if (!ocr_.selectable || viewport_.clickThrough || isLiveWindowPin() || markup_->isToolbarVisible()) return false;
    if (thumbnail_.collapsed && !settings_.pin_text_selectable_in_thumbnail) return false;
    return ocrLayer_.hasText() || !ocrLayer_.qrCodes().empty();
}

bool PinWindow::runSilentOcr(bool restart) {
    if (!ocr_.engine || transformedImage_.isNull() || closed_ || isLiveWindowPin()) return false;
    const qint64 imageKey = transformedImage_.cacheKey();
    if (ocr_.request && !restart && ocr_.imageKey == imageKey) return true;
    ocr_.cancel();
    ocrLayer_.setVerticalOrder(loadOcrWindowPreferences(settingsStore_).value("vertical_order").toInt());
    contracts::OcrOptions opts;
    opts.language = settings_.ocr_language;
    opts.applicationLanguage = ocrApplicationLanguage(settings_.app_language);
    opts.punctuationMode = -1;
    opts.detectQrCodes = settings_.capture_qrcode_detect > 0;
    auto input = bufferFromQImage(transformedImage_);
    if (ocr_.worker) {
        ocr_.imageKey = imageKey;
        ocr_.request = ocr_.worker->submit(*this, std::move(input), std::move(opts),
            [this, imageKey](contracts::OcrResult result) {
                ocr_.request.reset();
                if (closed_) return;
                if (transformedImage_.cacheKey() != imageKey) {
                    if (ocr_.selectable || ocr_.copyWhenReady) runSilentOcr();
                    return;
                }
                const bool copy = std::exchange(ocr_.copyWhenReady, false);
                if (!result.ok) {
                    if (copy) toast_->showToast(QStringLiteral("未能识别到可复制文字"));
                    return;
                }
                setOcrResult(result);
                if (copy) copyAllTextToClipboard();
            });
        return bool(ocr_.request);
    }
    const auto result = ocr_.engine->recognize(input, opts);
    if (result.ok) setOcrResult(result);
    return result.ok;
}

void PinWindow::setOcrResult(const contracts::OcrResult& result) {
    ocr_.cancel();
    ocrLayer_.setVerticalOrder(loadOcrWindowPreferences(settingsStore_).value("vertical_order").toInt());
    ocrLayer_.setOcrResult(result);
    ocr_.completed = result.ok;
    update();
}
void PinWindow::setTextSelectable(bool selectable) {
    if (ocr_.request || closed_ || isLiveWindowPin()) return;
    if (selectable && ocr_.completed && !ocrLayer_.hasText() && ocrLayer_.qrCodes().empty()) {
        showPinTip(QStringLiteral("未识别到文字"));
        return;
    }
    if (selectable && !ocr_.completed && ocr_.engine) {
        ocr_.selectable = true;
        showPinTip(QStringLiteral("正在识别文字..."));
        runSilentOcr();
        update();
        emit stateChanged();
        return;
    }
    if (ocr_.selectable == selectable) return;
    ocr_.selectable = selectable;
    if (!ocr_.selectable) ocrLayer_.clearSelection();
    update();
    emit stateChanged();
}

void PinWindow::attachLiveMirror(PinLiveWindowMirror* mirror) {
    liveMirror_ = mirror;
    if (mirror && mirror->hasNativeSource()) ocr_.selectable = false;
    update();
    emit stateChanged();
}

void PinWindow::detachLiveMirror(PinLiveWindowMirror* mirror) {
    if (liveMirror_ == mirror) {
        liveMirror_ = nullptr;
        if (mirror->hasNativeSource()) ocr_.selectable = settings_.pin_default_text_selectable;
        if (ocr_.engine && ocr_.selectable) runSilentOcr();
        update();
        emit stateChanged();
    }
}

void PinWindow::updateLiveFrame(const QImage& nextFrame) {
    if (nextFrame.isNull()) return;
    const bool sizeChanged = (nextFrame.size() != baseImage_.size());
    baseImage_ = nextFrame.copy();
    displayImage_ = {};
    rebuildTransformedImage();
    if (sizeChanged && !thumbnail_.collapsed) setZoom(viewport_.zoom);
    else update();
}

void PinWindow::setDisplayImage(const QImage& image) {
    if (!image.isNull() && image.size() != baseImage_.size()) return;
    displayImage_ = image.copy();
    rebuildTransformedImage();
    update();
    emit stateChanged();
}

QImage PinWindow::exportImage(bool forceOriginal) const {
    if (liveMirror_) {
        const QImage frame = liveMirror_->captureSource();
        if (!frame.isNull()) {
            if (forceOriginal || settings_.pin_export_original) return frame;
            return markup_->composeAnnotatedImage(applyViewportImageTransform(frame, viewport_.rotationDeg,
                viewport_.flipHorizontal, viewport_.flipVertical));
        }
    }
    if (forceOriginal || settings_.pin_export_original) return baseImage_;
    return markup_->composeAnnotatedImage(transformedImage_);
}

contracts::ImageBuffer PinWindow::exportImageBuffer(bool forceOriginal) const {
    return bufferFromQImage(exportImage(forceOriginal));
}

void PinWindow::setUserHidden(bool hidden) {
    if (userHidden_ == hidden) return;
    userHidden_ = hidden;
    archiveDirty_ = true;
}

void PinWindow::saveOpenArchive() {
    if (!archiveStore_ || closed_ || isLiveWindowPin() || !archiveDirty_) return;
    const auto id = archiveStore_->savePin(toArchiveItem());
    if (id.empty()) return;
    archiveId_ = QString::fromStdString(id);
    archiveDirty_ = false;
}

void PinWindow::closeEvent(QCloseEvent* event) {
    shadowTimer_.stop();
    ocr_.cancel();
    if (liveMirror_) {
        liveMirror_->stop();
        recordHistoryOnClose_ = false;
    }
    if (!penetrationBar_.isNull()) penetrationBar_->hide();
    markup_->setToolbarVisible(false);
    if (!closed_) {
        closed_ = true;
        dismissTaskbarPrompt();
        syncPinTip();
        const int historyLimit = settingsStore_ ? settingsStore_->current().pin_history_limit : settings_.pin_history_limit;
        if (recordHistoryOnClose_ && historyLimit > 0) {
            auto item = toArchiveItem();
            item.hidden = false;
            item.closedAtEpochNs = QDateTime::currentMSecsSinceEpoch() * 1'000'000;
            if (archiveStore_) item.id = archiveStore_->savePin(item, historyLimit);
            emit closedToArchive(item);
        } else if (archiveStore_ && !archiveId_.isEmpty()) {
            archiveStore_->removePin(archiveId_.toStdString());
        }
    }
    QWidget::closeEvent(event);
}

}  // namespace swooframe::ui
