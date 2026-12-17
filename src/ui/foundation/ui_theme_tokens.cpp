#include "ui/foundation/ui_theme_tokens.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <QApplication>
#include <QPalette>
#include <QWidget>

#include "ui/foundation/dwm_glass_helper.hpp"
#include "ui/foundation/theme_manager.hpp"

namespace swooframe::ui {
namespace {

QColor blendRgb(const QColor& base, const QColor& overlay, double ratio, int alpha = 255) noexcept {
    const double t = std::clamp(ratio, 0.0, 1.0);
    const int r = std::clamp(static_cast<int>(std::lround(base.red() * (1.0 - t) + overlay.red() * t)), 0, 255);
    const int g = std::clamp(static_cast<int>(std::lround(base.green() * (1.0 - t) + overlay.green() * t)), 0, 255);
    const int b = std::clamp(static_cast<int>(std::lround(base.blue() * (1.0 - t) + overlay.blue() * t)), 0, 255);
    return QColor(r, g, b, std::clamp(alpha, 0, 255));
}

QColor withAlpha(QColor color, int alpha) noexcept {
    color.setAlpha(std::clamp(alpha, 0, 255));
    return color;
}

double minContrastAcross(const QColor& fg, const std::array<QColor, 4>& surfaces) noexcept {
    double worst = 21.0;
    for (const QColor& bg : surfaces) {
        worst = std::min(worst, contrastRatio(fg, QColor(bg.red(), bg.green(), bg.blue(), 255)));
    }
    return worst;
}

QColor ensureContrast(const QColor& candidate, const QColor& background, double minRatio, bool preferLighter) noexcept {
    const QColor bgOpaque(background.red(), background.green(), background.blue(), 255);
    const QColor current(candidate.red(), candidate.green(), candidate.blue(), 255);
    if (contrastRatio(current, bgOpaque) >= minRatio) return current;

    const QColor target = preferLighter ? QColor(244, 250, 255) : QColor(16, 36, 61);
    for (int step = 1; step <= 24; ++step) {
        const QColor mixed = blendRgb(current, target, step / 24.0);
        if (contrastRatio(mixed, bgOpaque) >= minRatio) return mixed;
    }
    const QColor altTarget = preferLighter ? QColor(16, 36, 61) : QColor(244, 250, 255);
    return contrastRatio(target, bgOpaque) >= contrastRatio(altTarget, bgOpaque) ? target : altTarget;
}

QColor ensureContrastAgainstAll(
    const QColor& candidate, const std::array<QColor, 4>& surfaces, double minRatio, bool preferLighter) noexcept {
    const QColor current(candidate.red(), candidate.green(), candidate.blue(), 255);
    if (minContrastAcross(current, surfaces) >= minRatio) return current;

    const QColor target = preferLighter ? QColor(244, 250, 255) : QColor(16, 36, 61);
    for (int step = 1; step <= 32; ++step) {
        const QColor mixed = blendRgb(current, target, step / 32.0);
        if (minContrastAcross(mixed, surfaces) >= minRatio) return mixed;
    }
    const QColor altTarget = preferLighter ? QColor(16, 36, 61) : QColor(244, 250, 255);
    return minContrastAcross(target, surfaces) >= minContrastAcross(altTarget, surfaces) ? target : altTarget;
}

QColor clampBgForFg(QColor bg, const QColor& fg, const QColor& anchor, double minRatio) noexcept {
    for (int step = 0; step < 24 && contrastRatio(fg, bg) < minRatio; ++step) {
        bg = blendRgb(bg, anchor, 0.16);
    }
    return bg;
}

bool isDefaultAccent(const QColor& c) noexcept {
    return c.red() == 0x33 && c.green() == 0x88 && c.blue() == 0xFF;
}

UiSurfaceTokens deriveDarkTokens(const QColor& accent, bool frosted) {
    const bool defaultBlue = isDefaultAccent(accent);
    UiSurfaceTokens t;
    t.dark = true;
    t.frosted = frosted;
    t.accent = accent;

    t.windowSolid = QColor(0x1B, 0x25, 0x33);
    t.windowTop = frosted ? QColor(0x1E, 0x28, 0x36, 228) : QColor(0x1E, 0x28, 0x36, 255);
    t.windowBottom = frosted ? QColor(0x18, 0x22, 0x30, 222) : QColor(0x18, 0x22, 0x30, 255);
    t.windowGlow = frosted ? QColor(0x30, 0x49, 0x63, 108) : QColor(0, 0, 0, 0);

    t.panelTop = frosted ? QColor(0x28, 0x36, 0x48, 242) : QColor(0x28, 0x36, 0x48, 255);
    t.panelBottom = frosted ? QColor(0x20, 0x2C, 0x3B, 236) : QColor(0x20, 0x2C, 0x3B, 255);
    t.panelBorder = frosted ? QColor(0xF0, 0xF8, 0xFF, 66) : QColor(0x4B, 0x5E, 0x76, 255);
    t.panelInnerSheen = frosted ? QColor(255, 255, 255, 22) : QColor(255, 255, 255, 16);
    t.panelOuterEdge = QColor(0x06, 0x0E, 0x18, 128);

    t.cardTop = frosted ? QColor(0xE7, 0xF1, 0xFF, 14) : QColor(0x23, 0x2F, 0x3F, 255);
    t.cardBottom = frosted ? QColor(0xE7, 0xF1, 0xFF, 8) : QColor(0x1F, 0x2A, 0x39, 255);
    t.cardBorder = frosted ? QColor(0xDA, 0xE8, 0xFF, 38) : QColor(0x34, 0x45, 0x5B, 255);
    t.cardInnerSheen = frosted ? QColor(255, 255, 255, 16) : QColor(255, 255, 255, 10);

    t.sidebarBg = frosted ? QColor(0x13, 0x1C, 0x28, 138) : QColor(0x17, 0x20, 0x2D, 255);
    t.sidebarBorder = frosted ? QColor(0xDA, 0xE8, 0xFF, 30) : QColor(0x2B, 0x3B, 0x4F, 255);
    t.rowSeparator = frosted ? QColor(0xD1, 0xE5, 0xFF, 28) : QColor(0x2D, 0x3C, 0x50, 255);
    t.toolbarSeparator = QColor(0xB5, 0xD6, 0xFF, 68);

    t.textPrimary = QColor(0xEA, 0xF2, 0xFC);
    t.textSecondary = QColor(0xAD, 0xC2, 0xDA);
    t.textDisabled = QColor(0x73, 0x85, 0x9B);
    t.iconPrimary = QColor(0xEA, 0xF2, 0xFC);
    t.iconMuted = QColor(0xAD, 0xC2, 0xDA);
    t.iconDisabled = QColor(0x6C, 0x7E, 0x94);

    const std::array<QColor, 4> darkSurfaces{
        compositeColorOver(t.panelTop, QColor(0xFF, 0xFF, 0xFF)),
        compositeColorOver(t.panelBottom, QColor(0x00, 0x00, 0x00)),
        t.windowSolid,
        compositeColorOver(t.cardTop, t.windowSolid)};
    const QColor focusBase = defaultBlue
        ? QColor(0x74, 0xBC, 0xFF)
        : ensureContrastAgainstAll(accent, darkSurfaces, 3.6, true);

    t.buttonHoverBg = QColor(255, 255, 255, 24);
    t.buttonHoverBorder = QColor(255, 255, 255, 36);
    t.buttonPressedBg = QColor(255, 255, 255, 42);
    t.buttonPressedBorder = withAlpha(focusBase, 132);

    QColor selBase = defaultBlue ? QColor(0x21, 0x57, 0x93) : blendRgb(QColor(0x18, 0x25, 0x36), accent, 0.48);
    while (!defaultBlue && relativeLuminance(selBase) > 0.14) {
        selBase = blendRgb(selBase, QColor(0x18, 0x25, 0x36), 0.20);
    }
    t.selectedBg = selBase;
    t.selectedFg = defaultBlue ? QColor(0xF4, 0xFA, 0xFF) : ensureContrast(QColor(0xF4, 0xFA, 0xFF), t.selectedBg, 5.5, true);
    t.selectedHoverBg = clampBgForFg(blendRgb(t.selectedBg, QColor(255, 255, 255), 0.10), t.selectedFg, QColor(0x14, 0x1F, 0x2E), 5.0);
    t.focusRing = focusBase;
    t.accentHover = ensureContrastAgainstAll(accent.lighter(118), darkSurfaces, 3.6, true);
    t.selectedBorder = defaultBlue ? QColor(0x81, 0xBD, 0xFF, 148) : withAlpha(focusBase, 156);
    t.selectedHoverBorder = withAlpha(focusBase, 214);

    t.navSelectedBg = t.selectedBg;
    t.navSelectedFg = t.selectedFg;
    t.navSelectedHoverBg = t.selectedHoverBg;
    t.navSelectedPressedBg = clampBgForFg(blendRgb(t.navSelectedBg, QColor(0x0E, 0x17, 0x24), 0.18), t.navSelectedFg, QColor(0x0E, 0x17, 0x24), 5.2);

    t.controlTop = frosted ? QColor(0x10, 0x1A, 0x27, 118) : QColor(0x16, 0x21, 0x30, 255);
    t.controlBottom = frosted ? QColor(0x10, 0x1A, 0x27, 112) : QColor(0x14, 0x1E, 0x2C, 255);
    t.controlBorder = frosted ? QColor(0xB2, 0xD3, 0xFF, 66) : QColor(0x3B, 0x50, 0x6A, 255);
    t.controlHoverBg = frosted ? QColor(0x0E, 0x20, 0x35, 188) : QColor(0x1B, 0x2B, 0x40, 255);
    t.controlHoverBorder = defaultBlue ? QColor(0x6A, 0xAE, 0xFF) : focusBase;
    t.controlPressedBg = withAlpha(t.selectedBg, 200);
    t.controlDisabledBg = frosted ? QColor(0x0D, 0x15, 0x20, 92) : QColor(0x15, 0x1E, 0x2A, 255);
    t.controlDisabledBorder = frosted ? QColor(0xB2, 0xD3, 0xFF, 32) : QColor(0x2B, 0x3A, 0x4D, 255);

    t.popupBg = QColor(0x21, 0x2D, 0x3D, 255);
    t.popupBorder = QColor(0x46, 0x5D, 0x79, 255);
    t.scrollHandle = QColor(0x98, 0xB4, 0xD4, 128);

    t.sliderTrack = QColor(0x86, 0x9D, 0xB7, 102);
    t.sliderFill = focusBase;
    t.sliderThumbBg = QColor(0xF4, 0xFA, 0xFF);
    t.sliderThumbBorder = QColor(0x90, 0xAE, 0xCF, 210);

    t.dangerBg = QColor(0xC2, 0x2B, 0x2B);
    t.dangerHoverBg = QColor(0xA9, 0x22, 0x22);
    t.dangerPressedBg = QColor(0x8D, 0x1B, 0x1B);
    t.dangerFg = QColor(0xFF, 0xFF, 0xFF);

    t.checkUncheckedBg = t.controlTop;
    t.checkUncheckedBorder = frosted ? QColor(0xB2, 0xD3, 0xFF, 96) : QColor(0x52, 0x6B, 0x88, 255);
    return t;
}

UiSurfaceTokens deriveLightTokens(const QColor& accent, bool frosted) {
    const bool defaultBlue = isDefaultAccent(accent);
    UiSurfaceTokens t;
    t.dark = false;
    t.frosted = frosted;
    t.accent = accent;

    t.windowSolid = QColor(0xEE, 0xF3, 0xF9);
    t.windowTop = frosted ? QColor(0xF8, 0xFA, 0xFC, 218) : QColor(0xF4, 0xF7, 0xFB, 255);
    t.windowBottom = frosted ? QColor(0xE4, 0xEB, 0xF5, 206) : QColor(0xE8, 0xEF, 0xF7, 255);
    t.windowGlow = frosted ? QColor(0xC4, 0xD5, 0xED, 112) : QColor(0, 0, 0, 0);

    t.panelTop = frosted ? QColor(0xFF, 0xFF, 0xFF, 242) : QColor(0xF7, 0xFA, 0xFE, 255);
    t.panelBottom = frosted ? QColor(0xE7, 0xF0, 0xFC, 232) : QColor(0xE9, 0xF1, 0xFB, 255);
    t.panelBorder = frosted ? QColor(0x7A, 0x95, 0xB4, 118) : QColor(0xBE, 0xCE, 0xE0, 255);
    t.panelInnerSheen = QColor(255, 255, 255, 206);
    t.panelOuterEdge = QColor(0x16, 0x2E, 0x4A, 42);

    t.cardTop = frosted ? QColor(0xFF, 0xFF, 0xFF, 156) : QColor(0xFF, 0xFF, 0xFF, 255);
    t.cardBottom = frosted ? QColor(0xF8, 0xFC, 0xFF, 120) : QColor(0xFA, 0xFC, 0xFF, 255);
    t.cardBorder = frosted ? QColor(0x7B, 0x96, 0xB3, 72) : QColor(0xD4, 0xDF, 0xEC, 255);
    t.cardInnerSheen = QColor(255, 255, 255, 220);

    t.sidebarBg = frosted ? QColor(0xFF, 0xFF, 0xFF, 138) : QColor(0xF7, 0xFA, 0xFD, 255);
    t.sidebarBorder = frosted ? QColor(0x3F, 0x5C, 0x79, 36) : QColor(0xDA, 0xE3, 0xEE, 255);
    t.rowSeparator = frosted ? QColor(0x3F, 0x5C, 0x79, 28) : QColor(0xE4, 0xEC, 0xF4, 255);
    t.toolbarSeparator = QColor(0x69, 0x7D, 0x96, 84);

    t.textPrimary = QColor(0x1B, 0x2D, 0x44);
    t.textSecondary = QColor(0x37, 0x4C, 0x66);
    t.textDisabled = QColor(0x8A, 0x9A, 0xAC);
    t.iconPrimary = QColor(0x1B, 0x2D, 0x44);
    t.iconMuted = QColor(0x4C, 0x61, 0x7A);
    t.iconDisabled = QColor(0x92, 0xA1, 0xB2);

    const std::array<QColor, 4> lightSurfaces{
        compositeColorOver(t.panelTop, QColor(0xFF, 0xFF, 0xFF)),
        compositeColorOver(t.panelBottom, QColor(0x00, 0x00, 0x00)),
        t.windowSolid,
        compositeColorOver(t.cardTop, t.windowSolid)};
    const QColor focusBase = defaultBlue
        ? QColor(0x16, 0x62, 0xC8)
        : ensureContrastAgainstAll(accent, lightSurfaces, 3.2, false);

    t.buttonHoverBg = QColor(255, 255, 255, 168);
    t.buttonHoverBorder = QColor(0x6F, 0x91, 0xB4, 62);
    t.buttonPressedBg = blendRgb(QColor(0xE7, 0xF0, 0xFC), accent, 0.20, 226);
    t.buttonPressedBorder = withAlpha(focusBase, 148);

    QColor selTint = defaultBlue ? QColor(0xCC, 0xE3, 0xFF) : blendRgb(QColor(0xFF, 0xFF, 0xFF), accent, 0.24);
    if (relativeLuminance(selTint) > 0.90) selTint = blendRgb(selTint, QColor(0xC5, 0xD6, 0xEB), 0.35);
    t.selectedBg = selTint;
    t.selectedFg = defaultBlue
        ? QColor(0x11, 0x4E, 0x9A)
        : ensureContrast(blendRgb(accent, QColor(0x10, 0x24, 0x3D), 0.45), t.selectedBg, 5.2, false);
    t.selectedHoverBg = clampBgForFg(blendRgb(t.selectedBg, accent, 0.14), t.selectedFg, QColor(0xFF, 0xFF, 0xFF), 5.0);
    t.focusRing = focusBase;
    t.accentHover = ensureContrastAgainstAll(accent.darker(110), lightSurfaces, 3.2, false);
    t.selectedBorder = defaultBlue ? QColor(0x52, 0x89, 0xDB, 142) : withAlpha(focusBase, 142);
    t.selectedHoverBorder = withAlpha(focusBase, 204);

    t.navSelectedBg = defaultBlue ? QColor(0xD6, 0xE8, 0xFF) : t.selectedBg;
    t.navSelectedFg = defaultBlue ? QColor(0x11, 0x4E, 0x9A) : ensureContrast(t.selectedFg, t.navSelectedBg, 5.2, false);
    t.navSelectedHoverBg = clampBgForFg(blendRgb(t.navSelectedBg, accent, 0.12), t.navSelectedFg, QColor(0xFF, 0xFF, 0xFF), 5.0);
    t.navSelectedPressedBg = clampBgForFg(blendRgb(t.navSelectedBg, accent, 0.22), t.navSelectedFg, QColor(0xFF, 0xFF, 0xFF), 4.8);

    t.controlTop = frosted ? QColor(0xFF, 0xFF, 0xFF, 114) : QColor(0xFF, 0xFF, 0xFF, 255);
    t.controlBottom = frosted ? QColor(0xF0, 0xF6, 0xFD, 84) : QColor(0xFC, 0xFD, 0xFF, 255);
    t.controlBorder = frosted ? QColor(0x59, 0x6E, 0x87, 56) : QColor(0xC7, 0xD3, 0xE1, 255);
    t.controlHoverBg = frosted ? QColor(0xFF, 0xFF, 0xFF, 212) : QColor(0xF6, 0xFA, 0xFF, 255);
    t.controlHoverBorder = defaultBlue ? QColor(0x28, 0x6B, 0xC3, 148) : withAlpha(focusBase, 168);
    t.controlPressedBg = withAlpha(t.selectedBg, 214);
    t.controlDisabledBg = frosted ? QColor(0x78, 0x82, 0x91, 20) : QColor(0xF2, 0xF5, 0xF9, 255);
    t.controlDisabledBorder = frosted ? QColor(0x59, 0x6E, 0x87, 34) : QColor(0xDE, 0xE6, 0xF0, 255);

    t.popupBg = QColor(0xFA, 0xFC, 0xFF, 255);
    t.popupBorder = QColor(0xC5, 0xD3, 0xE4, 255);
    t.scrollHandle = QColor(0x6D, 0x83, 0x9D, 118);

    t.sliderTrack = QColor(0x87, 0x9D, 0xB7, 102);
    t.sliderFill = focusBase;
    t.sliderThumbBg = QColor(0xFF, 0xFF, 0xFF);
    t.sliderThumbBorder = QColor(0x55, 0x6B, 0x84, 198);

    t.dangerBg = QColor(0xC6, 0x28, 0x28);
    t.dangerHoverBg = QColor(0xAE, 0x20, 0x20);
    t.dangerPressedBg = QColor(0x92, 0x18, 0x18);
    t.dangerFg = QColor(0xFF, 0xFF, 0xFF);

    t.checkUncheckedBg = t.controlTop;
    t.checkUncheckedBorder = frosted ? QColor(0x59, 0x6E, 0x87, 92) : QColor(0xAE, 0xBD, 0xCF, 255);
    return t;
}

}  // namespace

UiSurfaceTokens buildHighContrastSurfaceTokens(const QPalette& pal, bool dark);

QColor compositeColorOver(const QColor& foreground, const QColor& background) noexcept {
    const double a = std::clamp<double>(foreground.alphaF(), 0.0, 1.0);
    const int r = std::clamp(static_cast<int>(std::lround(foreground.red() * a + background.red() * (1.0 - a))), 0, 255);
    const int g = std::clamp(static_cast<int>(std::lround(foreground.green() * a + background.green() * (1.0 - a))), 0, 255);
    const int b = std::clamp(static_cast<int>(std::lround(foreground.blue() * a + background.blue() * (1.0 - a))), 0, 255);
    return QColor(r, g, b, 255);
}

double relativeLuminance(const QColor& color) noexcept {
    const auto channel = [](double v) {
        return v <= 0.03928 ? (v / 12.92) : std::pow((v + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF()) + 0.0722 * channel(color.blueF());
}

double contrastRatio(const QColor& first, const QColor& second) noexcept {
    const double l1 = relativeLuminance(first);
    const double l2 = relativeLuminance(second);
    return (std::max(l1, l2) + 0.05) / (std::min(l1, l2) + 0.05);
}

QString colorToCssRgba(const QColor& color) {
    if (color.alpha() >= 255) {
        return color.name();
    }
    return QStringLiteral("rgba(%1,%2,%3,%4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(color.alpha());
}

UiSurfaceTokens deriveSurfaceTokens(
    const QColor& accentColor, bool dark, bool frosted,
    std::optional<bool> highContrastOverride, const QPalette* systemPaletteOverride) {
    const bool highContrast = highContrastOverride.value_or(isSystemHighContrastEnabled());
    if (highContrast) {
        const QPalette pal = systemPaletteOverride
            ? *systemPaletteOverride
            : (QApplication::instance() ? QApplication::palette() : QPalette{});
        return buildHighContrastSurfaceTokens(pal, dark);
    }

    const QColor rawAccent = accentColor.isValid() ? accentColor : QColor(QLatin1StringView(kDefaultAccentHex));
    const QColor accent(rawAccent.red(), rawAccent.green(), rawAccent.blue(), 255);
    return dark ? deriveDarkTokens(accent, frosted) : deriveLightTokens(accent, frosted);
}

}  // namespace swooframe::ui
