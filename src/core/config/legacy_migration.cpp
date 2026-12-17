#include "settings_internal.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#ifdef _WIN32
#include <windows.h>
#endif

namespace swooframe::core::config {
namespace {

bool isLink(const QFileInfo& item) {
#ifdef _WIN32
    const auto path = QDir::toNativeSeparators(item.absoluteFilePath());
    const auto attrs = GetFileAttributesW(reinterpret_cast<LPCWSTR>(path.utf16()));
    return attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    return item.isSymLink();
#endif
}

bool copyData(const QDir& from, const QDir& to, bool root) {
    if (!from.isReadable()) return false;
    for (const auto& item : from.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot)) {
        const auto name = item.fileName();
        if (isLink(item) || name.endsWith(".lock", Qt::CaseInsensitive) ||
            (root && (name == "updates" || name == "release_manifest.json" || name == "crash_reports")))
            continue;
        const auto destination = to.filePath(name);
        if (item.isDir()) {
            if (!to.mkdir(name) || !copyData(QDir(item.filePath()), QDir(destination), false)) return false;
        } else if (item.isFile() && !QFile::copy(item.filePath(), destination)) {
            return false;
        }
    }
    return true;
}

}  // namespace

SettingsIoResult inheritPreviousData(const StoragePolicyInfo& policy) {
    if (policy.isPortableMode || !qEnvironmentVariable("SWOOFRAME_DATA_DIR").trimmed().isEmpty()) return {};
    const auto target = fileName(policy.dataDirectory);
    if (QFileInfo::exists(target)) return {};
    const auto root = policy.dataDirectory.parent_path().parent_path();
    const auto previous = root / "PixelPin" / "data";
    const QFileInfo source(fileName(previous));
    if (!source.isDir()) return {};
    const SettingsIoResult failed{false, "Could not migrate previous application data", {}};
    if (permittedPath(policy, previous, true).empty() ||
        permittedPath(policy, policy.dataDirectory, true).empty() ||
        isLink(source) || isLink(QFileInfo(source.absolutePath()))) return failed;

    // Publish the complete copy in a single rename, never merge or remove the original.
    const auto parent = QFileInfo(target).absolutePath();
    if (!QDir().mkpath(parent) || isLink(QFileInfo(parent))) return failed;
    QTemporaryDir stage(QDir(parent).filePath(".inherit-XXXXXX"));
    if (!stage.isValid() || !copyData(QDir(source.filePath()), QDir(stage.path()), true)) return failed;
    if (!QDir().rename(stage.path(), target)) return QFileInfo(target).isDir() ? SettingsIoResult{} : failed;
    stage.setAutoRemove(false);
    return {};
}

bool supportedProfileSchema(const QJsonValue& schema) {
    return schema == QStringLiteral("swooframe-settings") || schema == QStringLiteral("pixelpin-settings");
}

void migrateSaveTemplate(SettingsData& data) {
    if (data.save_manual_template == "PixelPin_$yyyy-MM-dd_HH-mm-ss$.png")
        data.save_manual_template = SettingsData{}.save_manual_template;
}

}  // namespace swooframe::core::config
