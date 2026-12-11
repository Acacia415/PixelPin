#include "app_controller.hpp"

#include <algorithm>

#include <QJsonObject>
#include <QTimer>

#include "ui/pin/pin_window.hpp"

namespace pixelpin::app {

void AppController::togglePinsVisibility() {
    const bool anyHidden = std::ranges::any_of(openPins_, [](const auto& pin) {
        return pin && !pin->isClosed() && pin->isUserHidden();
    });
    setPinsUserHidden(!anyHidden);
}

void AppController::restoreLastClosedPin() {
    if (!services_.pinArchive) return;
    std::optional<contracts::PinArchiveItem> active, fallback;
    const bool byCreation = currentSettings().pin_restore_order == 1;
    for (const auto& group : services_.pinArchive->listGroups()) {
        auto& best = group.active ? active : fallback;
        for (auto& item : services_.pinArchive->loadGroupPins(group.id)) {
            if (!item.closedAtEpochNs) continue;
            const bool existing = std::ranges::any_of(openPins_, [&](const auto& pin) {
                return pin && !pin->isClosed() && pin->archiveId() == QString::fromStdString(item.id);
            });
            if (existing) continue;
            const auto rank = [byCreation](const auto& pin) {
                const auto closed = pin.closedAtEpochNs.value_or(0);
                return byCreation ? std::pair{pin.createdAtEpochMs, closed} : std::pair{closed, pin.createdAtEpochMs};
            };
            if (!best || rank(item) > rank(*best)) best = std::move(item);
        }
    }
    if (active) restorePinFromHistory(*active);
    else if (fallback) restorePinFromHistory(*fallback);
}

void AppController::dispatchCustomAction(const QJsonObject& action) {
    if (!action.value("enabled").toBool(true)) return;
    const auto command = action.value("command").toString();
    const auto variant = action.value("variant").toString();
    if (command == QStringLiteral("screenshot")) {
        triggerCapture(variant == QStringLiteral("copy") ? QStringLiteral("copy") : QString{},
                       variant == QStringLiteral("polygon"));
    } else if (command == QStringLiteral("delayScreenshot")) {
        delayedCaptureTimer_.start(3000);
    } else if (command == QStringLiteral("restorePin")) {
        restoreLastClosedPin();
    } else if (command == QStringLiteral("pinWindows")) {
        if (variant == QStringLiteral("hideShow")) togglePinsVisibility();
        else if (variant == QStringLiteral("closeAll")) {
            for (const auto& pin : openPins_) if (pin && !pin->isClosed()) pin->requestClose();
        } else if (variant == QStringLiteral("togglePenetration")) {
            const bool enable = std::ranges::any_of(openPins_, [](const auto& pin) {
                return pin && !pin->isClosed() && !pin->isClickThrough();
            });
            for (const auto& pin : openPins_) if (pin && !pin->isClosed()) pin->setClickThrough(enable);
        }
    } else {
        handleDesktopActionKey(command);
    }
}

}  // namespace pixelpin::app
