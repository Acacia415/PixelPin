#include "ui/foundation/theme_manager.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QStyleHints>

#include "ui/foundation/ui_theme_tokens.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

static void initFoundationQrcAtRoot() {
    static const bool initialized = []() {
        Q_INIT_RESOURCE(foundation_icons);
        return true;
    }();
    (void)initialized;
}

namespace swooframe::ui {

QColor queryWindowsControlAccent(Qt::ColorScheme scheme);
void applyManagedAppStylesheet(QApplication& app, const QString& styleKey, const QString& stylesheet);

namespace {

QString blendWithBase(const QColor& color, int br, int bg, int bb, double alphaRatio) {
    const int r = std::clamp(static_cast<int>(std::lround(br * (1.0 - alphaRatio) + color.red() * alphaRatio)), 0, 255);
    const int g = std::clamp(static_cast<int>(std::lround(bg * (1.0 - alphaRatio) + color.green() * alphaRatio)), 0, 255);
    const int b = std::clamp(static_cast<int>(std::lround(bb * (1.0 - alphaRatio) + color.blue() * alphaRatio)), 0, 255);
    return QColor(r, g, b).name();
}

int queryPersonalizeDword(const wchar_t* valueName) noexcept {
#ifdef _WIN32
    DWORD data = 0;
    DWORD dataSize = sizeof(data);
    const LSTATUS status = ::RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        valueName, RRF_RT_REG_DWORD, nullptr, &data, &dataSize);
    if (status == ERROR_SUCCESS) {
        return data == 1 ? 0 : (data == 0 ? 1 : 2);
    }
#else
    (void)valueName;
#endif
    return 2;
}

QPixmap overlayDisabledShortcutBadge(const QPixmap& base) {
    QPixmap result(base);
    const int w = result.width(), h = result.height();
    if (w <= 0 || h <= 0) return result;
    const int bx = w / 2;
    const int by = h / 2;
    const int bw = std::max(1, w - bx);
    const int bh = std::max(1, h - by);

    QPainter painter(&result);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setPen(QPen(QColor(QStringLiteral("#ffffff")), std::max(1.5, bw * 0.08)));
    painter.setBrush(QColor(QStringLiteral("#e53935")));
    const double pad = std::max(1.0, bw * 0.06);
    painter.drawEllipse(
        static_cast<int>(std::lround(bx + pad)), static_cast<int>(std::lround(by + pad)),
        static_cast<int>(std::lround(bw - 2.0 * pad)), static_cast<int>(std::lround(bh - 2.0 * pad)));
    painter.setPen(QPen(QColor(QStringLiteral("#ffffff")), std::max(1.8, bw * 0.12), Qt::SolidLine, Qt::RoundCap));
    const double inset = bw * 0.28;
    painter.drawLine(
        static_cast<int>(std::lround(bx + inset)), static_cast<int>(std::lround(by + inset)),
        static_cast<int>(std::lround(bx + bw - inset)), static_cast<int>(std::lround(by + bh - inset)));
    return result;
}

}  // namespace

void ensureFoundationIconsInitialized() { initFoundationQrcAtRoot(); }

double toolbarIconScale(int level) noexcept {
    return level == 0 ? 0.8 : (level == 2 ? 1.2 : 1.0);
}

AccentTokens deriveAccentTokens(const QColor& accentColor, bool dark) {
    const UiSurfaceTokens t = deriveSurfaceTokens(accentColor, dark, false);
    const QColor base = t.accent;
    if (dark) {
        return {
            base.name(),
            blendWithBase(base, t.windowSolid.red(), t.windowSolid.green(), t.windowSolid.blue(), 0.24),
            blendWithBase(base, t.windowSolid.red(), t.windowSolid.green(), t.windowSolid.blue(), 0.38),
            t.selectedBg.name(),
            t.accentHover.name()};
    }
    return {
        base.name(),
        blendWithBase(base, 255, 255, 255, 0.10),
        blendWithBase(base, 255, 255, 255, 0.18),
        t.selectedBg.name(),
        t.accentHover.name()};
}

int detectSystemAppsLightMode() noexcept { return queryPersonalizeDword(L"AppsUseLightTheme"); }
int detectSystemTaskbarLightMode() noexcept { return queryPersonalizeDword(L"SystemUsesLightTheme"); }

