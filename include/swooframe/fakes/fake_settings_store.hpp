#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::fakes {

class FakeSettingsStore final : public contracts::ISettingsStore {
public:
    FakeSettingsStore() {
        const char* envDrive = std::getenv("SWOOFRAME_ENFORCE_DRIVE");
        if (envDrive && std::isalpha(static_cast<unsigned char>(envDrive[0]))) {
            const char d = static_cast<char>(std::toupper(static_cast<unsigned char>(envDrive[0])));
            policy_.enforcedDrive = std::string(1, d) + ":";
        }
        const char* envData = std::getenv("SWOOFRAME_DATA_DIR");
        if (envData && envData[0] != '\0') {
            policy_.dataDirectory = std::filesystem::path(envData);
        } else {
            policy_.dataDirectory = std::filesystem::current_path() / "data";
        }
        policy_.bundleRoot = std::filesystem::current_path();
        policy_.executableDir = policy_.bundleRoot;
    }

    [[nodiscard]] contracts::StoragePolicyInfo storagePolicy() const override { return policy_; }

    [[nodiscard]] bool isStoragePathAllowed(
        const std::filesystem::path& targetPath, bool requireAbsolute = false) const override {
        if (targetPath.empty()) {
            return false;
        }
        if (requireAbsolute && !targetPath.is_absolute()) {
            return false;
        }
        if (!policy_.enforcedDrive.has_value()) {
            return true;
        }
        const auto resolved = std::filesystem::weakly_canonical(targetPath);
        std::string root = resolved.root_name().string();
        for (char& c : root) {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        }
        return root == *policy_.enforcedDrive;
    }

    [[nodiscard]] contracts::SettingsData current() const override { return current_; }
    [[nodiscard]] contracts::SettingsData defaults() const override { return {}; }

    contracts::SettingsIoResult load() override {
        ++loadCount_;
        return {true, {}, {}};
    }

    [[nodiscard]] contracts::ShortcutPreferences shortcutPreferences() const override { return shortcuts_; }

    contracts::SettingsIoResult save(const contracts::SettingsData& data,
        const std::optional<contracts::ShortcutPreferences>& shortcuts = std::nullopt) override {
        if (!isStoragePathAllowed(policy_.dataDirectory)) {
            return {false, "Data directory violates SWOOFRAME_ENFORCE_DRIVE", {}};
        }
        auto result = stage(data, shortcuts);
        persisted_ = current_;
        persistedShortcuts_ = shortcuts_;
        ++saveCount_;
        return result;
    }

    contracts::SettingsIoResult stage(const contracts::SettingsData& data,
        const std::optional<contracts::ShortcutPreferences>& shortcuts = std::nullopt) override {
        std::vector<std::string> clamped;
        current_ = validate(data, &clamped);
        if (shortcuts) shortcuts_ = *shortcuts;
        return {true, {}, clamped};
    }

    contracts::SettingsIoResult stageImport(const std::filesystem::path& inputPath,
                                            const contracts::PixconfImportOptions& options = {}) override {
        return importPixconf(inputPath, options);
    }

    contracts::SettingsIoResult commit() override {
        if (current_ == persisted_ && shortcuts_.globalActions == persistedShortcuts_.globalActions &&
            shortcuts_.builtinOverrides == persistedShortcuts_.builtinOverrides) return {};
        return save(current_, shortcuts_);
    }

    [[nodiscard]] contracts::SettingsData validate(
        const contracts::SettingsData& candidate,
        std::vector<std::string>* clampedFields = nullptr) const override {
        contracts::SettingsData out = candidate;
        auto clampInt = [&](int& field, int lo, int hi, const char* name) {
            if (field < lo || field > hi) {
                field = std::clamp(field, lo, hi);
                if (clampedFields) {
                    clampedFields->emplace_back(name);
                }
            }
        };
        clampInt(out.desktop_idle_opacity, 10, 100, "desktop_idle_opacity");
        clampInt(out.pin_default_opacity, 10, 100, "pin_default_opacity");
        clampInt(out.save_quality, 1, 100, "save_quality");
        clampInt(out.record_fps, 1, 120, "record_fps");
        return out;
    }

    contracts::SettingsIoResult exportPixconf(
        const std::filesystem::path& outputPath, const contracts::PixconfExportOptions&) const override {
        if (!isStoragePathAllowed(outputPath)) {
            return {false, "Export path violates SWOOFRAME_ENFORCE_DRIVE", {}};
        }
        std::filesystem::create_directories(outputPath.parent_path());
        std::ofstream ofs(outputPath, std::ios::binary);
        if (!ofs) {
            return {false, "Failed to open export path", {}};
        }
        ofs << "{\"pixconf_fake\":true,\"capture_hotkey\":\"" << current_.capture_hotkey << "\"}";
        return {true, {}, {}};
    }

    contracts::SettingsIoResult importPixconf(
        const std::filesystem::path& inputPath, const contracts::PixconfImportOptions&) override {
        if (!std::filesystem::exists(inputPath)) {
            return {false, "Pixconf file does not exist", {}};
        }
        return {true, {}, {}};
    }

    [[nodiscard]] int loadCount() const noexcept { return loadCount_; }
    [[nodiscard]] int saveCount() const noexcept { return saveCount_; }

private:
    contracts::StoragePolicyInfo policy_{};
    contracts::ShortcutPreferences shortcuts_;
    contracts::ShortcutPreferences persistedShortcuts_;
    contracts::SettingsData current_{};
    contracts::SettingsData persisted_{};
    int loadCount_ = 0;
    int saveCount_ = 0;
};

}  // namespace swooframe::fakes
