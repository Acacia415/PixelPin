#include "ui/foundation/theme_manager.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QScopeGuard>
#include <QStyleHints>

#ifdef _WIN32
#include <windows.h>
#include <roapi.h>
#include <windows.ui.viewmanagement.h>
#include <winstring.h>
#include <wrl/client.h>
#endif

static void initFoundationQrcAtRoot() {
    static const bool initialized = []() {
        Q_INIT_RESOURCE(foundation_icons);
        return true;
    }();
    (void)initialized;
}

namespace pixelpin::ui {

namespace {

#ifdef _WIN32
QColor windowsControlAccent(Qt::ColorScheme scheme) {
    using namespace ABI::Windows::UI::ViewManagement;
    using Microsoft::WRL::ComPtr;

    const HRESULT apartment = RoInitialize(RO_INIT_SINGLETHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE) return {};
    const auto releaseApartment = qScopeGuard([apartment] {
        if (SUCCEEDED(apartment)) RoUninitialize();
    });

    constexpr wchar_t className[] = L"Windows.UI.ViewManagement.UISettings";
    HSTRING_HEADER header{};
    HSTRING name = nullptr;
    if (FAILED(WindowsCreateStringReference(className, UINT32(std::size(className) - 1), &header, &name))) return {};
    ComPtr<IInspectable> instance;
    if (FAILED(RoActivateInstance(name, instance.GetAddressOf()))) return {};
    ComPtr<IUISettings3> settings;
    if (FAILED(instance.As(&settings))) return {};

    const auto role = scheme == Qt::ColorScheme::Dark ? UIColorType_AccentLight2 : UIColorType_AccentDark1;
    ABI::Windows::UI::Color accent{};
    if (FAILED(settings->GetColorValue(role, &accent))) return {};
    return QColor(accent.R, accent.G, accent.B, accent.A);
}
#endif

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
    const int w = result.width();
    const int h = result.height();
    if (w <= 0 || h <= 0) {
        return result;
    }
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
    const QColor base = accentColor.isValid() ? accentColor : QColor(QLatin1StringView(kDefaultAccentHex));
    const QColor opaque(base.red(), base.green(), base.blue());
    if (dark) {
        return {
            opaque.name(),
            blendWithBase(opaque, 40, 41, 44, 0.22),
            blendWithBase(opaque, 40, 41, 44, 0.34),
            blendWithBase(opaque, 40, 41, 44, 0.28),
            opaque.lighter(118).name()};
    }
    return {
        opaque.name(),
        blendWithBase(opaque, 255, 255, 255, 0.08),
        blendWithBase(opaque, 255, 255, 255, 0.16),
        blendWithBase(opaque, 255, 255, 255, 0.12),
        opaque.lighter(115).name()};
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
    const AccentTokens tokens = deriveAccentTokens(accentColor, dark);
    const QString effectiveFont = fontFamily.trimmed().isEmpty()
        ? QStringLiteral("Microsoft YaHei UI") : fontFamily.trimmed();

