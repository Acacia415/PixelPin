#include "app_auto_save_ledger.hpp"

#include <chrono>
#include <filesystem>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>

namespace swooframe::app {
namespace {

constexpr qsizetype ledgerLimit = 2'000'000;

QString canonicalFile(const QString& path) {
    const QString canonical = QFileInfo(path).canonicalFilePath();
    return canonical.isEmpty() ? QString{} : QDir::toNativeSeparators(canonical);
}

QJsonObject fingerprint(const QString& path) {
    const auto nativePath = std::filesystem::path(path.toStdU16String());
    std::error_code error;
    const auto writeTime = std::filesystem::last_write_time(nativePath, error);
    if (error) return {};
    const auto timestamp = std::chrono::file_clock::to_sys(writeTime);
    const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(timestamp.time_since_epoch()).count();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto size = file.size();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file) || size != file.size() || std::filesystem::last_write_time(nativePath, error) != writeTime || error)
        return {};
    return {{QStringLiteral("size"), size}, {QStringLiteral("mtime_ns"), static_cast<qint64>(nanos)},
            {QStringLiteral("sha256"), QString::fromLatin1(hash.result().toHex())}};
}

}  // namespace

AutoSaveLedger::AutoSaveLedger(const contracts::ISettingsStore& store)
    : store_(store),
      path_(QString::fromStdU16String((store.storagePolicy().dataDirectory / "autosave-files.json").u16string())) {}

bool AutoSaveLedger::load() {
    if (!store_.isStoragePathAllowed(std::filesystem::path(path_.toStdU16String()), true)) return false;
    if (!QFileInfo::exists(path_)) return true;
    QFile file(path_);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const auto bytes = file.read(ledgerLimit + 1);
    if (bytes.size() > ledgerLimit) return false;
    const auto values = QJsonDocument::fromJson(bytes).object();
    const auto records = values.value(QStringLiteral("files"));
    if (values.value(QStringLiteral("version")).toInt() != 1 || !records.isObject()) return false;
    files_ = records.toObject();
    return true;
}

bool AutoSaveLedger::owns(const QString& file) const {
    if (!QFileInfo(file).isFile() || !store_.isStoragePathAllowed(std::filesystem::path(file.toStdU16String()), true))
        return false;
    const QString canonical = canonicalFile(file);
    if (canonical.isEmpty()) return false;
    const auto recorded = files_.value(canonical).toObject();
    return !recorded.isEmpty() && recorded == fingerprint(canonical);
}

void AutoSaveLedger::record(const QString& file) {
    const QString canonical = canonicalFile(file);
    if (canonical.isEmpty() || canonical == canonicalFile(path_) ||
        !store_.isStoragePathAllowed(std::filesystem::path(canonical.toStdU16String()), true)) return;
    const auto current = fingerprint(canonical);
    if (!current.isEmpty()) files_.insert(canonical, current);
}

void AutoSaveLedger::removeExpiredFiles(int days) {
    if (days < 1 || days > 365) return;
    constexpr qint64 nanosecondsPerDay = 86'400'000'000'000;
    const qint64 cutoff = QDateTime::currentMSecsSinceEpoch() * 1'000'000 - days * nanosecondsPerDay;
    for (const QString& path : files_.keys()) {
        if (!owns(path)) {
            files_.remove(path);
        } else if (files_.value(path).toObject().value(QStringLiteral("mtime_ns")).toInteger() < cutoff &&
                   owns(path) && QFile::remove(path)) {
            files_.remove(path);
        }
    }
}

bool AutoSaveLedger::save() const {
    if (!store_.isStoragePathAllowed(std::filesystem::path(path_.toStdU16String()), true)) return false;
    const auto bytes = QJsonDocument(QJsonObject{{QStringLiteral("version"), 1}, {QStringLiteral("files"), files_}})
                           .toJson(QJsonDocument::Compact);
    if (bytes.size() > ledgerLimit) return false;
    QSaveFile file(path_);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

}  // namespace swooframe::app
