#pragma once

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"

namespace swooframe::tests {

// Model permissions inherited from the launcher, independent of run_as_admin.
class ElevatedSystemIntegration final : public contracts::ISystemIntegration {
public:
    bool isRunningAsAdmin() const override { return true; }
    bool requestRestartAsAdmin(std::span<const std::string>) override { return false; }
    bool isAutorunEnabled() const override { return false; }
    bool setAutorunEnabled(bool, const std::filesystem::path&) override { return false; }
    bool syncInstallerAutorun(const std::filesystem::path&) override { return false; }
    int explorerContextMenuMode() const override { return 0; }
    bool setExplorerContextMenuMode(int, const std::filesystem::path&) override { return false; }
};

}  // namespace swooframe::tests
