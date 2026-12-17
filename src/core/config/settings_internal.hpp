#pragma once

#include <QJsonObject>
#include <QString>

#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::core::config {

using contracts::SettingsData;
using contracts::SettingsIoResult;
using contracts::StoragePolicyInfo;
using Path = std::filesystem::path;

StoragePolicyInfo resolveStoragePolicy();
SettingsIoResult inheritPreviousData(const StoragePolicyInfo& policy);
bool supportedProfileSchema(const QJsonValue& schema);
void migrateSaveTemplate(SettingsData& data);
Path permittedPath(const StoragePolicyInfo& policy, const Path& path, bool requireAbsolute = false);
QString fileName(const Path& path);
Path nativePath(const QString& path);

QJsonObject encode(const SettingsData& data);
SettingsIoResult decode(const QJsonObject& object, SettingsData& data, bool strict);
void validateValues(SettingsData& data, const StoragePolicyInfo& policy, std::vector<std::string>& warnings);
void preserveShortcutOverrides(SettingsData& data, QJsonObject& extras, const QJsonObject& fields);
bool validBuiltinShortcuts(const QString& text);
bool isShortcutExtension(const QString& name);
std::vector<std::string> invalidShortcutExtensions(const SettingsData& data, const QJsonObject& extras);
bool validSaveTemplate(const QString& text, bool manual, bool recording, const Path& root,
                       const StoragePolicyInfo& policy);

constexpr int maxProfileBytes = 512 * 1024;
SettingsIoResult readObject(const Path& path, QJsonObject& object, int limit, bool rejectDuplicates = false);
SettingsIoResult writeObject(const Path& path, const QJsonObject& object, int limit);
QJsonObject encodeProfile(const SettingsData& data, const QJsonObject& extras,
                          const contracts::PixconfExportOptions& options);
QJsonObject encodeProjectProfile(const SettingsData& data, const QJsonObject& extras,
                                 const contracts::PixconfExportOptions& options);
SettingsIoResult applyProfile(const QJsonObject& object, bool pixconfExtension,
                              const contracts::PixconfImportOptions& options, SettingsData& data, QJsonObject& extras);

}  // namespace swooframe::core::config
