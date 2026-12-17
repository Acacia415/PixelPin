#pragma once

#include <cstdint>
#include <optional>

#include <QColor>
#include <QString>

class QPalette;
class QWidget;

namespace swooframe::ui {

enum class GlassSurfaceRole : uint8_t {
    Window = 0,
    Card = 1,
    OverlayPanel = 2
};

struct UiSurfaceTokens {
    bool dark = false;
    bool frosted = true;
    bool highContrast = false;

    QColor accent;
    QColor accentHover;
    QColor focusRing;

    QColor windowTop;
    QColor windowBottom;
    QColor windowGlow;
    QColor windowSolid;

    QColor panelTop;
    QColor panelBottom;
    QColor panelBorder;
    QColor panelInnerSheen;
    QColor panelOuterEdge;

    QColor cardTop;
    QColor cardBottom;
    QColor cardBorder;
    QColor cardInnerSheen;

    QColor sidebarBg;
    QColor sidebarBorder;
    QColor rowSeparator;
    QColor toolbarSeparator;

    QColor textPrimary;
    QColor textSecondary;
    QColor textDisabled;
    QColor iconPrimary;
    QColor iconMuted;
    QColor iconDisabled;

    QColor buttonHoverBg;
    QColor buttonHoverBorder;
    QColor buttonPressedBg;
    QColor buttonPressedBorder;

    QColor selectedBg;
    QColor selectedFg;
    QColor selectedBorder;
    QColor selectedHoverBg;
    QColor selectedHoverBorder;

    QColor navSelectedBg;
    QColor navSelectedHoverBg;
    QColor navSelectedPressedBg;
    QColor navSelectedFg;

    QColor controlTop;
    QColor controlBottom;
    QColor controlBorder;
    QColor controlHoverBg;
    QColor controlHoverBorder;
    QColor controlPressedBg;
    QColor controlDisabledBg;
    QColor controlDisabledBorder;

    QColor popupBg;
    QColor popupBorder;
    QColor scrollHandle;

    QColor sliderTrack;
    QColor sliderFill;
    QColor sliderThumbBg;
    QColor sliderThumbBorder;

    QColor dangerBg;
    QColor dangerHoverBg;
    QColor dangerPressedBg;
    QColor dangerFg;

    QColor checkUncheckedBg;
    QColor checkUncheckedBorder;
};

[[nodiscard]] bool isSystemHighContrastEnabled() noexcept;
[[nodiscard]] bool isReducedMotionPreferred(
    std::optional<bool> systemAnimationsOverride = std::nullopt,
    std::optional<bool> highContrastOverride = std::nullopt) noexcept;
[[nodiscard]] int resolveTransitionDurationMs(
    int preferredMs,
    std::optional<bool> reducedMotionOverride = std::nullopt,
    std::optional<bool> highContrastOverride = std::nullopt) noexcept;

[[nodiscard]] QColor compositeColorOver(const QColor& foreground, const QColor& background) noexcept;
[[nodiscard]] double relativeLuminance(const QColor& color) noexcept;
[[nodiscard]] double contrastRatio(const QColor& first, const QColor& second) noexcept;
[[nodiscard]] QString colorToCssRgba(const QColor& color);

[[nodiscard]] UiSurfaceTokens deriveSurfaceTokens(
    const QColor& accentColor = {},
    bool dark = false,
    bool frosted = true,
    std::optional<bool> highContrastOverride = std::nullopt,
    const QPalette* systemPaletteOverride = nullptr);

[[nodiscard]] UiSurfaceTokens resolveWidgetSurfaceTokens(
    const QWidget* widget = nullptr,
    std::optional<bool> darkOverride = std::nullopt,
    const QString& effectOverride = {},
    const QColor& accentOverride = {});

}  // namespace swooframe::ui
