#include "release_updates.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>

namespace swooframe::app {
namespace {

QString allowedPath(const contracts::ISettingsStore& store, const std::filesystem::path& path) {
    return store.isStoragePathAllowed(path, true) ? QString::fromStdU16String(path.u16string()) : QString{};
}

QJsonObject readLocalState(const QString& path) {
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024) return {};
    return QJsonDocument::fromJson(file.read(64 * 1024 + 1)).object();
}

}  // namespace

QString ReleaseUpdates::skippedVersion() const {
    const auto path = allowedPath(settingsStore_, settingsStore_.storagePolicy().dataDirectory / "local_state.json");
    return readLocalState(path).value("SkipUpgradeVersion").toString();
}

void ReleaseUpdates::setSkippedVersion(const QString& version) {
    const auto root = settingsStore_.storagePolicy().dataDirectory;
    const auto path = allowedPath(settingsStore_, root / "local_state.json");
    const auto guard = allowedPath(settingsStore_, root / "local_state.json.lock");
    if (path.isEmpty() || guard.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return;
    QLockFile lock(guard);
    if (!lock.tryLock(500) || QFileInfo(path).size() > 64 * 1024) return;
    auto current = readLocalState(path);
    if (version.isEmpty()) {
        if (!current.contains("SkipUpgradeVersion")) return;
        current.remove("SkipUpgradeVersion");
    } else {
        current.insert("SkipUpgradeVersion", version);
    }
    const auto bytes = QJsonDocument(current).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size()) file.commit();
}

QString ReleaseUpdates::failedVersion() const {
    const auto path = allowedPath(settingsStore_, settingsStore_.storagePolicy().executableDir / ".swooframe-update-failed");
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly)) return {};
    return QString::fromLatin1(file.read(64)).trimmed();
}

}  // namespace swooframe::app
