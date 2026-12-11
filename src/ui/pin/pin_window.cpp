#include "ui/pin/pin_window.hpp"
#include "ui/foundation/ocr_application_language.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>

#include "ui/foundation/theme_manager.hpp"
#include "ui/pin/pin_live_window_mirror.hpp"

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
    QWidget* parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      settings_(settings),
      baseImage_(image.isNull() ? QImage(64, 64, QImage::Format_RGBA8888) : image.copy()) {
    if (image.isNull()) baseImage_.fill(QColor(240, 244, 250, 255));
    initCommon(originRect);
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
    auto win = std::make_unique<PinWindow>(item.image, settings, item.screenBounds);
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

void PinWindow::initCommon(std::optional<contracts::PixelRect> originRect) {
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

    QScreen* scr = QApplication::primaryScreen();
    dpr_ = scr ? std::max(1.0, scr->devicePixelRatio()) : 1.0;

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
    const int cw = std::max(16, static_cast<int>(std::lround(transformedImage_.width() / dpr_)));
    const int ch = std::max(16, static_cast<int>(std::lround(transformedImage_.height() / dpr_)));
    resize(cw + kShadowMargin * 2, ch + kShadowMargin * 2);
    if (originRect.has_value() && originRect->isValid()) {
        move(static_cast<int>(std::lround(originRect->x / dpr_)) - kShadowMargin,
             static_cast<int>(std::lround(originRect->y / dpr_)) - kShadowMargin);
    }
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
    markup_->canvas().bindAutoMosaicServices(ocrEngine, settingsStore);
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
    update();
    emit stateChanged();
}

void PinWindow::detachLiveMirror(PinLiveWindowMirror* mirror) {
    if (liveMirror_ == mirror) {
        liveMirror_ = nullptr;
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

void PinWindow::setPinTitle(const QString& title) {
    pinTitle_ = title.trimmed();
    setWindowTitle(pinTitle_.isEmpty() ? QStringLiteral("PixelPin 贴图") : pinTitle_);
    update();
    emit stateChanged();
}

QImage PinWindow::exportImage(bool forceOriginal) const {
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
    markup_->syncToolbarPlacement();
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
    syncAuxiliaryBars();
}

void PinWindow::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    archiveDirty_ = true;
    syncAuxiliaryBars();
}

void PinWindow::closeEvent(QCloseEvent* event) {
    if (liveMirror_) liveMirror_->stop();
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

void PinWindow::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, viewport_.zoom < 2.0);
    const QRectF cr(contentRect());
    const double rad = thumbnail_.collapsed ? 10.0 : viewport_.borderRadius;

    if (settings_.pin_show_shadow) {
        QColor shadowBase(0, 0, 0, static_cast<int>(38 * viewport_.shadowEntrance));
        if (viewport_.clickThrough) {
            QColor tc(QString::fromStdString(settings_.pin_through_shadow_color));
            if (tc.isValid()) { shadowBase = tc; shadowBase.setAlpha(46); }
        }
        for (int i = 4; i >= 1; --i) {
            const qreal sp = i * 2.4 * viewport_.shadowEntrance;
            QColor lc = shadowBase; lc.setAlpha(shadowBase.alpha() / i);
            p.setPen(Qt::NoPen); p.setBrush(lc);
            p.drawRoundedRect(cr.adjusted(-sp, -sp + 1.5, sp, sp + 2.5), rad + sp * 0.5, rad + sp * 0.5);
        }
    }

    QPainterPath clip;
    clip.addRoundedRect(cr, rad, rad);
    p.save();
    p.setClipPath(clip);
    p.drawImage(cr, transformedImage_, visibleSourceRect());
    markup_->paintMarkup(p, cr, visibleSourceRect(), transformedImage_);
    if (isOcrLayerActive()) ocrLayer_.paintOverlay(p, cr, visibleSourceRect(), true);
    if (!pinTitle_.isEmpty() || isLiveWindowPin()) {
        const QString cap = isLiveWindowPin()
            ? (pinTitle_.isEmpty() ? QStringLiteral("LIVE · 动态窗口") : (QStringLiteral("LIVE · ") + pinTitle_))
            : pinTitle_;
        const QRectF banner(cr.left(), cr.top(), cr.width(), 22.0);
        p.fillRect(banner, QColor(15, 23, 42, 155));
        p.setFont(labelFont(8.5, true));
        p.setPen(Qt::white);
        p.drawText(banner.adjusted(8.0, 0.0, -8.0, 0.0), Qt::AlignVCenter | Qt::AlignLeft, cap);
    }
    p.restore();

    QColor borderCol(15, 23, 42, 50);
    qreal borderW = 1.0;
    if (viewport_.locked) {
        QColor lc(QString::fromStdString(settings_.pin_lock_color));
        borderCol = lc.isValid() ? lc : QColor(255, 152, 0);
        borderW = 1.8;
    } else if (thumbnail_.collapsed) {
        borderCol = QColor(22, 119, 255, 175);
        borderW = 1.6;
    }
    p.setPen(QPen(borderCol, borderW));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(cr, rad, rad);
}

}  // namespace pixelpin::ui
