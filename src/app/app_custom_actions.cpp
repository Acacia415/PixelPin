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

void AppController::onPinDragShake(ui::PinWindow* pin) {
    if (!interactiveUi_ || !pin || pin->isClosed() || !currentSettings().pin_hide_on_shake ||
        (pinShakeOwner_ && pinShakeOwner_ != pin && !pinShakeOwner_->isClosed())) return;
    const bool hidden = std::ranges::any_of(openPins_, [](const auto& candidate) {
        return candidate && !candidate->isClosed() && candidate->isUserHidden();
    });
    if (!hidden && openPinCount() <= 1) return;
    if (hidden) {
        setPinsUserHidden(false);
    } else {
        setPinsUserHidden(true, pin);
        pinShakeOwner_ = pin;
    }
    if (trayIcon_ && trayIcon_->isVisible()) {
        const QString message = hidden ? QStringLiteral("已显示全部贴图") : QStringLiteral("已隐藏其他贴图");
        trayIcon_->showMessage(QStringLiteral("PixelPin"), message, QSystemTrayIcon::Information, 3000);
    }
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
