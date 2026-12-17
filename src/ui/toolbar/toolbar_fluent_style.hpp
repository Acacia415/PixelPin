#pragma once

#include <QColor>
#include <QString>

#include "ui/foundation/ui_theme_tokens.hpp"

class QAbstractButton;
class QPainter;

namespace swooframe::ui {

[[nodiscard]] QString subbarComboStylesheet(const UiSurfaceTokens& tokens);
[[nodiscard]] QString subbarSliderStylesheet(const UiSurfaceTokens& tokens);
[[nodiscard]] QString watermarkPopupStylesheet(const UiSurfaceTokens& tokens);

[[nodiscard]] QColor paintToolbarButtonState(
    QPainter& painter,
    const QAbstractButton& button,
    bool active,
    const UiSurfaceTokens& tokens,
    qreal inset = 2.0,
    qreal radius = 6.0);

}  // namespace swooframe::ui