bool resolveEffectiveDarkMode(int themeMode, std::optional<int> systemModeOverride) noexcept {
    const int mode = (themeMode >= 0 && themeMode <= 2) ? themeMode : 0;
    if (mode == 2) {
        return systemModeOverride.value_or(detectSystemAppsLightMode()) == 1;
    }
    return mode == 1;
}

QString buildAppStylesheet(const QString& fontFamily, const QColor& accentColor, bool dark) {
    ensureFoundationIconsInitialized();
    const UiSurfaceTokens t = deriveSurfaceTokens(accentColor, dark, false);
    const QString effectiveFont = fontFamily.trimmed().isEmpty()
        ? QStringLiteral("Microsoft YaHei UI") : fontFamily.trimmed();

    QString tmpl = QStringLiteral(R"(
QMainWindow, QDialog { background: __WIN_BG__; color: __FG__; }
QLabel { background: transparent; color: __FG__; }
QFrame#card { background: __CARD_BG__; border: 1px solid __CARD_BORDER__; border-radius: 12px; }
QPushButton { background: __BTN_BG__; border: 1px solid __CTRL_BORDER__; border-radius: 6px; padding: 6px 12px; color: __FG__; }
QPushButton:hover { background: __HOVER_BG__; border-color: __HOVER_BORDER__; }
QPushButton:pressed { background: __PRESSED_BG__; border-color: __FOCUS__; }
QPushButton:focus { border-color: __FOCUS__; }
QPushButton:disabled { color: __DIS_FG__; background: __DIS_BG__; border-color: __DIS_BORDER__; }
QPushButton#primary { background: __PRIMARY_BG__; color: __PRIMARY_FG__; border-color: __PRIMARY_BG__; }
QPushButton#primary:hover { background: __PRIMARY_HOVER__; color: __PRIMARY_FG__; border-color: __PRIMARY_HOVER__; }
QPushButton#primary:pressed { background: __PRIMARY_PRESSED__; color: __PRIMARY_FG__; border-color: __FOCUS__; }
QLineEdit, QComboBox, QSpinBox, QTextBrowser { background: __CTRL_BG__; color: __FG__;
    border: 1px solid __CTRL_BORDER__; border-radius: 6px; padding: 5px 8px;
    selection-background-color: __SELECTED_BG__; selection-color: __SEL_FG__; }
QLineEdit:hover, QComboBox:hover, QSpinBox:hover { background: __HOVER_BG__; border-color: __HOVER_BORDER__; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border-color: __FOCUS__; }
QLineEdit:disabled, QComboBox:disabled, QSpinBox:disabled { color: __DIS_FG__; background: __DIS_BG__; border-color: __DIS_BORDER__; }
QComboBox { padding-right: 24px; }
QComboBox::drop-down { border: 0; width: 24px; background: transparent; }
QComboBox::down-arrow { image: url("__CHEVRON__"); width: 12px; height: 12px; }
QComboBox QAbstractItemView { background: __POPUP_BG__; color: __FG__; border: 1px solid __POPUP_BORDER__; border-radius: 8px; padding: 3px; selection-background-color: __SELECTED_BG__; selection-color: __SEL_FG__; outline: 0; }
QComboBox QAbstractItemView::item { padding: 4px 8px; border-radius: 4px; }
QCheckBox, QRadioButton { spacing: 7px; background: transparent; }
QMenu { background: __POPUP_BG__; color: __FG__; padding: 5px; border: 1px solid __POPUP_BORDER__; border-radius: 8px; }
QMenu::item { padding: 8px 22px; border-radius: 5px; }
QMenu::item:selected { background: __SELECTED_BG__; color: __SEL_FG__; }
QMenu::item:disabled { color: __DIS_FG__; }
QToolTip { color: __FG__; background: __POPUP_BG__; border: 1px solid __POPUP_BORDER__; padding: 5px; }
QScrollArea, QStackedWidget { border: 0; background: transparent; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: __SCROLL_BG__; border-radius: 3px; min-height: 30px; }
QScrollBar::handle:vertical:hover { background: __SCROLL_HOVER__; }
QScrollBar::handle:vertical:pressed { background: __FOCUS__; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
)");

    (void)effectiveFont;
    tmpl.replace(QStringLiteral("__FG__"), colorToCssRgba(t.textPrimary))
        .replace(QStringLiteral("__WIN_BG__"), colorToCssRgba(t.windowSolid))
        .replace(QStringLiteral("__CARD_BG__"), colorToCssRgba(t.cardTop))
        .replace(QStringLiteral("__CARD_BORDER__"), colorToCssRgba(t.cardBorder))
        .replace(QStringLiteral("__BTN_BG__"), colorToCssRgba(t.controlTop))
        .replace(QStringLiteral("__CTRL_BG__"), colorToCssRgba(t.controlTop))
        .replace(QStringLiteral("__CTRL_BORDER__"), colorToCssRgba(t.controlBorder))
        .replace(QStringLiteral("__HOVER_BG__"), colorToCssRgba(t.controlHoverBg))
        .replace(QStringLiteral("__HOVER_BORDER__"), colorToCssRgba(t.controlHoverBorder))
        .replace(QStringLiteral("__PRESSED_BG__"), colorToCssRgba(t.controlPressedBg))
        .replace(QStringLiteral("__FOCUS__"), colorToCssRgba(t.focusRing))
        .replace(QStringLiteral("__PRIMARY_BG__"), colorToCssRgba(t.navSelectedBg))
        .replace(QStringLiteral("__PRIMARY_FG__"), colorToCssRgba(t.navSelectedFg))
        .replace(QStringLiteral("__PRIMARY_HOVER__"), colorToCssRgba(t.navSelectedHoverBg))
        .replace(QStringLiteral("__PRIMARY_PRESSED__"), colorToCssRgba(t.navSelectedPressedBg))
        .replace(QStringLiteral("__SELECTED_BG__"), colorToCssRgba(t.selectedBg))
        .replace(QStringLiteral("__SEL_FG__"), colorToCssRgba(t.selectedFg))
        .replace(QStringLiteral("__DIS_FG__"), colorToCssRgba(t.textDisabled))
        .replace(QStringLiteral("__DIS_BG__"), colorToCssRgba(t.controlDisabledBg))
        .replace(QStringLiteral("__DIS_BORDER__"), colorToCssRgba(t.controlDisabledBorder))
        .replace(QStringLiteral("__POPUP_BG__"), colorToCssRgba(t.popupBg))
        .replace(QStringLiteral("__POPUP_BORDER__"), colorToCssRgba(t.popupBorder))
        .replace(QStringLiteral("__CHEVRON__"), t.dark ? QStringLiteral(":/swooframe/ui/icons/chevron-down-light.svg") : QStringLiteral(":/swooframe/ui/icons/chevron-down.svg"))
        .replace(QStringLiteral("__SCROLL_BG__"), colorToCssRgba(t.scrollHandle))
        .replace(QStringLiteral("__SCROLL_HOVER__"), colorToCssRgba(QColor(t.textSecondary.red(), t.textSecondary.green(), t.textSecondary.blue(), t.dark ? 196 : 184)));
    return tmpl;
}

void applyTheme(QApplication& app, const contracts::SettingsData& settings) {
    ensureFoundationIconsInitialized();
    if (app.platformName() == QStringLiteral("offscreen") && QFontDatabase::families().isEmpty()) {
        const QDir fontsDir(qEnvironmentVariable("WINDIR", QStringLiteral("C:/Windows")) + QStringLiteral("/Fonts"));
        for (const char* file : {"msyh.ttc", "msyhbd.ttc", "consola.ttf", "segoeui.ttf"}) {
            const QString fontPath = fontsDir.filePath(QString::fromLatin1(file));
            if (QFileInfo::exists(fontPath)) {
                QFontDatabase::addApplicationFont(fontPath);
            }
        }
    }

    QColor accentColor(QString::fromStdString(settings.theme_color));
    if (!accentColor.isValid()) {
        accentColor = QColor(QLatin1StringView(kDefaultThemeColorHex));
    }
    const int normalizedMode = (settings.theme_mode >= 0 && settings.theme_mode <= 2) ? settings.theme_mode : 0;
    const bool isDark = resolveEffectiveDarkMode(normalizedMode);
    const QString fontFamily = settings.theme_font.empty()
        ? QStringLiteral("Microsoft YaHei UI") : QString::fromStdString(settings.theme_font);

    const UiSurfaceTokens tokens = deriveSurfaceTokens(accentColor, isDark, false);
    QPalette palette;
    palette.setColor(QPalette::Window, tokens.windowSolid);
    palette.setColor(QPalette::WindowText, tokens.textPrimary);
    palette.setColor(QPalette::Base, tokens.cardTop);
    palette.setColor(QPalette::AlternateBase, tokens.cardBottom);
    palette.setColor(QPalette::Text, tokens.textPrimary);
    palette.setColor(QPalette::Button, tokens.controlTop);
    palette.setColor(QPalette::ButtonText, tokens.textPrimary);
    palette.setColor(QPalette::Highlight, tokens.navSelectedBg);
#ifdef _WIN32
    if (app.platformName() == QStringLiteral("windows")) {
        const auto controlAccent = queryWindowsControlAccent(app.styleHints()->colorScheme());
        if (controlAccent.isValid()) palette.setColor(QPalette::Accent, controlAccent);
    }
#endif
    palette.setColor(QPalette::HighlightedText, tokens.navSelectedFg);
    palette.setColor(QPalette::PlaceholderText, tokens.textSecondary);
    palette.setColor(QPalette::Disabled, QPalette::Text, tokens.textDisabled);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, tokens.textDisabled);

    const int iconLevel = (settings.toolbar_icon_size >= 0 && settings.toolbar_icon_size <= 2) ? settings.toolbar_icon_size : 1;
    const QString glassEffect = settings.glass_effect.empty()
        ? QStringLiteral("liquid") : QString::fromStdString(settings.glass_effect);
    app.setProperty("themeMode", normalizedMode);
    app.setProperty("effectiveDarkMode", isDark);
    app.setProperty("themeAccentColor", tokens.accent);
    app.setProperty("glassEffect", glassEffect);
    app.setProperty("toolbarIconSizeLevel", iconLevel);
    app.setProperty("toolbarIconSizeScale", toolbarIconScale(iconLevel));

    QFont baseFont(fontFamily);
    baseFont.setPixelSize(14);
    const QFont currentFont = app.font();
    if (currentFont.family() != baseFont.family() || currentFont.pixelSize() != baseFont.pixelSize()) {
        app.setFont(baseFont);
    }

    const QString styleKey = QStringLiteral("%1|%2|%3|%4")
        .arg(isDark ? 1 : 0)
        .arg(tokens.highContrast ? 1 : 0)
        .arg(tokens.accent.rgba(), 8, 16, QLatin1Char('0'))
        .arg(fontFamily);
    const bool themeVisualsChanged = app.property("appliedThemeVisualKey").toString() != styleKey;
    if (themeVisualsChanged || app.palette() != palette) {
        app.setPalette(palette);
    }
    if (themeVisualsChanged || app.property("swooframeAppStylesheet").toString().isEmpty()) {
        const QString nextStyle = buildAppStylesheet(fontFamily, accentColor, isDark);
        app.setProperty("swooframeAppStylesheet", nextStyle);
        app.setProperty("appliedThemeVisualKey", styleKey);
        applyManagedAppStylesheet(app, styleKey, nextStyle);
    }
    if (app.windowIcon().isNull()) {
        app.setWindowIcon(appIcon(accentColor));
    }
}

