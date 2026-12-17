#include "ui/foundation/settings_check_box.hpp"

#include <QPainter>
#include <QPainterPath>

#include "ui/foundation/ui_theme_tokens.hpp"

namespace swooframe::ui {

SettingsCheckBox::SettingsCheckBox(const QString& label, QWidget* parent) : QCheckBox(label, parent) {}

QSize SettingsCheckBox::sizeHint() const {
    return {fontMetrics().horizontalAdvance(text()) + 24, qMax(22, fontMetrics().height())};
}

void SettingsCheckBox::paintEvent(QPaintEvent*) {
    const UiSurfaceTokens t = resolveWidgetSurfaceTokens(this);
    const bool enabled = isEnabled();
    const bool checked = isChecked();
    const bool hovered = enabled && underMouse();

    QColor checkedFill = t.navSelectedBg;
    if (!enabled) {
        checkedFill = compositeColorOver(QColor(t.accent.red(), t.accent.green(), t.accent.blue(), 110), t.windowSolid);
    } else if (hovered) {
        checkedFill = t.accentHover;
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal y = (height() - 15) / 2.0;
    const QRectF box(0.5, y, 15.0, 15.0);
    if (checked) {
        p.setPen(QPen(checkedFill, 1.0));
        p.setBrush(checkedFill);
    } else {
        p.setPen(QPen(enabled ? (hovered ? t.controlHoverBorder : t.checkUncheckedBorder) : t.controlDisabledBorder, 1.0));
        p.setBrush(enabled ? (hovered ? t.controlHoverBg : t.checkUncheckedBg) : t.controlDisabledBg);
    }
    p.drawRoundedRect(box, 3.5, 3.5);

    if (checked) {
        QPainterPath tick(QPointF(3.5, y + 7.5));
        tick.lineTo(6.5, y + 11.0);
        tick.lineTo(12.0, y + 4.0);
        p.setPen(QPen(enabled ? t.navSelectedFg : t.textDisabled, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(tick);
    }
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(t.focusRing, 1.4));
        p.drawRoundedRect(QRectF(0.5, y - 2.0, 17.5, 19.0), 4.5, 4.5);
    }
    p.setPen(enabled ? t.textPrimary : t.textDisabled);
    p.drawText(QRectF(24, 0, width() - 24, height()), Qt::AlignLeft | Qt::AlignVCenter, text());
}

}  // namespace swooframe::ui
