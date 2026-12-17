#include "settings_internal.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>

namespace swooframe::core::config {

QString fileName(const Path& path) {
#ifdef _WIN32
    return QString::fromStdWString(path.native());
#else
    return QString::fromStdString(path.native());
#endif
}

Path nativePath(const QString& path) {
#ifdef _WIN32
    return Path(path.toStdWString());
#else
    return Path(path.toStdString());
#endif
}

StoragePolicyInfo resolveStoragePolicy() {
    StoragePolicyInfo policy;
    policy.executableDir = nativePath(QCoreApplication::applicationDirPath());
    if (policy.executableDir.empty()) policy.executableDir = nativePath(QDir::currentPath());
    policy.bundleRoot = policy.executableDir;
    const auto drive = qEnvironmentVariable("SWOOFRAME_ENFORCE_DRIVE").trimmed().toUpper();
    if ((drive.size() == 1 || (drive.size() == 2 && drive[1] == u':')) &&
        drive[0] >= u'A' && drive[0] <= u'Z')
        policy.enforcedDrive = drive.left(1).toStdString() + ":";
    std::error_code error;
    policy.isPortableMode = std::filesystem::is_regular_file(policy.executableDir / "portable.flag", error) ||
                            std::filesystem::is_regular_file(policy.executableDir / "portable.txt", error);
    const auto explicitDir = qEnvironmentVariable("SWOOFRAME_DATA_DIR").trimmed();
    if (!explicitDir.isEmpty()) {
        policy.dataDirectory = nativePath(explicitDir);
    } else if (policy.isPortableMode) {
        policy.dataDirectory = policy.executableDir / "data";
    } else {
        auto local = qEnvironmentVariable("LOCALAPPDATA").trimmed();
        if (local.isEmpty()) {
#ifdef _WIN32
            local = QDir::homePath() + QStringLiteral("/AppData/Local");
#else
            local = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
#endif
        }
        policy.dataDirectory = nativePath(local) / "Swooframe" / "data";
    }
    const auto absolute = std::filesystem::absolute(policy.dataDirectory, error);
    if (!error) policy.dataDirectory = absolute;
    return policy;
}

Path permittedPath(const StoragePolicyInfo& policy, const Path& path, bool requireAbsolute) {
    const auto text = fileName(path);
    if (text.trimmed().isEmpty() || text.contains(QChar::Null) ||
        (requireAbsolute && !path.is_absolute()))
        return {};

    std::error_code error;
    auto absolute = std::filesystem::absolute(path, error);
    if (error) return {};
    if (!policy.enforcedDrive) return absolute;

    const auto drive = QString::fromStdString(*policy.enforcedDrive);
    if (fileName(absolute.root_name()).compare(drive, Qt::CaseInsensitive) != 0) return {};
    const auto resolved = std::filesystem::weakly_canonical(absolute, error);
    if (error || fileName(resolved.root_name()).compare(drive, Qt::CaseInsensitive) != 0) return {};
    return resolved;
}

}  // namespace swooframe::core::config
