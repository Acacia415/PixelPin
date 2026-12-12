#include "ui/foundation/settings_check_box.hpp"

#include <QPainter>
#include <QPainterPath>

#include "ui/foundation/dwm_glass_helper.hpp"

namespace pixelpin::ui {

SettingsCheckBox::SettingsCheckBox(const QString& label, QWidget* parent) : QCheckBox(label, parent) {}
QSize SettingsCheckBox::sizeHint() const {
    return {fontMetrics().horizontalAdvance(text()) + 24, qMax(22, fontMetrics().height())};
}

void SettingsCheckBox::paintEvent(QPaintEvent*) {
    const auto theme = window()->property("effectiveDarkMode");
    const bool dark = theme.isValid() ? theme.toBool() : isEffectiveAppDark();
    const auto enabled = isEnabled();
    const QColor blue(enabled ? "#3388ff" : (dark ? "#3b5984" : "#b4cbee"));
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal y = (height() - 15) / 2.0;
    p.setPen(QPen(isChecked() ? blue : QColor(dark ? "#5f6368" : "#c7c7c7"), 1));
    p.setBrush(isChecked() ? blue : QColor(dark ? "#2c2d31" : "white"));
    p.drawRoundedRect(QRectF(.5, y, 15, 15), 2, 2);
    if (isChecked()) {
        QPainterPath tick(QPointF(3.5, y + 7.5));
        tick.lineTo(6.5, y + 11);
        tick.lineTo(12, y + 4);
        p.setPen(QPen(Qt::white, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(tick);
    }
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#3388ff"), 1, Qt::DotLine));
        p.drawRoundedRect(QRectF(0, y - 2, 18, 19), 3, 3);
    }
    p.setPen(QColor(dark ? (enabled ? "#e8eaed" : "#757980") : (enabled ? "#202020" : "#999999")));
    p.drawText(QRectF(24, 0, width() - 24, height()), Qt::AlignLeft | Qt::AlignVCenter, text());
}

}  // namespace pixelpin::ui
