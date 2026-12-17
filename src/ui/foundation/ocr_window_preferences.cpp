#include "ui/foundation/ocr_window_preferences.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>

#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::ui {
namespace {

QString optionPath(const contracts::ISettingsStore* store, const char* file) {
    if (!store) return {};
    const auto path = store->storagePolicy().dataDirectory / file;
    return store->isStoragePathAllowed(path, true) ? QString::fromStdU16String(path.u16string()) : QString{};
}

QJsonObject readOptions(const QString& path) {
    if (path.isEmpty()) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 8192) return {};
    return QJsonDocument::fromJson(file.read(8193)).object();
}

}  // namespace

QJsonObject loadOcrWindowPreferences(const contracts::ISettingsStore* store) {
    return readOptions(optionPath(store, "ocr_window.json"));
}

bool saveOcrWindowPreference(const contracts::ISettingsStore* store, const QString& key, const QJsonValue& value) {
    const auto path = optionPath(store, "ocr_window.json");
    const auto lockPath = optionPath(store, "ocr_window.json.lock");
    if (path.isEmpty() || lockPath.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QLockFile lock(lockPath);
    if (!lock.tryLock(500)) return false;
    auto options = readOptions(path);
    options.insert(key, value);
    const auto payload = QJsonDocument(options).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    return payload.size() <= 8192 && file.open(QIODevice::WriteOnly) &&
           file.write(payload) == payload.size() && file.commit();
}

}  // namespace swooframe::ui
