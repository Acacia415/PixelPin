#include "ui/pin/pin_window.hpp"
#include "ui/foundation/ocr_application_language.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QScreen>
#include <QWindow>

#include "ui/pin/pin_live_window_mirror.hpp"
#include "ui/pin/pin_multi_selection.hpp"
#include "ui/pin/pin_title_bar.hpp"

namespace pixelpin::ui {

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
    if (!penetrationBar_.isNull()) {
        penetrationBar_->hide();
        penetrationBar_->deleteLater();
        penetrationBar_.clear();
    }
}

std::unique_ptr<PinWindow> PinWindow::fromArchiveItem(
    const contracts::PinArchiveItem& item,
    const contracts::SettingsData& settings) {
    auto win = std::make_unique<PinWindow>(item.image, settings);
    if (item.screenBounds.isValid()) {
        const QPoint archivedCenter(item.screenBounds.x + item.screenBounds.width / 2,
                                    item.screenBounds.y + item.screenBounds.height / 2);
        if (auto* screen = QApplication::screenAt(archivedCenter); screen && win->windowHandle()) {
            win->windowHandle()->setScreen(screen);
            win->dpr_ = std::max(0.1, screen->devicePixelRatio());
        }
    }
    win->archiveId_ = QString::fromStdString(item.id);
    win->groupId_ = item.groupId.empty() ? QStringLiteral("default") : QString::fromStdString(item.groupId);
    win->setPinTitle(QString::fromStdString(item.title));
    win->setAlwaysOnTop(item.topmost);
    win->setPinOpacityPercent(item.opacityPercent, false);
    const int steps = (((item.rotationDeg / 90) % 4) + 4) % 4;
    for (int i = 0; i < steps; ++i) win->rotateBy90(true);
    win->setZoom(item.scale);
    if (item.screenBounds.isValid()) {
        win->move(item.screenBounds.x - kShadowMargin, item.screenBounds.y - kShadowMargin);
    }
    if (item.thumbnailCollapsed) win->setThumbnailCollapsed(true);
    win->userHidden_ = item.hidden;
    win->archiveDirty_ = item.closedAtEpochNs.has_value();
    return win;
}

