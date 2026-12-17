#pragma once

#include <optional>

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QPixmap>
#include <QString>

#include "swooframe/contracts/settings_data.hpp"

class QApplication;

namespace swooframe::ui {

inline constexpr const char* kDefaultAccentHex = "#3388ff";
inline constexpr const char* kDefaultThemeColorHex = "#ff3388ff";
inline constexpr const char* kDefaultTrayIconColorHex = "#ffffffff";

struct AccentTokens {
    QString accent;
    QString hoverBg;
    QString pressedBg;
    QString selectedBg;
    QString primaryHover;
};

void ensureFoundationIconsInitialized();

[[nodiscard]] double toolbarIconScale(int level = 1) noexcept;

[[nodiscard]] AccentTokens deriveAccentTokens(
    const QColor& accentColor = QColor(QStringLiteral("#ff3388ff")),
    bool dark = false);

[[nodiscard]] int detectSystemAppsLightMode() noexcept;
[[nodiscard]] int detectSystemTaskbarLightMode() noexcept;

[[nodiscard]] bool resolveEffectiveDarkMode(
    int themeMode = 0,
    std::optional<int> systemModeOverride = std::nullopt) noexcept;

[[nodiscard]] QString buildAppStylesheet(
    const QString& fontFamily = QStringLiteral("Microsoft YaHei UI"),
    const QColor& accentColor = QColor(QStringLiteral("#ff3388ff")),
    bool dark = false);

void applyTheme(QApplication& app, const contracts::SettingsData& settings);

[[nodiscard]] QPixmap officialBrandPixmap();

[[nodiscard]] QIcon appIcon(const QColor& accentColor = QColor(QStringLiteral("#3388ff")));

[[nodiscard]] QPixmap monochromeTrayPixmap(int size = 64);

[[nodiscard]] QPixmap tintTrayPixmap(const QPixmap& tmpl, const QColor& color);

[[nodiscard]] QIcon buildTrayIcon(
    const QString& mode = QStringLiteral("auto"),
    const QColor& customColor = QColor(QStringLiteral("#ffffffff")),
    const QColor& accentColor = QColor(QStringLiteral("#ff3388ff")),
    bool shortcutsDisabled = false,
    std::optional<int> systemLightStateOverride = std::nullopt);

[[nodiscard]] QFont labelFont(qreal pointSize, bool bold = false, bool mono = false);

}  // namespace swooframe::ui
