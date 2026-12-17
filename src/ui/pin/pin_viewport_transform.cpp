#include "ui/pin/pin_viewport_transform.hpp"

#include <algorithm>
#include <cmath>

#include <QPainter>
#include <QTransform>

#include "ui/foundation/theme_manager.hpp"
#include "ui/pin/pin_window.hpp"

namespace swooframe::ui {

QImage applyViewportImageTransform(
    const QImage& base,
    int rotationDeg,
    bool flipHorizontal,
    bool flipVertical) {
    if (base.isNull()) return base;
    QImage out = base;
    if (flipHorizontal || flipVertical) {
        out = out.mirrored(flipHorizontal, flipVertical);
    }
    const int normRot = ((rotationDeg % 360) + 360) % 360;
    if (normRot != 0) {
        QTransform tf;
        tf.rotate(normRot);
        out = out.transformed(tf, Qt::SmoothTransformation);
    }
    return out;
}

double computeNextWheelZoom(
    double currentZoom,
    int wheelDelta,
    int stepPercent,
    int fineStepPercent,
    bool fineMode) noexcept {
    if (wheelDelta == 0) return currentZoom;
    const int pct = std::max(1, fineMode ? fineStepPercent : stepPercent);
    const double steps = static_cast<double>(wheelDelta) / 120.0;
    const double next = currentZoom + steps * pct / 100.0;
    return next;
}

QRect computeZoomedPinGeometry(
    const QRect& currentFrame,
    const QPointF& anchorLocal,
    double /*oldZoom*/,
    double newZoom,
    const QSize& transformedImageSize,
    double dpr,
    int margin) noexcept {
    const double safeDpr = std::max(0.1, dpr);
    const int oldContentW = std::max(1, currentFrame.width() - margin * 2);
    const int oldContentH = std::max(1, currentFrame.height() - margin * 2);
    const int newContentW = std::max(1, static_cast<int>(std::nearbyint(transformedImageSize.width() * newZoom / safeDpr)));
    const int newContentH = std::max(1, static_cast<int>(std::nearbyint(transformedImageSize.height() * newZoom / safeDpr)));

    const double rx = std::clamp((anchorLocal.x() - margin) / static_cast<double>(oldContentW), 0.0, 1.0);
    const double ry = std::clamp((anchorLocal.y() - margin) / static_cast<double>(oldContentH), 0.0, 1.0);

    const QPointF anchorGlobal(currentFrame.left() + anchorLocal.x(), currentFrame.top() + anchorLocal.y());
    const auto newPos = (anchorGlobal - QPointF(margin + rx * newContentW, margin + ry * newContentH)).toPoint();
    return QRect(newPos, QSize(newContentW + margin * 2, newContentH + margin * 2));
}

PinToastBadge::PinToastBadge(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("pinToastBadge"));
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    hideTimer_.setSingleShot(true);
    connect(&hideTimer_, &QTimer::timeout, this, &QWidget::hide);
    hide();
}

void PinToastBadge::showToast(const QString& text, int durationMs) {
    text_ = text;
    const QFont f = labelFont(9.5, true);
    const QFontMetrics fm(f);
    const int w = std::max(72, fm.horizontalAdvance(text_) + 24);
    resize(w, 28);
    if (parentWidget()) {
        move((parentWidget()->width() - width()) / 2, std::max(8, (parentWidget()->height() - height()) / 2));
    }
    show();
    raise();
    update();
    if (durationMs > 0) hideTimer_.start(durationMs);
}

void PinToastBadge::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(255, 255, 255, 65), 1.0));
    p.setBrush(QColor(18, 23, 31, 208));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 7.0, 7.0);
    p.setFont(labelFont(9.5, true));
    p.setPen(Qt::white);
    p.drawText(rect(), Qt::AlignCenter, text_);
}

double PinWindow::clampZoom(double zoom) const noexcept {
    const double largestSide = std::max(1, std::max(transformedImage_.width(), transformedImage_.height()));
    const double pixels = std::max(1.0, double(transformedImage_.width()) * transformedImage_.height());
    const double maximum = std::min({8.0, 8192.0 / largestSide, std::sqrt(16'000'000.0 / pixels)});
    return std::clamp(zoom, std::min(0.05, maximum), maximum);
}

