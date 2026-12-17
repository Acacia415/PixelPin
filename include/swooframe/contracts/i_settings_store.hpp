#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "swooframe/contracts/settings_data.hpp"

namespace swooframe::contracts {

struct StoragePolicyInfo {
    std::filesystem::path bundleRoot;
    std::filesystem::path executableDir;
    std::filesystem::path dataDirectory;
    std::optional<std::string> enforcedDrive;  // e.g. "D:" when SWOOFRAME_ENFORCE_DRIVE is set
    bool isPortableMode = false;
};

struct PixconfExportOptions {
    bool includeSecrets = false;
    bool includeSystemLocal = false;
};

struct PixconfImportOptions {
    bool applySecrets = false;
    bool applySystemLocal = false;
};

struct SettingsIoResult {
    bool ok = true;
    std::string errorMessage;
    std::vector<std::string> warnings;
};

struct ShortcutPreferences {
    std::string globalActions;
    std::string builtinOverrides;
};

class ISettingsStore {
public:
    virtual ~ISettingsStore() = default;

    [[nodiscard]] virtual StoragePolicyInfo storagePolicy() const = 0;
    [[nodiscard]] virtual bool isStoragePathAllowed(
        const std::filesystem::path& targetPath, bool requireAbsolute = false) const = 0;

    [[nodiscard]] virtual SettingsData current() const = 0;
    [[nodiscard]] virtual SettingsData defaults() const = 0;

    virtual SettingsIoResult load() = 0;
    [[nodiscard]] virtual ShortcutPreferences shortcutPreferences() const = 0;
    virtual SettingsIoResult save(const SettingsData& data,
                                  const std::optional<ShortcutPreferences>& shortcuts = std::nullopt) = 0;
    // Edits are immediately visible to current(), shortcutPreferences() and export.
    // Only commit writes settings.json. A failed commit keeps the edits for retry.
    virtual SettingsIoResult stage(const SettingsData& data,
                                   const std::optional<ShortcutPreferences>& shortcuts = std::nullopt) = 0;
    virtual SettingsIoResult stageImport(const std::filesystem::path& inputPath,
                                         const PixconfImportOptions& options = {}) = 0;
    virtual SettingsIoResult commit() = 0;
    [[nodiscard]] virtual SettingsData validate(
        const SettingsData& candidate, std::vector<std::string>* clampedFields = nullptr) const = 0;

    virtual SettingsIoResult exportPixconf(
        const std::filesystem::path& outputPath, const PixconfExportOptions& options = {}) const = 0;
    virtual SettingsIoResult importPixconf(
        const std::filesystem::path& inputPath, const PixconfImportOptions& options = {}) = 0;
};

}  // namespace swooframe::contracts
