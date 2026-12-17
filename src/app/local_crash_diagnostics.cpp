#include "local_crash_diagnostics.hpp"

#include <new>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QSysInfo>
#include <QUuid>

#include "swooframe/contracts/i_settings_store.hpp"

namespace swooframe::app {
namespace {

QString exceptionCategory(const std::exception_ptr& error) {
    try {
        if (error) std::rethrow_exception(error);
    } catch (const std::bad_alloc&) {
        return QStringLiteral("std::bad_alloc");
    } catch (const std::system_error&) {
        return QStringLiteral("std::system_error");
    } catch (const std::invalid_argument&) {
        return QStringLiteral("std::invalid_argument");
    } catch (const std::logic_error&) {
        return QStringLiteral("std::logic_error");
    } catch (const std::exception&) {
        return QStringLiteral("std::exception");
    } catch (...) {
        return QStringLiteral("unknown");
    }
    return QStringLiteral("unknown");
}

}  // namespace

LocalCrashDiagnostics::LocalCrashDiagnostics(QString version) : version_(std::move(version)) {}

void LocalCrashDiagnostics::configure(const contracts::ISettingsStore* settings, bool enabled) {
    directory_.clear();
    if (!enabled || !settings) return;
    const auto path = settings->storagePolicy().dataDirectory / "crash_reports";
    if (settings->isStoragePathAllowed(path, true)) directory_ = QString::fromStdU16String(path.u16string());
}

QString LocalCrashDiagnostics::record(std::exception_ptr error) const noexcept {
    try {
        if (directory_.isEmpty() || !QDir().mkpath(directory_)) return {};
        QDir directory(directory_);
        QLockFile lock(directory.filePath(QStringLiteral("reports.lock")));
        if (!lock.tryLock()) return {};
        const auto now = QDateTime::currentDateTimeUtc();
        const auto name = QStringLiteral("crash-%1-%2.json").arg(now.toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'")),
            QUuid::createUuid().toString(QUuid::Id128).left(8));
        const auto path = directory.filePath(name);
        // Exception messages can contain screen text, paths, and service keys.
        const QJsonObject json{
            {"schema", QStringLiteral("swooframe-local-crash-report")},
            {"version", 1},
            {"app_version", version_},
            {"timestamp_utc", now.toString(Qt::ISODateWithMs)},
            {"platform", QSysInfo::kernelType()},
            {"kernel_version", QSysInfo::kernelVersion()},
            {"qt_version", QString::fromLatin1(qVersion())},
            {"exception_type", exceptionCategory(error)},
        };
        const auto bytes = QJsonDocument(json).toJson(QJsonDocument::Indented);
        QSaveFile output(path);
        if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) return {};

        int retained = 1;
        const auto reports = directory.entryList({QStringLiteral("crash-*.json")}, QDir::Files | QDir::NoSymLinks, QDir::Time);
        for (const auto& report : reports) {
            if (report != name && ++retained > 10) directory.remove(report);
        }
        return path;
    } catch (...) {
        return {};
    }
}

}  // namespace swooframe::app
