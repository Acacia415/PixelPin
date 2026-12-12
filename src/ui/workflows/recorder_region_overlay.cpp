#include "ui/workflows/recorder_hud_window.hpp"

#include <algorithm>

#include <QPainter>

namespace pixelpin::ui {

using contracts::RecorderState;

RecorderRegionOverlay::RecorderRegionOverlay(const QRect& targetLogicalRect, QWidget* parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint |
                       Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus) {
    setObjectName(QStringLiteral("recorderRegionOverlay"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setTargetLogicalRect(targetLogicalRect);
}

void RecorderRegionOverlay::setTargetLogicalRect(const QRect& targetLogicalRect) {
    setGeometry(targetLogicalRect.adjusted(-4, -4, 4, 4));
    update();
}

void RecorderRegionOverlay::setIdleColor(const QColor& accent) {
    if (accent.isValid()) accent_ = accent;
    update();
}

void RecorderRegionOverlay::setRecorderState(RecorderState state) {
    state_ = state;
    update();
}

void RecorderRegionOverlay::setCountdown(int remaining) {
    countdown_ = remaining;
    update();
}

void RecorderRegionOverlay::setCameraPipVisible(bool visible, bool mirrored) {
    showCameraPip_ = visible;
    mirrorCamera_ = mirrored;
    update();
}

void RecorderRegionOverlay::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor border = state_ == RecorderState::Recording ? QColor(QStringLiteral("#ef4444"))
        : state_ == RecorderState::Paused ? QColor(QStringLiteral("#f59e0b")) : accent_;
    painter.setPen(QPen(border, 2, Qt::DashLine));
    painter.setBrush(Qt::NoBrush);
    const QRectF inside = QRectF(rect()).adjusted(2, 2, -2, -2);
    painter.drawRect(inside);
    if (showCameraPip_ && inside.width() >= 60 && inside.height() >= 60) {
        const double side = std::min(96.0, std::min(inside.width(), inside.height()) - 24.0);
        const QRectF camera(inside.right() - side - 10, inside.bottom() - side - 10, side, side);
        painter.setBrush(QColor(15, 23, 42, 170));
        painter.setPen(QPen(Qt::white, 1.5));
        painter.drawEllipse(camera);
        painter.drawText(camera, Qt::AlignCenter, mirrorCamera_ ? QStringLiteral("摄像头\n镜像") : QStringLiteral("摄像头"));
    }
    if (countdown_ > 0) {
        const QRectF badge(inside.center() - QPointF(28, 28), QSizeF(56, 56));
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(QStringLiteral("#f7faff")));
        painter.drawEllipse(badge);
        painter.setPen(QColor(QStringLiteral("#2165b8")));
        painter.setFont(QFont(font().family(), 22, QFont::DemiBold));
        painter.drawText(badge, Qt::AlignCenter, QString::number(countdown_));
    }
}

}  // namespace pixelpin::ui
