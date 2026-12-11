#include "app_controller.hpp"

#include "ui/desktop/fixed_toolbar_widget.hpp"
#include "ui/workflows/history_center_dialog.hpp"

namespace pixelpin::app {

void AppController::refreshHistoryEntry() {
    if (!desktopEntry_) return;
    const auto& archive = services_.pinArchive;
    desktopEntry_->setHistoryEntryEnabled(archive && (archive->hasClosedPins() || !archive->listScreenshots(1).empty()));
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

}  // namespace pixelpin::app
