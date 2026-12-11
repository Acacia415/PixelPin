#include "ui/pin/pin_viewport_transform.hpp"

#include <algorithm>
#include <cmath>

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QTransform>

#include "ui/foundation/theme_manager.hpp"
#include "ui/pin/pin_window.hpp"

namespace pixelpin::ui {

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
    const double safeDpr = std::max(0.5, dpr);
    const int oldContentW = std::max(1, currentFrame.width() - margin * 2);
    const int oldContentH = std::max(1, currentFrame.height() - margin * 2);
    const int newContentW = std::max(16, static_cast<int>(std::lround(transformedImageSize.width() * newZoom / safeDpr)));
    const int newContentH = std::max(16, static_cast<int>(std::lround(transformedImageSize.height() * newZoom / safeDpr)));

    const double rx = std::clamp((anchorLocal.x() - margin) / static_cast<double>(oldContentW), 0.0, 1.0);
    const double ry = std::clamp((anchorLocal.y() - margin) / static_cast<double>(oldContentH), 0.0, 1.0);

    const QPointF anchorGlobal(currentFrame.left() + anchorLocal.x(), currentFrame.top() + anchorLocal.y());
    const int newX = static_cast<int>(std::lround(anchorGlobal.x() - margin - rx * newContentW));
    const int newY = static_cast<int>(std::lround(anchorGlobal.y() - margin - ry * newContentH));
    return QRect(newX, newY, newContentW + margin * 2, newContentH + margin * 2);
}

QPoint placePinAuxiliaryBar(
    const QRect& pinGlobalContentRect,
    const QSize& barSize,
    const QRect& screenAvailableGeometry,
    int gap) noexcept {
    int x = pinGlobalContentRect.center().x() - barSize.width() / 2;
    int y = pinGlobalContentRect.top() - barSize.height() - gap;
    if (screenAvailableGeometry.isValid()) {
        if (y < screenAvailableGeometry.top()) {
            y = pinGlobalContentRect.bottom() + gap;
        }
        x = std::clamp(x, screenAvailableGeometry.left(),
                       std::max(screenAvailableGeometry.left(), screenAvailableGeometry.right() - barSize.width()));
        y = std::clamp(y, screenAvailableGeometry.top(),
                       std::max(screenAvailableGeometry.top(), screenAvailableGeometry.bottom() - barSize.height()));
    }
    return QPoint(x, y);
}

PinPenetrationBar::PinPenetrationBar(PinWindow* ownerPin)
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      pin_(ownerPin) {
    setObjectName(QStringLiteral("pinPenetrationBar"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setCursor(Qt::SizeAllCursor);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 5, 8, 5);
    row->setSpacing(8);

    auto* badge = new QLabel(QStringLiteral("穿透中"), this);
    badge->setFont(labelFont(9.0, true));
    badge->setStyleSheet(QStringLiteral("color: #15803d;"));
    row->addWidget(badge);

    slider_ = new QSlider(Qt::Horizontal, this);
    slider_->setFixedWidth(92);
    slider_->setRange(10, 100);
    slider_->setCursor(Qt::ArrowCursor);
    row->addWidget(slider_);

    percentLabel_ = new QLabel(QStringLiteral("50%"), this);
    percentLabel_->setFixedWidth(34);
    percentLabel_->setFont(labelFont(9.0));
    percentLabel_->setStyleSheet(QStringLiteral("color: #334155;"));
    row->addWidget(percentLabel_);

    exitButton_ = new QPushButton(QStringLiteral("取消穿透"), this);
    exitButton_->setCursor(Qt::PointingHandCursor);
    exitButton_->setFont(labelFont(9.0));
    exitButton_->setStyleSheet(QStringLiteral(
        "QPushButton { background: #1677ff; color: white; border: none; border-radius: 5px; padding: 3px 8px; }"
        "QPushButton:hover { background: #2984ff; }"));
    row->addWidget(exitButton_);

    connect(slider_, &QSlider::valueChanged, this, [this](int val) {
        percentLabel_->setText(QStringLiteral("%1%").arg(val));
        if (pin_) pin_->setPinOpacityPercent(val, false);
    });
    connect(exitButton_, &QPushButton::clicked, this, [this]() {
        if (pin_) pin_->setClickThrough(false);
    });
}

void PinPenetrationBar::syncFromPin() {
    if (!pin_) return;
    slider_->blockSignals(true);
    slider_->setValue(pin_->pinOpacityPercent());
    slider_->blockSignals(false);
    percentLabel_->setText(QStringLiteral("%1%").arg(pin_->pinOpacityPercent()));
}

void PinPenetrationBar::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(22, 163, 74, 150), 1.2));
    p.setBrush(QColor(250, 253, 250, 238));
    p.drawRoundedRect(QRectF(rect()).adjusted(0.6, 0.6, -0.6, -0.6), 8.0, 8.0);
}

void PinPenetrationBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = true;
        dragLastGlobal_ = event->globalPosition().toPoint();
        event->accept();
    }
}

void PinPenetrationBar::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) return;
    const QPoint now = event->globalPosition().toPoint();
    const QPoint delta = now - dragLastGlobal_;
    dragLastGlobal_ = now;
    move(pos() + delta);
    if (pin_) pin_->move(pin_->pos() + delta);
    event->accept();
}

void PinPenetrationBar::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = false;
        event->accept();
    }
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
    ocrCompleted_ = false;
    setZoom(viewport_.zoom);
    if (ocrEngine_ && textSelectable_ && !isLiveWindowPin()) runSilentOcr();
}

void PinWindow::toggleFlipHorizontal() {
    if (thumbnail_.collapsed) return;
    viewport_.flipHorizontal = !viewport_.flipHorizontal;
    rebuildTransformedImage();
    ocrLayer_.clear();
    ocrCompleted_ = false;
    update();
    emit stateChanged();
}

void PinWindow::toggleFlipVertical() {
    if (thumbnail_.collapsed) return;
    viewport_.flipVertical = !viewport_.flipVertical;
    rebuildTransformedImage();
    ocrLayer_.clear();
    ocrCompleted_ = false;
    update();
    emit stateChanged();
}

void PinWindow::resetViewportTransform() {
    if (thumbnail_.collapsed) setThumbnailCollapsed(false);
    viewport_.rotationDeg = 0;
    viewport_.flipHorizontal = false;
    viewport_.flipVertical = false;
    rebuildTransformedImage();
    setPinOpacityPercent(100, false);
    setZoom(1.0);
    toast_->showToast(QStringLiteral("已重置 100%"), 900);
}

void PinWindow::setBorderRadius(double radiusPx) {
    viewport_.borderRadius = std::clamp(radiusPx, 0.0, 32.0);
    update();
    emit stateChanged();
}

void PinWindow::setAlwaysOnTop(bool topmost) {
    if (viewport_.topmost == topmost) return;
    const bool vis = isVisible();
    viewport_.topmost = topmost;
    setWindowFlag(Qt::WindowStaysOnTopHint, topmost);
    if (vis) show();
    emit stateChanged();
}

void PinWindow::setLocked(bool locked) {
    if (viewport_.locked == locked) return;
    viewport_.locked = locked;
    if (settings_.pin_show_lock_tips) {
        toast_->showToast(locked ? QStringLiteral("已锁定贴图 (Ctrl+L 解锁)") : QStringLiteral("已解锁贴图"));
    }
    update();
    emit stateChanged();
}

void PinWindow::setClickThrough(bool enabled) {
    if (viewport_.clickThrough == enabled) return;
    const bool vis = isVisible();
    viewport_.clickThrough = enabled;
    setAttribute(Qt::WA_TransparentForMouseEvents, enabled);
    setWindowFlag(Qt::WindowTransparentForInput, enabled);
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

}  // namespace pixelpin::ui
