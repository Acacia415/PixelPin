#pragma once

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "pixelpin/contracts/i_ai_toolbox_and_system.hpp"

namespace pixelpin::fakes {

class FakePinArchiveStore final : public contracts::IPinArchiveStore {
public:
    FakePinArchiveStore() { groups_.push_back({"default", "Default", true, 0}); }

    [[nodiscard]] std::vector<contracts::PinGroup> listGroups() const override { return groups_; }

    bool upsertGroup(const contracts::PinGroup& group) override {
        for (auto& g : groups_) {
            if (group.active) g.active = false;
        }
        for (auto& g : groups_) {
            if (g.id == group.id) { g = group; return true; }
        }
        groups_.push_back(group);
        return true;
    }

    bool deleteGroup(const std::string& groupId) override {
        if (groupId == "default") { return false; }
        const auto oldSize = groups_.size();
        groups_.erase(std::remove_if(groups_.begin(), groups_.end(),
                                     [&](const auto& g) { return g.id == groupId; }), groups_.end());
        return groups_.size() != oldSize;
    }

    std::string savePin(const contracts::PinArchiveItem& item) override {
        auto copy = item;
        if (copy.id.empty()) { copy.id = "pin-" + std::to_string(++seq_); }
        for (auto& p : pins_) {
            if (p.id == copy.id) { p = copy; return copy.id; }
        }
        pins_.push_back(copy);
        return copy.id;
    }

    [[nodiscard]] std::vector<contracts::PinArchiveItem> loadGroupPins(
        const std::string& groupId, bool includeClosed = true) const override {
        std::vector<contracts::PinArchiveItem> out;
        for (const auto& p : pins_) {
            if (p.groupId == groupId && (includeClosed || !p.closedAtEpochNs)) out.push_back(p);
        }
        return out;
    }

    bool removePin(const std::string& pinId) override {
        const auto oldSize = pins_.size();
        pins_.erase(std::remove_if(pins_.begin(), pins_.end(),
                                   [&](const auto& p) { return p.id == pinId; }), pins_.end());
        return pins_.size() != oldSize;
    }

    void recordCaptureArea(const contracts::PixelRect& area, int32_t maxHistory = 100) override {
        if (!area.isValid()) { return; }
        areas_.push_back(area);
        if (maxHistory > 0 && static_cast<int32_t>(areas_.size()) > maxHistory) {
            areas_.erase(areas_.begin());
        }
    }

    [[nodiscard]] std::vector<contracts::PixelRect> recentCaptureAreas() const override { return areas_; }

private:
    uint64_t seq_ = 0;
    std::vector<contracts::PinGroup> groups_;
    std::vector<contracts::PinArchiveItem> pins_;
    std::vector<contracts::PixelRect> areas_;
};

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

}  // namespace pixelpin::fakes
