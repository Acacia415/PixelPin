#include "ui/workflows/recorder_hud_window.hpp"

#include <QMenu>
#include <QPushButton>

namespace swooframe::ui {

void RecorderHudWindow::populateAudioMenu(QMenu& menu, contracts::RecordingAudioSource source) {
    menu.clear();
    const bool system = source == contracts::RecordingAudioSource::System;
    auto& selected = system ? systemDevice_ : microphoneDevice_;
    auto* control = system ? sysAudioBtn_ : micBtn_;
    auto devices = recorder_->audioDevices(source);
    devices.insert(devices.begin(), contracts::RecordingAudioDevice{{}, "系统默认设备"});
    for (const auto& device : devices) {
        const auto label = QString::fromStdString(device.label);
        auto* action = menu.addAction(label);
        action->setCheckable(true);
        action->setChecked(device.id == selected);
        connect(action, &QAction::triggered, this, [this, &menu, action, system, label, id = device.id, control] {
            for (auto* choice : menu.actions()) choice->setChecked(choice == action);
            (system ? systemDevice_ : microphoneDevice_) = id;
            control->setToolTip(QStringLiteral("%1 · %2").arg(control->accessibleName(), label));
        });
    }
}

}  // namespace swooframe::ui
