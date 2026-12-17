#include "settings_internal.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QStringDecoder>

#include <memory>
#include <mutex>

#include "swooframe/contracts/core_factories.hpp"

namespace swooframe::core::config {
namespace {

constexpr int maxSettingsBytes = 8 * 1024 * 1024;

bool sameFile(const Path& a, const Path& b) {
    if (a.empty() || b.empty()) return false;
    std::error_code error;
    if (std::filesystem::equivalent(a, b, error)) return true;
#ifdef _WIN32
    return fileName(a.lexically_normal()).compare(fileName(b.lexically_normal()), Qt::CaseInsensitive) == 0;
#else
    return a.lexically_normal() == b.lexically_normal();
#endif
}

// Qt's parser has already validated the input. Track decoded keys before its last-key-wins
// behavior can hide duplicate records in imports.
bool duplicateKeys(const QByteArray& bytes) {
    std::vector<QSet<QString>> objects;
    for (qsizetype i = 0; i < bytes.size(); ++i) {
        switch (bytes[i]) {
        case '{': objects.emplace_back(); break;
        case '}': objects.pop_back(); break;
        case '"': {
            const auto start = i++;
            while (bytes[i] != '"') {
                if (bytes[i] == '\\') ++i;
                ++i;
            }
            auto next = i + 1;
            while (next < bytes.size() && (bytes[next] == ' ' || bytes[next] == '\r' ||
                   bytes[next] == '\n' || bytes[next] == '\t')) ++next;
            if (next < bytes.size() && bytes[next] == ':') {
                const auto key = QJsonDocument::fromJson("[" + bytes.mid(start, i - start + 1) + "]")
                                     .array().at(0).toString();
                if (objects.back().contains(key)) return true;
                objects.back().insert(key);
            }
            break;
        }
        default: break;
        }
    }
    return false;
}

class SettingsStore final : public contracts::ISettingsStore {
public:
    StoragePolicyInfo storagePolicy() const override { return policy_; }

    bool isStoragePathAllowed(const Path& path, bool requireAbsolute) const override {
        return !permittedPath(policy_, path, requireAbsolute).empty();
    }

    SettingsData defaults() const override { return {}; }

    SettingsData current() const override {
        const std::scoped_lock lock(mutex_);
        return data_;
    }

    SettingsData validate(const SettingsData& candidate, std::vector<std::string>* fields) const override {
        auto data = candidate;
        std::vector<std::string> warnings;
        validateValues(data, policy_, warnings);
        if (fields) fields->insert(fields->end(), warnings.begin(), warnings.end());
        return data;
    }

    SettingsIoResult load() override {
        const std::scoped_lock lock(mutex_);
        const auto path = settingsPath();
        if (path.empty()) return {false, "Settings path violates storage policy", {}};
        if (const auto migration = inheritPreviousData(policy_); !migration.ok) return migration;
        SettingsData candidate;
        if (!QFile::exists(fileName(path))) {
            data_ = candidate;
            unknown_ = {};
            beforeEdit_.reset();
            return {};
        }
        QJsonObject object;
        auto result = readObject(path, object, maxSettingsBytes, true);
        if (!result.ok) return result;
        result = decode(object, candidate, false);
        migrateSaveTemplate(candidate);
        beforeEdit_.reset();
        unknown_ = object;
        if (!object.contains("delay_capture_hotkey")) preserveShortcutOverrides(candidate, unknown_, object);
        data_ = validate(candidate, &result.warnings);
        const auto known = encode({});
        for (const auto& name : known.keys()) unknown_.remove(name);
        const auto invalidShortcuts = invalidShortcutExtensions(data_, unknown_);
        result.warnings.insert(result.warnings.end(), invalidShortcuts.begin(), invalidShortcuts.end());
        return result;
    }

    contracts::ShortcutPreferences shortcutPreferences() const override {
        const std::scoped_lock lock(mutex_);
        auto available = unknown_;
        for (const auto& field : invalidShortcutExtensions(data_, available)) available.remove(QString::fromStdString(field));
        return {available.value("global_shortcut_actions").toString().toStdString(),
                available.value("builtin_shortcut_overrides").toString().toStdString()};
    }