    QString tmpl = QStringLiteral(R"(
QWidget { color: __FG__; font-family: '__FONT__'; font-size: 14px; }
QMainWindow, QDialog { background: __WIN_BG__; }
QLabel { background: transparent; }
QFrame#card { background: __CARD_BG__; border: 1px solid __CARD_BORDER__; border-radius: 8px; }
QPushButton { background: __BTN_BG__; border: 1px solid __CTRL_BORDER__; border-radius: 5px; padding: 6px 12px; color: __FG__; }
QPushButton:hover { background: __HOVER_BG__; border-color: __ACCENT__; }
QPushButton:pressed { background: __PRESSED_BG__; }
QPushButton:disabled { color: __DIS_FG__; background: __DIS_BG__; border-color: __DIS_BORDER__; }
QPushButton#primary { background: __ACCENT__; color: white; border-color: __ACCENT__; }
QPushButton#primary:hover { background: __PRIMARY_HOVER__; }
QLineEdit, QComboBox, QSpinBox, QTextBrowser { background: __CARD_BG__; color: __FG__;
    border: 1px solid __CTRL_BORDER__; border-radius: 4px; padding: 5px 8px;
    selection-background-color: __ACCENT__; selection-color: white; }
QLineEdit:focus, QComboBox:focus, QSpinBox:focus { border-color: __ACCENT__; }
QComboBox { padding-right: 24px; }
QComboBox::drop-down { border: 0; width: 24px; background: transparent; }
QComboBox::down-arrow { image: url(":/pixelpin/ui/icons/chevron-down.svg"); width: 12px; height: 12px; }
QComboBox QAbstractItemView { background: __CARD_BG__; color: __FG__; selection-background-color: __SELECTED_BG__; selection-color: __SEL_FG__; }
QCheckBox { spacing: 7px; background: transparent; }
QMenu { background: __CARD_BG__; color: __FG__; padding: 5px; border: 1px solid __MENU_BORDER__; }
QMenu::item { padding: 8px 22px; }
QMenu::item:selected { background: __SELECTED_BG__; }
QMenu::item:disabled { color: __DIS_FG__; }
QToolTip { color: __FG__; background: __CARD_BG__; border: 1px solid __CTRL_BORDER__; padding: 5px; }
QScrollArea, QStackedWidget { border: 0; background: transparent; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 2px; }
QScrollBar::handle:vertical { background: __SCROLL_BG__; border-radius: 3px; min-height: 30px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
)");

    tmpl.replace(QStringLiteral("__FONT__"), effectiveFont)
        .replace(QStringLiteral("__ACCENT__"), tokens.accent)
        .replace(QStringLiteral("__HOVER_BG__"), tokens.hoverBg)
        .replace(QStringLiteral("__PRESSED_BG__"), tokens.pressedBg)
        .replace(QStringLiteral("__SELECTED_BG__"), tokens.selectedBg)
        .replace(QStringLiteral("__PRIMARY_HOVER__"), tokens.primaryHover)
        .replace(QStringLiteral("__FG__"), dark ? QStringLiteral("#e8eaed") : QStringLiteral("#202020"))
        .replace(QStringLiteral("__WIN_BG__"), dark ? QStringLiteral("#1e1e20") : QStringLiteral("#f3f3f3"))
        .replace(QStringLiteral("__CARD_BG__"), dark ? QStringLiteral("#28292c") : QStringLiteral("white"))
        .replace(QStringLiteral("__CARD_BORDER__"), dark ? QStringLiteral("#3c4043") : QStringLiteral("#e6e6e6"))
        .replace(QStringLiteral("__BTN_BG__"), dark ? QStringLiteral("#2d2e32") : QStringLiteral("white"))
        .replace(QStringLiteral("__CTRL_BORDER__"), dark ? QStringLiteral("#44474e") : QStringLiteral("#dcdcdc"))
        .replace(QStringLiteral("__DIS_FG__"), dark ? QStringLiteral("#757980") : QStringLiteral("#999"))
        .replace(QStringLiteral("__DIS_BG__"), dark ? QStringLiteral("#252629") : QStringLiteral("#f7f7f7"))
        .replace(QStringLiteral("__DIS_BORDER__"), dark ? QStringLiteral("#35383d") : QStringLiteral("#e8e8e8"))
        .replace(QStringLiteral("__SEL_FG__"), dark ? QStringLiteral("#ffffff") : QStringLiteral("#202020"))
        .replace(QStringLiteral("__MENU_BORDER__"), dark ? QStringLiteral("#3c4043") : QStringLiteral("#dedede"))
        .replace(QStringLiteral("__SCROLL_BG__"), dark ? QStringLiteral("#5f6368") : QStringLiteral("#c6c6c6"));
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

    QPalette palette;
    palette.setColor(QPalette::Window, QColor(isDark ? QStringLiteral("#1e1e20") : QStringLiteral("#f3f3f3")));
    palette.setColor(QPalette::WindowText, QColor(isDark ? QStringLiteral("#e8eaed") : QStringLiteral("#202020")));
    palette.setColor(QPalette::Base, QColor(isDark ? QStringLiteral("#28292c") : QStringLiteral("#ffffff")));
    palette.setColor(QPalette::AlternateBase, QColor(isDark ? QStringLiteral("#222326") : QStringLiteral("#f7f7f7")));
    palette.setColor(QPalette::Text, QColor(isDark ? QStringLiteral("#e8eaed") : QStringLiteral("#202020")));
    palette.setColor(QPalette::Button, QColor(isDark ? QStringLiteral("#2d2e32") : QStringLiteral("#ffffff")));
    palette.setColor(QPalette::ButtonText, QColor(isDark ? QStringLiteral("#e8eaed") : QStringLiteral("#202020")));
    palette.setColor(QPalette::Highlight, accentColor);
#ifdef _WIN32
    if (app.platformName() == QStringLiteral("windows")) {
        const auto controlAccent = windowsControlAccent(app.styleHints()->colorScheme());
        if (controlAccent.isValid()) palette.setColor(QPalette::Accent, controlAccent);
    }
#endif
    palette.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#ffffff")));
    palette.setColor(QPalette::PlaceholderText, QColor(isDark ? QStringLiteral("#9aa0a6") : QStringLiteral("#888888")));
    const QColor disFg(isDark ? QStringLiteral("#757980") : QStringLiteral("#999999"));
    palette.setColor(QPalette::Disabled, QPalette::Text, disFg);
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disFg);

    const int iconLevel = (settings.toolbar_icon_size >= 0 && settings.toolbar_icon_size <= 2) ? settings.toolbar_icon_size : 1;
    app.setProperty("themeMode", normalizedMode);
    app.setProperty("effectiveDarkMode", isDark);
    app.setProperty("toolbarIconSizeLevel", iconLevel);
    app.setProperty("toolbarIconSizeScale", toolbarIconScale(iconLevel));
    app.setPalette(palette);
    app.setFont(QFont(fontFamily));
    app.setStyleSheet(buildAppStylesheet(fontFamily, accentColor, isDark));
    app.setWindowIcon(appIcon(accentColor));
}

QPixmap officialBrandPixmap() {
    QPixmap pix(QStringLiteral(":/pixelpin/icons/pixelpin.png"));
    if (!pix.isNull()) {
        return pix;
    }
    const QString appDir = QCoreApplication::applicationDirPath();
    for (const QString& rel : {
             QStringLiteral("/assets/icons/pixelpin.png"),
             QStringLiteral("/../assets/icons/pixelpin.png"),
             QStringLiteral("/../../assets/icons/pixelpin.png")}) {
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
    QIcon ico(QStringLiteral(":/pixelpin/icons/pixelpin.ico"));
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

}  // namespace pixelpin::ui
