#include "app_controller.hpp"

#include <algorithm>
#include <utility>

#include <QApplication>
#include <QJsonArray>
#include <QJsonObject>

#include "ui/desktop/fixed_toolbar_widget.hpp"
#include "ui/desktop/floating_ball_widget.hpp"
#include "ui/foundation/ocr_application_language.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/settings/custom_shortcut_actions.hpp"
#include "ui/settings/settings_dialog_shell.hpp"
#include "ui/workflows/history_center_dialog.hpp"

namespace pixelpin::app {
namespace {

struct TrayText {
    const char *tooltip, *admin, *capture, *polygon, *longShot, *record, *translate, *pin;
    const char *restoreLast, *restoreInteractions, *managePins, *bringIntoView, *allThumbnails, *exitThumbnails;
    const char *toggleVisibility, *closeAll, *destroyAll, *restoreInteraction, *clearClosed;
    const char *disableShortcuts, *disableFullscreen, *configuration, *showToolbar, *quit;
};

const TrayText& trayText(const std::string& language) {
    static constexpr TrayText simplified{
        "PixelPin · 截图与贴图", "管理员权限", "截图", "多边形截图", "长截图", "录制屏幕", "截图翻译", "贴出剪贴板图片",
        "恢复上次关闭的贴图", "恢复所有贴图交互", "贴图管理", "调整全部贴图至可见", "全部设为缩略图", "全部取消缩略图",
        "全部隐藏 / 显示", "关闭全部贴图", "销毁全部贴图", "恢复贴图交互", "清空关闭历史",
        "禁用快捷键", "全屏游戏时禁用快捷键", "配置", "显示桌面工具栏", "退出",
    };
    static constexpr TrayText traditional{
        "PixelPin · 截圖與貼圖", "系統管理員權限", "截圖", "多邊形截圖", "長截圖", "錄製螢幕", "截圖翻譯", "貼出剪貼簿圖片",
        "復原上次關閉的貼圖", "復原所有貼圖互動", "貼圖管理", "調整全部貼圖至可見", "全部設為縮圖", "全部取消縮圖",
        "全部隱藏 / 顯示", "關閉全部貼圖", "銷毀全部貼圖", "復原貼圖互動", "清空關閉歷史",
        "停用快速鍵", "全螢幕遊戲時停用快速鍵", "設定", "顯示桌面工具列", "結束",
    };
    static constexpr TrayText english{
        "PixelPin · Capture & Pin", "Administrator rights", "Capture", "Polygon Capture", "Long Screenshot",
        "Record Screen", "Translate Capture", "Pin Clipboard", "Restore Last Closed Pin", "Restore All Pin Interactions",
        "Pin Manager", "Bring All Pins Into View", "Set All to Thumbnail", "Exit All Thumbnails", "Hide / Show All Pins",
        "Close All Pins", "Destroy All Pins", "Restore Pin Interaction", "Clear Closed History",
        "Disable Shortcuts", "Disable Shortcuts in Fullscreen Game", "Configuration", "Show Desktop Toolbar", "Quit",
    };
    const auto effective = ui::ocrApplicationLanguage(language);
    if (effective == "zh-Hans-CN") return simplified;
    if (effective == "zh-Hant-TW") return traditional;
    return english;
}

}  // namespace

void AppController::buildTrayMenu() {
    trayMenu_ = std::make_unique<QMenu>();
    const auto settings = currentSettings();
    const auto& text = trayText(settings.app_language);
    auto addItem = [this](QMenu& menu, const char* title, auto handler) {
        auto* action = menu.addAction(QString::fromUtf8(title));
        connect(action, &QAction::triggered, this, std::move(handler));
        return action;
    };
    auto eachPin = [this](auto operation) {
        const auto pins = openPins_;
        for (const auto& pin : pins) if (pin && !pin->isClosed()) operation(*pin);
    };
    auto restoreInteractions = [eachPin]() { eachPin([](ui::PinWindow& pin) { pin.setClickThrough(false); }); };
    auto& tray = *trayMenu_;
    addItem(tray, text.capture, [this] { triggerCapture(); });
    addItem(tray, text.polygon, [this] { triggerCapture({}, true); });
    addItem(tray, text.longShot, [this] { triggerCapture(QStringLiteral("long_shot")); });
    addItem(tray, text.record, [this] { triggerCapture(QStringLiteral("record")); });
    addItem(tray, text.translate, [this] { triggerCapture(QStringLiteral("translate")); });
    addItem(tray, text.pin, [this] { triggerPinAction(); });
    auto* restoreLast = addItem(tray, text.restoreLast, [this] { restoreLastClosedPin(); });
    auto* restoreAll = addItem(tray, text.restoreInteractions, restoreInteractions);

    auto& manager = *tray.addMenu(QString::fromUtf8(text.managePins));
    auto* bring = addItem(manager, text.bringIntoView, [eachPin] {
        eachPin([](ui::PinWindow& pin) { pin.ensureDisplayed(); });
    });
    auto* thumbnails = addItem(manager, text.allThumbnails, [eachPin] {
        eachPin([](ui::PinWindow& pin) { if (!pin.isLocked()) pin.setThumbnailCollapsed(true); });
    });
    auto* unthumbnail = addItem(manager, text.exitThumbnails, [eachPin] {
        eachPin([](ui::PinWindow& pin) { if (!pin.isLocked()) pin.setThumbnailCollapsed(false); });
    });
    auto* visibility = addItem(manager, text.toggleVisibility, [this] { togglePinsVisibility(); });
    auto* close = addItem(manager, text.closeAll, [eachPin] {
        eachPin([](ui::PinWindow& pin) { pin.requestClose(); });
    });
    auto* destroy = addItem(manager, text.destroyAll, [eachPin] {
        eachPin([](ui::PinWindow& pin) { pin.closeDiscardedPin(); });
    });
    auto* restore = addItem(manager, text.restoreInteraction, restoreInteractions);
    auto* clear = addItem(manager, text.clearClosed, [this] {
        if (!services_.pinArchive) return;
        services_.pinArchive->trimClosedPins(0);
        if (historyDialog_) historyDialog_->refresh();
        refreshHistoryEntry();
    });
    manager.addSeparator();
    addItem(manager, "历史记录", [this] { openHistoryCenter(); });
    auto* restoreGroup = addItem(manager, "恢复当前组上次关闭的贴图", [this] { restoreLastClosedPin(true); });
    addItem(manager, "切换至下一贴图组", [this] { advancePinGroup(); });

    const auto updatePinActions = [this, restoreLast, restoreAll, bring, thumbnails, unthumbnail, visibility,
                                   close, destroy, restore, clear, restoreGroup] {
        const bool anyPins = openPinCount() > 0;
        const bool anyClosed = services_.pinArchive && services_.pinArchive->hasClosedPins();
        const bool through = std::ranges::any_of(openPins_, [](const auto& pin) {
            return pin && !pin->isClosed() && pin->isClickThrough();
        });
        for (auto* action : {bring, thumbnails, unthumbnail, visibility, close, destroy, restore}) action->setEnabled(anyPins);
        for (auto* action : {restoreLast, clear, restoreGroup}) action->setEnabled(anyClosed);
        restoreAll->setEnabled(through);
    };
    updatePinActions();
    connect(&tray, &QMenu::aboutToShow, this, updatePinActions);
    connect(&manager, &QMenu::aboutToShow, this, updatePinActions);

    if (services_.settings) {
        const auto custom = ui::readCustomActions(services_.settings->shortcutPreferences().globalActions);
        for (const auto& value : custom) {
            const auto action = value.toObject();
            if (!action.value("enabled").toBool(true) || !action.value("show_in_tray").toBool()) continue;
            auto* entry = tray.addAction(action.value("name").toString());
            connect(entry, &QAction::triggered, this, [this, action] { dispatchCustomAction(action); });
        }
    }
    const auto toggleShortcut = [this, &tray](const char* title, bool checked, bool fullscreenGame) {
        auto* action = tray.addAction(QString::fromUtf8(title));
        action->setCheckable(true);
        action->setChecked(checked);
        connect(action, &QAction::toggled, this, [this, fullscreenGame](bool enabled) {
            QTimer::singleShot(0, this, [this, enabled, fullscreenGame] {
                setTrayShortcutPreference(enabled, fullscreenGame);
            });
        });
    };
    toggleShortcut(text.disableShortcuts, settings.shortcuts_disabled, false);
    toggleShortcut(text.disableFullscreen, settings.shortcuts_disable_fullscreen_game, true);
    tray.addSeparator();
    addItem(tray, text.configuration, [this] { openSettingsCenter(); });
    addItem(tray, text.showToolbar, [this] { restoreDesktopToolbar(); });
    tray.addSeparator();
    addItem(tray, text.quit, [this] {
        emit quitRequested();
        QApplication::quit();
    });
}

void AppController::updateTrayTooltip() {
    if (!trayIcon_) return;
    const auto& text = trayText(currentSettings().app_language);
    auto tooltip = QString::fromUtf8(text.tooltip);
    if (services_.systemIntegration && services_.systemIntegration->isRunningAsAdmin())
        tooltip.append(u'\n').append(QString::fromUtf8(text.admin));
    trayIcon_->setToolTip(tooltip);
}

void AppController::setTrayShortcutPreference(bool disabled, bool fullscreenGame) {
    auto settings = currentSettings();
    if (fullscreenGame) settings.shortcuts_disable_fullscreen_game = disabled;
    else settings.shortcuts_disabled = disabled;
    applyUpdatedSettings(settings);
    if (settingsDialog_) settingsDialog_->applyExternalSettings(currentSettings());
}

void AppController::advancePinGroup() {
    if (!services_.pinArchive) return;
    auto groups = services_.pinArchive->listGroups();
    if (groups.size() < 2) return;
    const auto active = std::ranges::find(groups, true, &contracts::PinGroup::active);
    auto next = active == groups.end() || active + 1 == groups.end() ? groups.begin() : active + 1;
    const auto id = QString::fromStdString(next->id);
    if (historyDialog_) {
        historyDialog_->activatePinGroup(id);
    } else {
        next->active = true;
        if (services_.pinArchive->upsertGroup(*next)) updatePinGroupVisibility(id);
    }
}

void AppController::restoreDesktopToolbar() {
    if (!desktopEntry_) return;
    if (auto settings = currentSettings(); settings.desktop_toolbar_mode == 2) {
        settings.desktop_toolbar_mode = 0;
        applyUpdatedSettings(settings);
        if (settingsDialog_) settingsDialog_->applyExternalSettings(currentSettings());
    }
    desktopEntry_->floatingBall()->resetDocking(true);
}

}  // namespace pixelpin::app