    SettingsIoResult save(const SettingsData& data,
        const std::optional<contracts::ShortcutPreferences>& shortcuts) override {
        return update(data, shortcuts, false);
    }

    SettingsIoResult stage(const SettingsData& data,
        const std::optional<contracts::ShortcutPreferences>& shortcuts) override {
        return update(data, shortcuts, true);
    }

    SettingsIoResult commit() override {
        const std::scoped_lock lock(mutex_);
        if (!beforeEdit_) return {};
        return persist(data_, unknown_, {});
    }

    SettingsIoResult stageImport(const Path& path, const contracts::PixconfImportOptions& options) override {
        return importProfile(path, options, true);
    }

    SettingsIoResult importPixconf(const Path& path, const contracts::PixconfImportOptions& options) override {
        return importProfile(path, options, false);
    }

private:
    SettingsIoResult update(const SettingsData& data, const std::optional<contracts::ShortcutPreferences>& shortcuts,
                            bool deferWrite) {
        const std::scoped_lock lock(mutex_);
        std::vector<std::string> warnings;
        const auto valid = validate(data, &warnings);
        auto extras = unknown_;
        if (shortcuts) {
            extras.insert("global_shortcut_actions", QString::fromStdString(shortcuts->globalActions));
            extras.insert("builtin_shortcut_overrides", QString::fromStdString(shortcuts->builtinOverrides));
        }
        const auto invalid = invalidShortcutExtensions(valid, extras);
        if (!invalid.empty()) {
            const auto prior = invalidShortcutExtensions(data_, unknown_);
            if (shortcuts || invalid != prior) return {false, "Invalid or conflicting shortcut: " + invalid.front(), invalid};
        }
        return apply(valid, extras, std::move(warnings), deferWrite);
    }

    SettingsIoResult exportPixconf(const Path& outputPath,
                                  const contracts::PixconfExportOptions& options) const override {
        const auto path = permittedPath(policy_, outputPath);
        if (path.empty()) return {false, "Export path violates storage policy", {}};
        if (sameFile(path, settingsPath())) return {false, "Cannot export over settings.json", {}};
        const std::scoped_lock lock(mutex_);
        auto extras = unknown_;
        for (const auto& name : invalidShortcutExtensions(data_, extras)) extras.remove(QString::fromStdString(name));
        const bool json = fileName(path.extension()).compare(".json", Qt::CaseInsensitive) == 0;
        const auto profile = json ? encodeProjectProfile(data_, extras, options) : encodeProfile(data_, extras, options);
        return writeObject(path, profile, maxProfileBytes);
    }

    SettingsIoResult importProfile(const Path& inputPath, const contracts::PixconfImportOptions& options,
                                   bool deferWrite) {
        const auto input = permittedPath(policy_, inputPath);
        if (input.empty()) return {false, "Import path violates storage policy", {}};
        QJsonObject object;
        auto result = readObject(input, object, maxProfileBytes, true);
        if (!result.ok) return result;
        const std::scoped_lock lock(mutex_);
        auto candidate = data_;
        auto extras = unknown_;
        result = applyProfile(object, fileName(input.extension()).compare(".pixconf", Qt::CaseInsensitive) == 0,
                              options, candidate, extras);
        if (!result.ok) return result;
        std::vector<std::string> invalid;
        validateValues(candidate, policy_, invalid);
        const auto invalidShortcuts = invalidShortcutExtensions(candidate, extras);
        invalid.insert(invalid.end(), invalidShortcuts.begin(), invalidShortcuts.end());
        if (!invalid.empty()) return {false, "Invalid configuration value: " + invalid.front(), invalid};
        if (!deferWrite && candidate == data_ && extras == unknown_ && !beforeEdit_) return {};
        const auto backup = permittedPath(policy_, policy_.dataDirectory / "settings-before-import.json");
        if (backup.empty()) return {false, "Backup path violates storage policy", {}};
        if (sameFile(backup, settingsPath())) return {false, "Backup aliases settings.json", {}};
        if (!sameFile(input, backup)) {
            result = writeObject(backup, encodeProjectProfile(data_, unknown_, {}), maxProfileBytes);
            if (!result.ok) return result;
        }
        return apply(candidate, extras, {}, deferWrite);
    }

