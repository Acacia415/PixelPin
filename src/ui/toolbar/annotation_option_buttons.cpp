#include "ui/toolbar/annotation_subbar.hpp"

#include <algorithm>
#include <cmath>

#include <QPainter>
#include <QPen>

#include "ui/foundation/theme_manager.hpp"

namespace pixelpin::ui {

SubPillButton::SubPillButton(const QString& label, QWidget* parent, bool checkablePill)
    : QAbstractButton(parent), label_(label), checkablePill_(checkablePill) {
    setText(label_);
    setAccessibleName(label_);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    setIconScale(1.0);
}

void SubPillButton::setIconScale(double scale) {
    scale_ = std::clamp(scale, 0.7, 1.5);
    setFont(labelFont(std::max(8.0, std::round(9.0 * scale_))));
    const int w = std::max(static_cast<int>(std::lround(38.0 * scale_)),
                           fontMetrics().horizontalAdvance(label_) + static_cast<int>(std::lround(14.0 * scale_)));
    setFixedSize(w, static_cast<int>(std::lround(24.0 * scale_)));
    update();
}

void SubPillButton::setLabel(const QString& label) {
    if (label_ == label) return;
    label_ = label;
    setText(label_);
    setAccessibleName(label_);
    setIconScale(scale_);
}

void SubPillButton::setSelectedState(bool selected) {
    if (selected_ != selected) {
        selected_ = selected;
        update();
    }
}

void SubPillButton::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QColor fg;
    if (checkablePill_ && selected_) {
        painter.setPen(QPen(QColor(QStringLiteral("#bfd7ff")), 1.0));
        painter.setBrush(QColor(QStringLiteral("#e8f2ff")));
        fg = QColor(QLatin1StringView(kToolbarAccentBlueHex));
    } else {
        painter.setPen(QPen(QColor(QStringLiteral("#e5e7eb")), 1.0));
        painter.setBrush(QColor(underMouse() ? QStringLiteral("#f3f4f6") : QStringLiteral("#ffffff")));
        fg = QColor(QStringLiteral("#303133"));
    }
    painter.drawRoundedRect(r, 5.0, 5.0);
    painter.setFont(font());
    painter.setPen(fg);
    painter.drawText(r, Qt::AlignCenter, label_);
}

SizeDotButton::SizeDotButton(int index, double dotRadius, const QString& tip, QWidget* parent)
    : QAbstractButton(parent), index_(index), dotRadius_(dotRadius) {
    setToolTip(tip);
    setAccessibleName(tip);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    setFixedSize(24, 24);
}

void SizeDotButton::setIconScale(double scale) {
    scale_ = std::clamp(scale, 0.7, 1.5);
    const int side = static_cast<int>(std::lround(24.0 * scale_));
    setFixedSize(side, side);
    update();
}

void SizeDotButton::setSelectedState(bool selected) {
    if (selected_ != selected) { selected_ = selected; update(); }
}

void SizeDotButton::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    if (selected_) {
        painter.setPen(QPen(QColor(QStringLiteral("#bfd7ff")), 1.0));
        painter.setBrush(QColor(QStringLiteral("#e8f2ff")));
        painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 5.0, 5.0);
    } else if (underMouse()) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(QStringLiteral("#f2f3f5")));
        painter.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 5.0, 5.0);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(selected_ ? QColor{QLatin1StringView(kToolbarAccentBlueHex)} : QColor(QStringLiteral("#595959")));
    const qreal r = dotRadius_ * scale_;
    painter.drawEllipse(QPointF(width() * 0.5, height() * 0.5), r, r);
}

ColorSwatchButton::ColorSwatchButton(const QColor& color, QWidget* parent)
    : QAbstractButton(parent), color_(color) {
    setToolTip(QStringLiteral("颜色 %1").arg(color_.name()));
    setAccessibleName(toolTip());
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    setFixedSize(22, 24);
}

void ColorSwatchButton::setIconScale(double scale) {
    scale_ = std::clamp(scale, 0.7, 1.5);
    setFixedSize(static_cast<int>(std::lround(22.0 * scale_)), static_cast<int>(std::lround(24.0 * scale_)));
    update();
}

void ColorSwatchButton::setSelectedState(bool selected) {
    if (selected_ != selected) { selected_ = selected; update(); }
}

void ColorSwatchButton::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QPointF c(width() * 0.5, height() * 0.5);
    if (selected_) {
        painter.setPen(QPen(QColor{QLatin1StringView(kToolbarAccentBlueHex)}, 1.6));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(c, 9.2 * scale_, 9.2 * scale_);
    }
    const QColor border = (color_.lightnessF() > 0.85f) ? QColor(QStringLiteral("#c0c4cc")) : color_.darker(115);
    painter.setPen(QPen(border, 1.0));
    painter.setBrush(color_);
    painter.drawEllipse(c, 6.6 * scale_, 6.6 * scale_);
}

}  // namespace pixelpin::ui
