#include "app_controller.hpp"

#include <QCoreApplication>
#include <QLocale>
#include <QVariant>

#include "ui/foundation/ocr_application_language.hpp"

namespace swooframe::app {

void AppController::syncSystemPreferences(const contracts::SettingsData& settings) {
    if (!services_.systemIntegration) return;
    const auto language = ui::ocrApplicationLanguage(settings.app_language);
    const auto labelLanguage = QString::fromStdString(language);
    QLocale::setDefault(QLocale(labelLanguage));
    QCoreApplication::instance()->setProperty("appLanguage", labelLanguage);
    bool ok = true;
    if (appliedAutorun_ != settings.run_after_boot) {
        if (services_.systemIntegration->setAutorunEnabled(settings.run_after_boot))
            appliedAutorun_ = settings.run_after_boot;
        else
            ok = false;
    }
    const auto explorerMenu = std::pair{settings.explorer_context_menu_mode, language};
    if (appliedExplorerMenu_ != explorerMenu) {
        if (services_.systemIntegration->setExplorerContextMenuMode(explorerMenu.first))
            appliedExplorerMenu_ = explorerMenu;
        else
            ok = false;
    }
    if (!ok) showTrayMessage(QStringLiteral("未能同步开机启动或资源管理器右键菜单。"), QSystemTrayIcon::Warning);
}

}  // namespace swooframe::app
