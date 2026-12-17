#pragma once

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <span>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"
#include "swooframe/fakes/fake_pin_archive_store.hpp"

namespace swooframe::fakes {

class FakeSystemIntegration final : public contracts::ISystemIntegration {
public:
    [[nodiscard]] bool isAutorunEnabled() const override { return autorun_; }
    bool setAutorunEnabled(bool enabled, const std::filesystem::path& = {}) override { autorun_ = enabled; return true; }
    bool syncInstallerAutorun(const std::filesystem::path& = {}) override { ++syncCount_; return true; }
    [[nodiscard]] int explorerContextMenuMode() const override { return menuMode_; }
    bool setExplorerContextMenuMode(int mode, const std::filesystem::path& = {}) override { menuMode_ = mode; return true; }
    [[nodiscard]] bool isRunningAsAdmin() const override { return isAdmin_; }
    bool requestRestartAsAdmin(std::span<const std::string> = {}) override { restartRequested_ = true; return true; }
    [[nodiscard]] int syncCount() const noexcept { return syncCount_; }
    [[nodiscard]] bool restartRequested() const noexcept { return restartRequested_; }

private:
    bool autorun_ = false, isAdmin_ = false, restartRequested_ = false;
    int menuMode_ = 1, syncCount_ = 0;
};

class FakeUpdateCoordinator final : public contracts::IUpdateCoordinator {
public:
    [[nodiscard]] contracts::ReleaseInfo checkForUpdates(
        const std::string& curVer, bool = false, std::stop_token st = {}) override {
        if (st.stop_requested()) { return {}; }
        return {false, curVer, curVer, "Up to date (fake)", {}, {}, 0};
    }

    bool downloadAndVerify(
        const contracts::ReleaseInfo& rel, const std::filesystem::path& dest,
        ProgressCallback onProgress = {}, std::stop_token st = {}) override {
        if (st.stop_requested() || dest.empty()) { return false; }
        std::filesystem::create_directories(dest.parent_path());
        std::ofstream ofs(dest, std::ios::binary);
        if (!ofs) { return false; }
        ofs << "FAKE_INSTALLER";
        if (onProgress) { onProgress({rel.assetSizeBytes, rel.assetSizeBytes, true, "Verified"}); }
        return true;
    }

    bool stageTransactionalUpdate(const std::filesystem::path& pkg) override { return std::filesystem::exists(pkg); }
    bool rollbackPendingTransactionIfBroken() override { return true; }
};

}  // namespace swooframe::fakes