    struct Snapshot {
        SettingsData settings;
        QJsonObject extras;
    };

    SettingsIoResult apply(const SettingsData& candidate, QJsonObject extras,
                           std::vector<std::string> warnings, bool deferWrite) {
        if (!deferWrite) return persist(candidate, extras, std::move(warnings));
        // Full backups explicitly store empty shortcuts. Treat absent defaults
        // as equivalent when the user reverts edits before closing the dialog.
        const auto& baseline = beforeEdit_ ? beforeEdit_->extras : unknown_;
        for (const auto key : {"global_shortcut_actions", "builtin_shortcut_overrides"})
            if (!baseline.contains(key) && extras.value(key) == QStringLiteral("")) extras.remove(key);
        if (!beforeEdit_ && (candidate != data_ || extras != unknown_))
            beforeEdit_ = std::make_unique<Snapshot>(data_, unknown_);
        data_ = candidate;
        unknown_ = std::move(extras);
        if (beforeEdit_ && data_ == beforeEdit_->settings && unknown_ == beforeEdit_->extras)
            beforeEdit_.reset();
        return {true, {}, std::move(warnings)};
    }

    Path settingsPath() const { return permittedPath(policy_, policy_.dataDirectory / "settings.json"); }

    SettingsIoResult persist(const SettingsData& candidate, const QJsonObject& extras, std::vector<std::string> warnings) {
        const auto path = settingsPath();
        if (path.empty()) return {false, "Settings path violates storage policy", {}};
        auto object = extras;
        const auto known = encode(candidate);
        for (auto it = known.constBegin(); it != known.constEnd(); ++it)
            object.insert(it.key(), it.value());
        auto result = writeObject(path, object, maxSettingsBytes);
        if (result.ok) {
            data_ = candidate;
            unknown_ = extras;
            beforeEdit_.reset();
        }
        result.warnings = std::move(warnings);
        return result;
    }

    const StoragePolicyInfo policy_ = resolveStoragePolicy();
    mutable std::mutex mutex_;
    std::unique_ptr<Snapshot> beforeEdit_;
    SettingsData data_;
    QJsonObject unknown_;
};

}  // namespace

SettingsIoResult readObject(const Path& path, QJsonObject& object, int limit, bool rejectDuplicates) {
    QFile file(fileName(path));
    if (!file.open(QIODevice::ReadOnly)) return {false, file.errorString().toStdString(), {}};
    const auto bytes = file.read(limit + 1);
    if (file.error() != QFileDevice::NoError) return {false, file.errorString().toStdString(), {}};
    if (bytes.size() > limit) return {false, "Configuration file exceeds size limit", {}};
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString decoded = utf8(bytes);
    if (utf8.hasError()) return {false, "Configuration file contains invalid UTF-8", {}};
    const auto json = decoded.toUtf8();
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(json, &error);
    if (!document.isObject()) return {false, "Expected a JSON configuration object", {}};
    if (rejectDuplicates && duplicateKeys(json)) return {false, "Duplicate JSON keys", {}};
    object = document.object();
    return {};
}

SettingsIoResult writeObject(const Path& path, const QJsonObject& object, int limit) {
    const auto bytes = QJsonDocument(object).toJson();
    if (bytes.size() > limit) return {false, "Configuration file exceeds size limit", {}};
    if (!QDir().mkpath(fileName(path.parent_path()))) return {false, "Cannot create configuration directory", {}};
    QSaveFile file(fileName(path));
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        return {false, file.errorString().toStdString(), {}};
    return {};
}

}  // namespace swooframe::core::config

namespace swooframe::core {

std::unique_ptr<contracts::ISettingsStore> createSettingsStore() {
    return std::make_unique<config::SettingsStore>();
}

}  // namespace swooframe::core
