#include "app_controller.hpp"

#include <QMenu>

#include "ui/desktop/fixed_toolbar_widget.hpp"
#include "ui/overlay/annotation_session_preferences.hpp"
#include "ui/pin/pin_window.hpp"
#include "ui/workflows/history_center_dialog.hpp"

namespace swooframe::app {

void AppController::applyUpdatedSettings(const contracts::SettingsData& updated, bool persistToStore) {
    if (persistToStore && services_.settings) {
        (void)services_.settings->save(updated);
    }
    refreshAppearanceAndIcons();
    bindConfiguredHotkeys();
    const auto effective = services_.settings && persistToStore ? currentSettings() : updated;
    if (syncSystemPreferencesEnabled_) syncSystemPreferences(effective);
    syncReleasePreferences(effective);
    ignoreCopyMacros_ = effective.ignore_copy_macros;
    applyHistoryLimits(effective);
    if (globalAnnotationSerial_ && !effective.serial_global_counting) ui::resetGlobalAnnotationSerial(services_.settings.get());
    globalAnnotationSerial_ = effective.serial_global_counting;
    for (const auto& pin : openPins_) {
        if (pin) pin->applySettings(effective);
    }
    if (desktopEntry_) {
        desktopEntry_->applySettings(updated);
    }
    if (trayMenu_) {
        buildTrayMenu();
        if (trayIcon_) {
            trayIcon_->setContextMenu(trayMenu_.get());
            updateTrayTooltip();
        }
    }
    emit applicationSettingsChanged(effective);
}

void AppController::refreshHistoryEntry() {
    if (!desktopEntry_) return;
    const auto& archive = services_.pinArchive;
    desktopEntry_->setHistoryEntryEnabled(archive && (archive->hasClosedPins() || !archive->listScreenshots(1).empty()));
}

void AppController::onPinGroupMembersChanged(const QString& previousGroup, const QString& destination) {
    for (const auto& pin : openPins_) {
        if (!pin || pin->isClosed() || pin->groupId() != previousGroup) continue;
        if (destination.isEmpty()) pin->closeDiscardedPin();
        else pin->setGroupId(destination);
    }
    if (historyDialog_) updatePinGroupVisibility(historyDialog_->activeGroupId());
}

void AppController::applyHistoryLimits(const contracts::SettingsData& settings) {
    const HistoryLimits next{settings.capture_history_areas_limit, settings.capture_history_screenshots_limit,
                             settings.pin_history_limit};
    if (services_.pinArchive && historyLimits_) {
        const auto old = *historyLimits_;
        if (next.areas < old.areas) services_.pinArchive->trimCaptureAreas(next.areas);
        if (next.screenshots < old.screenshots) services_.pinArchive->trimScreenshots(next.screenshots);
        if (next.pins < old.pins) services_.pinArchive->trimClosedPins(next.pins);
        if (next.screenshots < old.screenshots || next.pins < old.pins) {
            refreshHistoryEntry();
            if (historyDialog_) historyDialog_->refresh();
        }
    }
    historyLimits_ = next;
}

}  // namespace swooframe::app