void PinWindow::setZoom(double newZoom, std::optional<QPointF> anchorLocal) {
    const double clamped = clampZoom(newZoom);
    const QPointF anchor = anchorLocal.value_or(QRectF(contentRect()).center());
    if (thumbnail_.collapsed) {
        applyThumbnailGeometry(scalePinThumbnail(thumbnail_.sourceCropRect, QRectF(contentRect()), pos(),
            anchor, transformedImage_.size(), clamped, dpr_, settings_.pin_thumbnail_zoom_mode == 1));
    } else {
        const QRect nextGeom = computeZoomedPinGeometry(
            geometry(), anchor, viewport_.zoom, clamped, transformedImage_.size(), dpr_, kShadowMargin);
        viewport_.zoom = clamped;
        setGeometry(nextGeom);
    }
    syncAuxiliaryBars();
    update();
    emit stateChanged();
}

void PinWindow::setPinOpacityPercent(int percent, bool showToastHint) {
    const int clamped = std::clamp(percent, 10, 100);
    if (viewport_.opacityPercent == clamped) return;
    viewport_.opacityPercent = clamped;
    setWindowOpacity(clamped / 100.0);
    if (!penetrationBar_.isNull()) penetrationBar_->syncFromPin();
    if (showToastHint) toast_->showToast(QStringLiteral("不透明度 %1%").arg(clamped), 900);
    update();
    emit stateChanged();
}

void PinWindow::rotateBy90(bool clockwise) {
    if (thumbnail_.collapsed) return;
    viewport_.rotationDeg = (((viewport_.rotationDeg + (clockwise ? 90 : -90)) % 360) + 360) % 360;
    rebuildTransformedImage();
    ocrLayer_.clear();
    ocr_.completed = false;
    setZoom(viewport_.zoom);
    if (ocr_.engine && ocr_.selectable && !isLiveWindowPin()) runSilentOcr();
}

void PinWindow::toggleFlipHorizontal() {
    if (thumbnail_.collapsed) return;
    viewport_.flipHorizontal = !viewport_.flipHorizontal;
    rebuildTransformedImage();
    ocrLayer_.clear();
    ocr_.completed = false;
    update();
    emit stateChanged();
}

void PinWindow::toggleFlipVertical() {
    if (thumbnail_.collapsed) return;
    viewport_.flipVertical = !viewport_.flipVertical;
    rebuildTransformedImage();
    ocrLayer_.clear();
    ocr_.completed = false;
    update();
    emit stateChanged();
}

void PinWindow::resetViewportTransform() {
    if (thumbnail_.collapsed) setThumbnailCollapsed(false);
    brightness_ = 0;
    inverted_ = grayscale_ = false;
    viewport_.rotationDeg = 0;
    viewport_.flipHorizontal = false;
    viewport_.flipVertical = false;
    rebuildTransformedImage();
    setPinOpacityPercent(100, false);
    setZoom(1.0);
    toast_->showToast(QStringLiteral("已重置 100%"), 900);
}

void PinWindow::setBorderRadius(double radiusPx) {
    viewport_.borderRadius = std::isfinite(radiusPx) ? std::max(0.0, radiusPx) : 0.0;
    update();
    emit stateChanged();
}

void PinWindow::setLocked(bool locked) {
    if (viewport_.locked == locked) return;
    viewport_.locked = locked;
    mouse_.draggingWindow = false;
    mouse_.resizeEdges = {};
    mouse_.lockDragPending = false;
    setCursor(locked && (settings_.pin_lock_type & 1) ? Qt::ArrowCursor : Qt::OpenHandCursor);
    showLockTip();
    update();
    emit stateChanged();
}

void PinWindow::setClickThrough(bool enabled) {
    if (viewport_.clickThrough == enabled) return;
    const bool vis = isVisible();
    viewport_.clickThrough = enabled;
    mouse_.draggingWindow = false;
    mouse_.resizeEdges = {};
    ocrLayer_.endSelection();
    setAttribute(Qt::WA_TransparentForMouseEvents, enabled);
    const auto flags = Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus;
    setWindowFlags(enabled ? windowFlags() | flags : windowFlags() & ~flags);
    if (enabled) {
        if (markup_->isToolbarVisible()) markup_->setToolbarVisible(false);
        const int maxThrough = std::clamp(settings_.pin_through_opacity, 10, 100);
        if (viewport_.opacityPercent > maxThrough) {
            opacityBeforePenetration_ = viewport_.opacityPercent;
            setPinOpacityPercent(maxThrough, false);
        }
    } else if (opacityBeforePenetration_.has_value()) {
        const int restore = *opacityBeforePenetration_;
        opacityBeforePenetration_.reset();
        setPinOpacityPercent(restore, false);
    }
    if (vis) show();
    syncAuxiliaryBars();
    update();
    emit stateChanged();
}

}  // namespace swooframe::ui
