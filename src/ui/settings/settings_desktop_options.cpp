#include "settings_dialog_shell.hpp"

#include "ui/desktop/desktop_action_options.hpp"

namespace swooframe::ui {

void SettingsDialogShell::openDesktopOptions() {
    DesktopActionOptionsDialog dialog(data_, defaults_, isVisible() ? this : nullptr);
    if (dialog.exec() != QDialog::Accepted) return;

    const auto groups = dialog.selectedActions();
    data_.desktop_always_show = groups.alwaysShow.join(u',').toStdString();
    data_.desktop_more = groups.more.join(u',').toStdString();
    data_.desktop_always_hide = groups.alwaysHide.join(u',').toStdString();
    notifyFieldMutated();
}

}  // namespace swooframe::ui
