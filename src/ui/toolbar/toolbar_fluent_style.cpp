#include "ui/toolbar/toolbar_fluent_style.hpp"

#include <QAbstractButton>
#include <QPainter>
#include <QPen>
#include <QRectF>

#include "ui/foundation/theme_manager.hpp"

namespace swooframe::ui {

QString subbarComboStylesheet(const UiSurfaceTokens& tokens) {
    ensureFoundationIconsInitialized();
    const QString arrow = tokens.dark
        ? QStringLiteral(":/swooframe/ui/icons/spin-down-light.svg")
        : QStringLiteral(":/swooframe/ui/icons/spin-down.svg");
    const QString base = QStringLiteral(
        "QComboBox {"
        "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 %1, stop:1 %2);"
        "  color: %3;"
        "  border: 1px solid %4;"
        "  border-radius: 5px;"
        "  padding: 1px 18px 1px 7px;"
        "}"
        "QComboBox:hover {"
        "  background: %5;"
        "  border-color: %6;"
        "}"
        "QComboBox:focus, QComboBox:on {"
        "  border-color: %7;"
        "}")
        .arg(colorToCssRgba(tokens.controlTop),
             colorToCssRgba(tokens.controlBottom),
             colorToCssRgba(tokens.textPrimary),
             colorToCssRgba(tokens.controlBorder),
             colorToCssRgba(tokens.controlHoverBg),
             colorToCssRgba(tokens.controlHoverBorder),
             colorToCssRgba(tokens.focusRing));

    const QString disabledAndArrow = QStringLiteral(
        "QComboBox:disabled {"
        "  background: %1;"
        "  border-color: %2;"
        "  color: %3;"
        "}"
        "QComboBox::drop-down {"
        "  subcontrol-origin: padding;"
        "  subcontrol-position: top right;"
        "  width: 16px;"
        "  border: 0;"
        "  background: transparent;"
        "}"
        "QComboBox::down-arrow {"
        "  image: url(\"%4\");"
        "  width: 8px;"
        "  height: 5px;"
        "}")
        .arg(colorToCssRgba(tokens.controlDisabledBg),
             colorToCssRgba(tokens.controlDisabledBorder),
             colorToCssRgba(tokens.textDisabled),
             arrow);

    const QString popup = QStringLiteral(
        "QComboBox QAbstractItemView {"
        "  background: %1;"
        "  color: %2;"
        "  border: 1px solid %3;"
        "  border-radius: 6px;"
        "  selection-background-color: %4;"
        "  selection-color: %5;"
        "  outline: 0;"
        "  padding: 3px;"
        "}"
        "QComboBox QAbstractItemView::item {"
        "  padding: 3px 8px;"
        "  border-radius: 4px;"
        "}"
        "QComboBox QAbstractItemView::item:hover {"
        "  background: %6;"
        "  color: %2;"
        "}"
        "QComboBox QAbstractItemView::item:selected {"
        "  background: %4;"
        "  color: %5;"
        "}"
        "QComboBox QAbstractItemView::item:disabled {"
        "  color: %7;"
        "}")
        .arg(colorToCssRgba(tokens.popupBg),
             colorToCssRgba(tokens.textPrimary),
             colorToCssRgba(tokens.popupBorder),
             colorToCssRgba(tokens.selectedBg),
             colorToCssRgba(tokens.selectedFg),
             colorToCssRgba(tokens.buttonHoverBg),
             colorToCssRgba(tokens.textDisabled));

    return base + disabledAndArrow + popup;
}

QString subbarSliderStylesheet(const UiSurfaceTokens& tokens) {
    return QStringLiteral(
        "QSlider {"
        "  background: transparent;"
        "}"
        "QSlider::groove:horizontal {"
        "  height: 4px;"
        "  border-radius: 2px;"
        "  background: %1;"
        "}"
        "QSlider::sub-page:horizontal {"
        "  height: 4px;"
        "  border-radius: 2px;"
        "  background: %2;"
        "}"
        "QSlider::add-page:horizontal {"
        "  height: 4px;"
        "  border-radius: 2px;"
        "  background: %1;"
        "}"
        "QSlider::handle:horizontal {"
        "  width: 13px;"
        "  height: 13px;"
        "  margin: -5px 0;"
        "  border-radius: 7px;"
        "  background: %3;"
        "  border: 1.5px solid %4;"
        "}"
        "QSlider::handle:horizontal:hover {"
        "  border-color: %5;"
        "}"
        "QSlider::handle:horizontal:pressed {"
        "  background: %6;"
        "  border-color: %6;"
        "}"
        "QSlider::handle:horizontal:disabled {"
        "  background: %7;"
        "  border-color: %8;"
        "}")
        .arg(colorToCssRgba(tokens.sliderTrack),
             colorToCssRgba(tokens.sliderFill),
             colorToCssRgba(tokens.sliderThumbBg),
             colorToCssRgba(tokens.sliderThumbBorder),
             colorToCssRgba(tokens.accentHover),
             colorToCssRgba(tokens.accent),
             colorToCssRgba(tokens.controlDisabledBg),
             colorToCssRgba(tokens.controlDisabledBorder));
}

QString watermarkPopupStylesheet(const UiSurfaceTokens& tokens) {
    return QStringLiteral(
        "QWidget#watermarkStylePopup {"
        "  background: %1;"
        "  border: 1px solid %2;"
        "  border-radius: 8px;"
        "}"
        "QLabel {"
        "  color: %3;"
        "  font-size: 12px;"
        "  background: transparent;"
        "}")
        .arg(colorToCssRgba(tokens.popupBg),
             colorToCssRgba(tokens.popupBorder),
             colorToCssRgba(tokens.textPrimary))
        + subbarSliderStylesheet(tokens);
}

QColor paintToolbarButtonState(
    QPainter& painter,
    const QAbstractButton& button,
    bool active,
    const UiSurfaceTokens& tokens,
    qreal inset,
    qreal radius) {
    const QRectF bounds = QRectF(button.rect()).adjusted(inset, inset, -inset, -inset);
    const bool enabled = button.isEnabled();
    const bool hovered = enabled && button.underMouse();
    const bool pressed = enabled && button.isDown();

    QColor bg(Qt::transparent);
    QColor border(Qt::transparent);
    QColor fg = tokens.iconPrimary;

    if (!enabled) {
        fg = tokens.iconDisabled;
    } else if (active) {
        bg = (pressed || hovered) ? tokens.selectedHoverBg : tokens.selectedBg;
        border = (pressed || hovered) ? tokens.selectedHoverBorder : tokens.selectedBorder;
        fg = tokens.selectedFg;
    } else if (pressed) {
        bg = tokens.buttonPressedBg;
        border = tokens.buttonPressedBorder;
    } else if (hovered) {
        bg = tokens.buttonHoverBg;
        border = tokens.buttonHoverBorder;
    }

    if (bg.alpha() > 0 || border.alpha() > 0) {
        painter.setBrush(bg.alpha() > 0 ? QBrush(bg) : Qt::NoBrush);
        painter.setPen(border.alpha() > 0 ? QPen(border, 1.0) : Qt::NoPen);
        painter.drawRoundedRect(bounds, radius, radius);
    }

    if (enabled && button.hasFocus()) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(tokens.focusRing, 1.4));
        painter.drawRoundedRect(bounds.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    }
    return fg;
}

}  // namespace swooframe::ui
