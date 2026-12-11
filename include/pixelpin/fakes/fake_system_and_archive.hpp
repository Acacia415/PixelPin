#pragma once

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <span>
#include <stop_token>
#include <string>
#include <utility>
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

    std::string savePin(const contracts::PinArchiveItem& item, int32_t maxClosedHistory = 99999) override {
        auto copy = item;
        if (copy.id.empty()) copy.id = "pin-" + std::to_string(++seq_);
        const auto key = copy.id;
        if (const auto pos = std::ranges::find(pins_, key, &contracts::PinArchiveItem::id); pos != pins_.end()) *pos = std::move(copy);
        else pins_.push_back(std::move(copy));
        if (item.closedAtEpochNs) trimClosedPins(maxClosedHistory);
        return key;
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

    bool discardClosedPin(const std::string& pinId, int64_t closedAtEpochNs) override {
        return std::erase_if(pins_, [&](const auto& pin) { return pin.id == pinId && pin.closedAtEpochNs == closedAtEpochNs; }) != 0;
    }
    int32_t pruneInvalidClosedPins() override {
        return int32_t(std::erase_if(pins_, [](const auto& pin) { return pin.closedAtEpochNs && pin.image.empty(); }));
    }
    bool hasClosedPins() const override {
        return std::ranges::any_of(pins_, [](const auto& pin) { return pin.closedAtEpochNs.has_value(); });
    }
    void trimClosedPins(int32_t limit) override {
        std::vector<std::pair<int64_t, std::string>> closed;
        for (const auto& pin : pins_) if (pin.closedAtEpochNs) closed.emplace_back(*pin.closedAtEpochNs, pin.id);
        limit = std::max(0, limit);
        if (closed.size() <= std::size_t(limit)) return;
        std::ranges::sort(closed, std::greater{});
        for (auto it = closed.begin() + limit; it != closed.end(); ++it) removePin(it->second);
    }

    void recordCaptureArea(const contracts::PixelRect& area, int32_t maxHistory = 100) override {
        if (maxHistory <= 0 || !area.isValid()) return;
        if (areas_.empty() || areas_.back() != area) areas_.push_back(area);
        trimCaptureAreas(maxHistory);
    }

    [[nodiscard]] std::vector<contracts::PixelRect> recentCaptureAreas() const override { return areas_; }
    void trimCaptureAreas(int32_t limit) override {
        limit = std::max(0, limit);
        if (areas_.size() > std::size_t(limit)) areas_.erase(areas_.begin(), areas_.end() - limit);
    }
    bool recordScreenshot(const contracts::ImageBuffer& frame, contracts::PixelRect frameBounds,
                          contracts::PixelRect selection, contracts::PixelPoint desktopOrigin, int32_t maxHistory) override {
        if (frame.empty() || !frameBounds.isValid() || !selection.isValid() || maxHistory <= 0) return false;
        const auto key = std::to_string(++seq_);
        frameBounds.x -= desktopOrigin.x;
        frameBounds.y -= desktopOrigin.y;
        selection.x -= desktopOrigin.x;
        selection.y -= desktopOrigin.y;
        const std::scoped_lock lock(screenshotMutex_);
        screenshots_.push_back({{key, key + ".png", selection, frameBounds}, frame});
        if (screenshots_.size() > static_cast<std::size_t>(maxHistory))
            screenshots_.erase(screenshots_.begin(), screenshots_.end() - maxHistory);
        return true;
    }
    std::vector<contracts::ScreenshotHistoryEntry> listScreenshots(int32_t limit = 99999) const override {
        const std::scoped_lock lock(screenshotMutex_);
        std::vector<contracts::ScreenshotHistoryEntry> result;
        const auto count = std::min(screenshots_.size(), std::size_t(std::max(0, limit)));
        for (auto it = screenshots_.end() - count; it != screenshots_.end(); ++it) result.push_back(it->first);
        return result;
    }
    contracts::ImageBuffer readScreenshotFrame(const contracts::ScreenshotHistoryEntry& entry) const override {
        const std::scoped_lock lock(screenshotMutex_);
        for (const auto& [metadata, frame] : screenshots_) if (metadata.key == entry.key) return frame;
        return {};
    }
    bool removeScreenshot(const std::string& key) override {
        const std::scoped_lock lock(screenshotMutex_);
        return std::erase_if(screenshots_, [&](const auto& entry) { return entry.first.key == key; }) != 0;
    }
    void trimScreenshots(int32_t limit) override {
        const std::scoped_lock lock(screenshotMutex_);
        limit = std::max(0, limit);
        if (screenshots_.size() > std::size_t(limit)) screenshots_.erase(screenshots_.begin(), screenshots_.end() - limit);
    }
private:
    uint64_t seq_ = 0;
    std::vector<contracts::PinGroup> groups_;
    std::vector<contracts::PinArchiveItem> pins_;
    std::vector<contracts::PixelRect> areas_;
    mutable std::mutex screenshotMutex_;
    std::vector<std::pair<contracts::ScreenshotHistoryEntry, contracts::ImageBuffer>> screenshots_;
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
