#pragma once

#include "swooframe/contracts/settings_data.hpp"
#include "ui/desktop/desktop_action_model.hpp"
#include "ui/foundation/dwm_glass_helper.hpp"

class QListWidget;

namespace swooframe::ui {

class DesktopActionOptionsDialog final : public GlassDialog {
public:
    DesktopActionOptionsDialog(const contracts::SettingsData& current, const contracts::SettingsData& defaults,
                               QWidget* parent = nullptr);
    [[nodiscard]] DesktopActionGroups selectedActions() const;

private:
    void populate(const DesktopActionGroups& groups);

    QListWidget* list_ = nullptr;
};

}  // namespace swooframe::ui
