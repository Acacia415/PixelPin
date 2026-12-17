#include "ui/workflows/recorder_preview_windows.hpp"

#include <algorithm>

#include <QPainter>

#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {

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

void RecorderRegionOverlay::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor border = state_ == RecorderState::Recording ? QColor(QStringLiteral("#ef4444"))
        : state_ == RecorderState::Paused ? QColor(QStringLiteral("#f59e0b")) : accent_;
    painter.setPen(QPen(border, 2, Qt::DashLine));
    painter.setBrush(Qt::NoBrush);
    const QRectF inside = QRectF(rect()).adjusted(2, 2, -2, -2);
    painter.drawRect(inside);
    if (countdown_ > 0) {
        const QRectF badge(inside.center() - QPointF(28, 28), QSizeF(56, 56));
        painter.setPen(Qt::NoPen);
        const auto tokens = resolveWidgetSurfaceTokens(this);
        painter.setBrush(tokens.popupBg);
        painter.drawEllipse(badge);
        painter.setPen(tokens.textPrimary);
        painter.setFont(QFont(font().family(), 22, QFont::DemiBold));
        painter.drawText(badge, Qt::AlignCenter, QString::number(countdown_));
    }
}

}  // namespace swooframe::ui