QPixmap officialBrandPixmap() {
    QPixmap pix(QStringLiteral(":/swooframe/icons/swooframe.png"));
    if (!pix.isNull()) {
        return pix;
    }
    const QString appDir = QCoreApplication::applicationDirPath();
    for (const QString& rel : {
             QStringLiteral("/assets/icons/swooframe.png"),
             QStringLiteral("/../assets/icons/swooframe.png"),
             QStringLiteral("/../../assets/icons/swooframe.png")}) {
        const QString candidate = QDir::cleanPath(appDir + rel);
        if (QFileInfo::exists(candidate)) {
            if (QPixmap loaded(candidate); !loaded.isNull()) {
                return loaded;
            }
        }
    }
    return {};
}

QIcon appIcon(const QColor& accentColor) {
    QIcon ico(QStringLiteral(":/swooframe/icons/swooframe.ico"));
    if (!ico.isNull() && !ico.pixmap(64, 64).isNull()) {
        return ico;
    }
    if (const QPixmap png = officialBrandPixmap(); !png.isNull()) {
        return QIcon(png);
    }
    const QColor accent(deriveAccentTokens(accentColor).accent);
    QPixmap pixmap(64, 64);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(QStringLiteral("#172c31")));
    painter.drawRoundedRect(2, 2, 60, 60, 15, 15);
    painter.setPen(QPen(accent, 4));
    for (const auto& c : std::array<std::array<int, 4>, 4>{{{17, 17, 12, 12}, {47, 17, -12, 12}, {17, 47, 12, -12}, {47, 47, -12, -12}}}) {
        painter.drawLine(c[0], c[1], c[0] + c[2], c[1]);
        painter.drawLine(c[0], c[1], c[0], c[1] + c[3]);
    }
    painter.setBrush(accent);
    painter.drawEllipse(28, 28, 8, 8);
    return QIcon(pixmap);
}

