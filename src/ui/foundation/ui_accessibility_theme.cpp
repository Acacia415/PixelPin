#include "ui/foundation/ui_theme_tokens.hpp"

#include <QApplication>
#include <QPalette>
#include <QWidget>

#include "ui/foundation/dwm_glass_helper.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace pixelpin::ui {

UiSurfaceTokens buildHighContrastSurfaceTokens(const QPalette& pal, bool dark) {
    UiSurfaceTokens t;
    t.dark = dark;
    t.frosted = false;
    t.highContrast = true;

    const QColor win = pal.color(QPalette::Window);
    const QColor base = pal.color(QPalette::Base);
    const QColor btn = pal.color(QPalette::Button);
    const QColor text = pal.color(QPalette::WindowText);
    const QColor btnText = pal.color(QPalette::ButtonText);
    const QColor hi = pal.color(QPalette::Highlight);
    const QColor hiText = pal.color(QPalette::HighlightedText);
    const QColor disText = pal.color(QPalette::Disabled, QPalette::Text);

    t.accent = hi;
    t.accentHover = hi;
    t.focusRing = contrastRatio(hi, win) >= 3.0 ? hi : text;

    t.windowTop = win;
    t.windowBottom = win;
    t.windowGlow = QColor(0, 0, 0, 0);
    t.windowSolid = win;

    t.panelTop = win;
    t.panelBottom = win;
    t.panelBorder = text;
    t.panelInnerSheen = QColor(0, 0, 0, 0);
    t.panelOuterEdge = text;

    t.cardTop = base;
    t.cardBottom = base;
    t.cardBorder = text;
    t.cardInnerSheen = QColor(0, 0, 0, 0);

    t.sidebarBg = win;
    t.sidebarBorder = text;
    t.rowSeparator = text;
    t.toolbarSeparator = text;

    t.textPrimary = text;
    t.textSecondary = text;
    t.textDisabled = disText;
    t.iconPrimary = btnText;
    t.iconMuted = btnText;
    t.iconDisabled = disText;

    t.buttonHoverBg = hi;
    t.buttonHoverBorder = text;
    t.buttonPressedBg = hi;
    t.buttonPressedBorder = text;

    t.selectedBg = hi;
    t.selectedFg = hiText;
    t.selectedBorder = text;
    t.selectedHoverBg = hi;
    t.selectedHoverBorder = hiText;

    t.navSelectedBg = hi;
    t.navSelectedHoverBg = hi;
    t.navSelectedPressedBg = hi;
    t.navSelectedFg = hiText;

    t.controlTop = btn;
    t.controlBottom = btn;
    t.controlBorder = text;
    t.controlHoverBg = hi;
    t.controlHoverBorder = text;
    t.controlPressedBg = hi;
    t.controlDisabledBg = win;
    t.controlDisabledBorder = disText;

    t.popupBg = base;
    t.popupBorder = text;
    t.scrollHandle = text;

    t.sliderTrack = base;
    t.sliderFill = hi;
    t.sliderThumbBg = hiText;
    t.sliderThumbBorder = text;

    t.dangerBg = hi;
    t.dangerHoverBg = hi;
    t.dangerPressedBg = hi;
    t.dangerFg = hiText;

    t.checkUncheckedBg = base;
    t.checkUncheckedBorder = text;
    return t;
}

bool isSystemHighContrastEnabled() noexcept {
#ifdef _WIN32
    if (QApplication::instance() && QGuiApplication::platformName() == QStringLiteral("offscreen")) {
        return false;
    }
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    if (::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) != FALSE) {
        return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }
#endif
    return false;
}

bool isReducedMotionPreferred(
    std::optional<bool> systemAnimationsOverride, std::optional<bool> highContrastOverride) noexcept {
    if (highContrastOverride.value_or(isSystemHighContrastEnabled())) {
        return true;
    }
    if (systemAnimationsOverride.has_value()) {
        return !*systemAnimationsOverride;
    }
#ifdef _WIN32
    BOOL enabled = TRUE;
    if (::SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) != FALSE) {
        return enabled == FALSE;
    }
#endif
    return true;
}

int resolveTransitionDurationMs(
    int preferredMs, std::optional<bool> reducedMotionOverride, std::optional<bool> highContrastOverride) noexcept {
    if (preferredMs <= 0) return 0;
    const bool highContrast = highContrastOverride.value_or(isSystemHighContrastEnabled());
    if (highContrast) return 0;
    const bool reduced = reducedMotionOverride.has_value()
        ? *reducedMotionOverride
        : isReducedMotionPreferred(std::nullopt, highContrast);
    return reduced ? 0 : preferredMs;
}

UiSurfaceTokens resolveWidgetSurfaceTokens(
    const QWidget* widget, std::optional<bool> darkOverride,
    const QString& effectOverride, const QColor& accentOverride) {
    const auto findWidgetProp = [widget](const char* name) -> QVariant {
        for (const QWidget* cur = widget; cur; cur = cur->parentWidget()) {
            const QVariant prop = cur->property(name);
            if (prop.isValid()) return prop;
        }
        return {};
    };
    std::optional<bool> effectiveDark = darkOverride;
    if (!effectiveDark.has_value()) {
        if (const QVariant prop = findWidgetProp("effectiveDarkMode"); prop.isValid()) {
            effectiveDark = prop.toBool();
        }
    }
    const bool dark = isEffectiveAppDark(effectiveDark);

    QString effect = effectOverride.trimmed();
    if (effect.isEmpty()) {
        effect = findWidgetProp("glassEffect").toString().trimmed();
    }
    if (effect.isEmpty() && QApplication::instance()) {
        effect = QApplication::instance()->property("glassEffect").toString().trimmed();
    }
    if (effect.isEmpty()) effect = QStringLiteral("liquid");
    const bool frosted = isFrostedGlassEffect(effect);

    QColor accent = accentOverride;
    if (!accent.isValid()) {
        if (const QVariant prop = findWidgetProp("themeAccent"); prop.isValid()) {
            accent = prop.value<QColor>();
        }
    }
    if (!accent.isValid()) {
        if (const auto* app = qobject_cast<QApplication*>(QApplication::instance())) {
            const QVariant prop = app->property("themeAccentColor");
            if (prop.isValid()) accent = prop.value<QColor>();
            if (!accent.isValid()) accent = app->palette().color(QPalette::Highlight);
        }
    }
    return deriveSurfaceTokens(accent, dark, frosted);
}

}  // namespace pixelpin::ui