void PinWindow::initCommon() {
    setObjectName(QStringLiteral("pinWindow"));
    setWindowTitle(QStringLiteral("PixelPin 贴图"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setMouseTracking(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::OpenHandCursor);

    viewport_.opacityPercent = std::clamp(settings_.pin_default_opacity, 10, 100);
    viewport_.topmost = settings_.pin_default_topmost;
    viewport_.borderRadius = 6.0;
    viewport_.shadowEntrance = 0.25;
    textSelectable_ = settings_.pin_default_text_selectable;
    setWindowOpacity(viewport_.opacityPercent / 100.0);
    if (!viewport_.topmost) setWindowFlag(Qt::WindowStaysOnTopHint, false);

    markup_ = new PinMarkupBridge(this, settings_, nullptr);
    connect(markup_, &PinMarkupBridge::markupChanged, this, [this]() { update(); });
    toast_ = new PinToastBadge(this);

    shadowTimer_.setInterval(16);
    connect(&shadowTimer_, &QTimer::timeout, this, [this]() {
        viewport_.shadowEntrance = std::min(1.0, viewport_.shadowEntrance + 0.25);
        if (viewport_.shadowEntrance >= 1.0) shadowTimer_.stop();
        update();
    });

    rebuildTransformedImage();
}

void PinWindow::applySettings(const contracts::SettingsData& settings) {
    if (closed_) return;
    settings_ = settings;
    markup_->applySettings(settings);
    syncWindowChrome();
    if (!settings_.pin_show_lock_tips) toast_->hide();
    if (viewport_.locked) setCursor(settings_.pin_lock_type & 1 ? Qt::ArrowCursor : Qt::OpenHandCursor);
    syncAuxiliaryBars();
    update();
}

void PinWindow::bindServices(
    contracts::IOcrEngine* ocrEngine,
    contracts::IAnnotationEngine* annotationEngine,
    contracts::IPinArchiveStore* archiveStore,
    contracts::ISettingsStore* settingsStore, bool runInitialOcr, std::unique_ptr<contracts::IAnnotationEngine> document) {
    ocrEngine_ = ocrEngine;
    archiveStore_ = archiveStore;
    settingsStore_ = settingsStore;
    if (document) markup_->canvas().adoptAnnotationDocument(std::move(document));
    else markup_->setAnnotationEngine(annotationEngine);
    markup_->canvas().bindMarkingServices(ocrEngine, settingsStore);
    if (runInitialOcr && ocrEngine_ && textSelectable_ && !isLiveWindowPin()) runSilentOcr();
}
void PinWindow::rebuildTransformedImage() {
    transformedImage_ = applyViewportImageTransform(
        baseImage_, viewport_.rotationDeg, viewport_.flipHorizontal, viewport_.flipVertical);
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
    if (!textSelectable_ || isLiveWindowPin() || markup_->isToolbarVisible()) return false;
    if (thumbnail_.collapsed && !settings_.pin_text_selectable_in_thumbnail) return false;
    return ocrLayer_.hasText() || !ocrLayer_.qrCodes().empty();
}

bool PinWindow::runSilentOcr() {
    if (!ocrEngine_ || transformedImage_.isNull()) return false;
    contracts::OcrOptions opts;
    opts.language = settings_.ocr_language;
    opts.applicationLanguage = ocrApplicationLanguage(settings_.app_language);
    opts.removeSpaces = settings_.ocr_remove_spaces;
    opts.detectQrCodes = settings_.capture_qrcode_detect > 0;
    const contracts::OcrResult res = ocrEngine_->recognize(bufferFromQImage(transformedImage_), opts);
    if (!res.ok) return false;
    setOcrResult(res);
    return true;
}

void PinWindow::setOcrResult(const contracts::OcrResult& result) {
    ocrLayer_.setOcrResult(result);
    ocrCompleted_ = result.ok;
    update();
}
void PinWindow::setTextSelectable(bool selectable) {
    if (textSelectable_ == selectable) return;
    textSelectable_ = selectable;
    if (!textSelectable_) ocrLayer_.clearSelection();
    else if (!ocrCompleted_ && ocrEngine_ && !isLiveWindowPin()) runSilentOcr();
    update();
    emit stateChanged();
}

void PinWindow::attachLiveMirror(PinLiveWindowMirror* mirror) {
    liveMirror_ = mirror;
    if (mirror && mirror->hasNativeSource()) textSelectable_ = false;
    update();
    emit stateChanged();
}

void PinWindow::detachLiveMirror(PinLiveWindowMirror* mirror) {
    if (liveMirror_ == mirror) {
        liveMirror_ = nullptr;
        if (mirror->hasNativeSource()) textSelectable_ = settings_.pin_default_text_selectable;
        if (ocrEngine_ && textSelectable_) runSilentOcr();
        update();
        emit stateChanged();
    }
}

void PinWindow::updateLiveFrame(const QImage& nextFrame) {
    if (nextFrame.isNull()) return;
    const bool sizeChanged = (nextFrame.size() != baseImage_.size());
    baseImage_ = nextFrame.copy();
    rebuildTransformedImage();
    if (sizeChanged && !thumbnail_.collapsed) setZoom(viewport_.zoom);
    else update();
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

contracts::PinArchiveItem PinWindow::toArchiveItem() const {
    contracts::PinArchiveItem item;
    item.id = archiveId_.toStdString();
    item.groupId = groupId_.isEmpty() ? "default" : groupId_.toStdString();
    item.title = pinTitle_.toStdString();
    const QRect gcr = globalContentRect();
    item.screenBounds = {gcr.x(), gcr.y(), gcr.width(), gcr.height()};
    item.scale = viewport_.zoom;
    item.opacityPercent = viewport_.opacityPercent;
    item.rotationDeg = viewport_.rotationDeg;
    item.topmost = viewport_.topmost;
    item.thumbnailCollapsed = thumbnail_.collapsed;
    item.createdAtEpochMs = QDateTime::currentMSecsSinceEpoch();
    item.hidden = userHidden_;
    const auto raster = exportImage();
    item.image = bufferFromQImage(settings_.pin_export_original || item.rotationDeg == 0
        ? raster : raster.transformed(QTransform().rotate(-item.rotationDeg)));
    return item;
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

void PinWindow::syncAuxiliaryBars() {
    if (auto* bar = findChild<PinTitleBar*>(QStringLiteral("pinTitleBar"), Qt::FindDirectChildrenOnly)) bar->sync();
    if (markup_) markup_->syncToolbarPlacement();
    if (viewport_.clickThrough && isVisible() && settings_.pin_through_toolbar) {
        if (penetrationBar_.isNull()) penetrationBar_ = new PinPenetrationBar(this);
        penetrationBar_->syncFromPin();
        penetrationBar_->adjustSize();
        const QRect gcr = globalContentRect();
        QScreen* scr = QApplication::screenAt(gcr.center());
        if (!scr) scr = QApplication::primaryScreen();
        const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
        penetrationBar_->move(placePinAuxiliaryBar(gcr, penetrationBar_->size(), avail, 8));
        penetrationBar_->show();
        penetrationBar_->raise();
    } else if (!penetrationBar_.isNull()) {
        penetrationBar_->hide();
    }
}

void PinWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (viewport_.shadowEntrance < 1.0) shadowTimer_.start();
    syncWindowChrome();
    syncAuxiliaryBars();
}

void PinWindow::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    if (!isVisible()) {
        PinMultiSelection::instance().remove(*this);
        syncAuxiliaryBars();
    }
}

void PinWindow::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) syncAuxiliaryBars();
    if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
        const auto mods = settings_.pin_mouse_multi_select & 0xFFFF0000;
        const bool holding = mods && (QApplication::queryKeyboardModifiers().toInt() & mods) == mods;
        PinMultiSelection::instance().recordActive(*this, holding);
    }
}

void PinWindow::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    archiveDirty_ = true;
    syncAuxiliaryBars();
}

void PinWindow::closeEvent(QCloseEvent* event) {
    if (liveMirror_) {
        liveMirror_->stop();
        recordHistoryOnClose_ = false;
    }
    if (!penetrationBar_.isNull()) penetrationBar_->hide();
    markup_->setToolbarVisible(false);
    if (!closed_) {
        closed_ = true;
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

}  // namespace pixelpin::ui