QPixmap monochromeTrayPixmap(int size) {
    const int safeSize = std::max(16, size);
    QPixmap pixmap(safeSize, safeSize);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.scale(safeSize / 64.0, safeSize / 64.0);
    painter.setPen(QPen(QColor(QStringLiteral("#ffffff")), 5.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    for (const auto& c : std::array<std::array<int, 4>, 4>{{{10, 10, 16, 16}, {54, 10, -16, 16}, {10, 54, 16, -16}, {54, 54, -16, -16}}}) {
        painter.drawLine(c[0], c[1], c[0] + c[2], c[1]);
        painter.drawLine(c[0], c[1], c[0], c[1] + c[3]);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(QStringLiteral("#ffffff")));
    painter.drawEllipse(25, 25, 14, 14);
    return pixmap;
}

QPixmap tintTrayPixmap(const QPixmap& tmpl, const QColor& color) {
    QPixmap tinted(tmpl);
    const QColor effective = color.isValid() ? color : QColor(QLatin1StringView(kDefaultTrayIconColorHex));
    QPainter painter(&tinted);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(tinted.rect(), effective);
    return tinted;
}

QIcon buildTrayIcon(
    const QString& mode, const QColor& customColor, const QColor& accentColor,
    bool shortcutsDisabled, std::optional<int> systemLightStateOverride) {
    if (mode == QStringLiteral("hide")) {
        return {};
    }
    constexpr int kSize = 64;
    QPixmap pixmap;
    if (mode == QStringLiteral("src")) {
        const QIcon baseIcon = appIcon(accentColor);
        if (!shortcutsDisabled && !baseIcon.isNull()) {
            return baseIcon;
        }
        pixmap = baseIcon.pixmap(kSize, kSize);
    } else if (mode == QStringLiteral("color")) {
        pixmap = tintTrayPixmap(monochromeTrayPixmap(kSize), customColor);
    } else if (mode == QStringLiteral("auto")) {
        const int state = systemLightStateOverride.value_or(detectSystemTaskbarLightMode());
        if (state == 0 || state == 1) {
            pixmap = tintTrayPixmap(monochromeTrayPixmap(kSize), QColor(state == 0 ? QStringLiteral("#ff000000") : QStringLiteral("#ffffffff")));
        } else {
            pixmap = appIcon(accentColor).pixmap(kSize, kSize);
        }
    } else {
        const QPixmap loaded = !mode.trimmed().isEmpty() ? QPixmap(mode) : QPixmap();
        pixmap = !loaded.isNull()
            ? loaded.scaled(kSize, kSize, Qt::KeepAspectRatio, Qt::SmoothTransformation)
            : appIcon(accentColor).pixmap(kSize, kSize);
    }
    if (shortcutsDisabled) {
        pixmap = overlayDisabledShortcutBadge(pixmap);
    }
    return QIcon(pixmap);
}

QFont labelFont(qreal pointSize, bool bold, bool mono) {
    QFont font(mono ? QStringLiteral("Consolas") : QStringLiteral("Microsoft YaHei UI"));
    font.setPointSizeF(pointSize);
    font.setBold(bold);
    return font;
}

}  // namespace swooframe::ui
