#include "screenshot_history_store.hpp"

#include <algorithm>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QLockFile>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

namespace swooframe::core::archive {
namespace {

constexpr int maxIndexBytes = 64 * 1024 * 1024;
constexpr qint64 maxImageBytes = 256ll * 1024 * 1024;
constexpr qint64 maxFramePixels = 64ll * 1024 * 1024;

config::Path childPath(const StoragePolicyInfo& policy, const config::Path& parent, const QString& name) {
    if (parent.empty() || name.isEmpty() || name.startsWith(u'.') || name.contains(u'/') || name.contains(u'\\')
        || name.contains(u':') || name.contains(QChar::Null) || name.endsWith(u'.') || name.endsWith(u' ')) return {};
    const auto candidate = parent / config::nativePath(name);
    const QFileInfo info(config::fileName(candidate));
    if (info.isSymLink() || info.isJunction()) return {};
    return config::permittedPath(policy, candidate, true);
}

config::Path imagePath(const StoragePolicyInfo& policy, const config::Path& directory, const QString& name) {
    if (!name.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)) return {};
    return childPath(policy, directory, name);
}

config::Path historyDirectory(const StoragePolicyInfo& policy) {
    return childPath(policy, config::permittedPath(policy, policy.dataDirectory, true), QStringLiteral("screenshot_history"));
}

bool readIndex(const StoragePolicyInfo& policy, const config::Path& folder, std::vector<ScreenshotHistoryEntry>& entries) {
    const auto index = childPath(policy, folder, QStringLiteral("index.json"));
    if (index.empty()) return false;
    if (!QFile::exists(config::fileName(index))) return true;
    QJsonObject object;
    if (!config::readObject(index, object, maxIndexBytes).ok || object.value("version").toInt() != 1
        || !object.value("items").isArray()) return false;
    for (const auto value : object.value("items").toArray()) {
        const auto row = value.toObject();
        const auto key = row.value("key").toString();
        const auto file = row.value("image_file").toString();
        ScreenshotHistoryEntry entry{key.toStdString(), file.toStdString(), {}, {}};
        if (key.isEmpty() || key.size() > 512 || imagePath(policy, folder, file).empty()
            || !readRect({row.value("dx"), row.value("dy"), row.value("width"), row.value("height")}, entry.selection)
            || !readRect({row.value("frame_dx"), row.value("frame_dy"), row.value("frame_width"), row.value("frame_height")},
                         entry.frameBounds)) continue;
        entries.push_back(std::move(entry));
    }
    return true;
}

bool commitIndex(const StoragePolicyInfo& policy, const config::Path& folder,
                 std::span<const ScreenshotHistoryEntry> retained, std::span<const ScreenshotHistoryEntry> discarded) {
    const auto index = childPath(policy, folder, QStringLiteral("index.json"));
    if (index.empty()) return false;
    QJsonArray rows;
    QSet<QString> retainedNames;
    for (const auto& entry : retained) {
        const auto file = QString::fromStdString(entry.imageFile);
        retainedNames.insert(file.toCaseFolded());
        rows.append(QJsonObject{
            {"key", QString::fromStdString(entry.key)}, {"image_file", file},
            {"dx", entry.selection.x}, {"dy", entry.selection.y},
            {"width", entry.selection.width}, {"height", entry.selection.height},
            {"frame_dx", entry.frameBounds.x}, {"frame_dy", entry.frameBounds.y},
            {"frame_width", entry.frameBounds.width}, {"frame_height", entry.frameBounds.height},
        });
    }
    if (!config::writeObject(index, {{"version", 1}, {"items", rows}}, maxIndexBytes).ok) return false;
    for (const auto& entry : discarded) {
        const auto file = QString::fromStdString(entry.imageFile);
        if (retainedNames.contains(file.toCaseFolded())) continue;
        const auto path = imagePath(policy, folder, file);
        if (!path.empty()) QFile::remove(config::fileName(path));
    }
    return true;
}

}  // namespace

bool recordScreenshot(const StoragePolicyInfo& policy, const ImageBuffer& frame, PixelRect frameBounds,
                      PixelRect selection, PixelPoint desktopOrigin, int limit) {
    limit = std::clamp(limit, 0, maxHistoryCount);
    if (limit == 0 || frame.empty() || qint64(frame.width()) * frame.height() > maxFramePixels) return false;
    const auto relativeFrame = translate(frameBounds, -int64_t(desktopOrigin.x), -int64_t(desktopOrigin.y));
    const auto relativeSelection = translate(selection, -int64_t(desktopOrigin.x), -int64_t(desktopOrigin.y));
    if (!relativeFrame || !relativeSelection) return false;
    const auto folder = historyDirectory(policy);
    const auto lockPath = childPath(policy, folder, QStringLiteral("index.json.lock"));
    if (lockPath.empty() || !QDir().mkpath(config::fileName(folder))) return false;
    QLockFile lock(config::fileName(lockPath));
    if (!lock.tryLock(2000)) return false;
    std::vector<ScreenshotHistoryEntry> entries;
    if (!readIndex(policy, folder, entries)) return false;
    const auto key = QString::number(QDateTime::currentMSecsSinceEpoch()) + u'_' + QUuid::createUuid().toString(QUuid::Id128);
    const auto filename = key + QStringLiteral(".png");
    const auto filePath = imagePath(policy, folder, filename);
    if (filePath.empty()) return false;
    QSaveFile imageFile(config::fileName(filePath));
    imageFile.setDirectWriteFallback(false);
    const QImage view(frame.data(), frame.width(), frame.height(), frame.stride(), QImage::Format_RGBA8888);
    if (!imageFile.open(QIODevice::WriteOnly) || !view.save(&imageFile, "PNG") || !imageFile.commit()) return false;

    entries.push_back({key.toStdString(), filename.toStdString(), *relativeSelection, *relativeFrame});
    const auto items = std::span(entries);
    const auto keep = std::min(items.size(), std::size_t(limit));
    if (commitIndex(policy, folder, items.last(keep), items.first(items.size() - keep))) return true;
    QFile::remove(config::fileName(filePath));
    return false;
}

void trimScreenshots(const StoragePolicyInfo& policy, int limit) {
    limit = std::clamp(limit, 0, maxHistoryCount);
    const auto folder = historyDirectory(policy);
    const auto lockPath = childPath(policy, folder, QStringLiteral("index.json.lock"));
    if (lockPath.empty() || !QFileInfo(config::fileName(folder)).isDir()) return;
    QLockFile lock(config::fileName(lockPath));
    if (!lock.tryLock(2000)) return;
    std::vector<ScreenshotHistoryEntry> entries;
    if (!readIndex(policy, folder, entries) || entries.size() <= std::size_t(limit)) return;
    const auto items = std::span(entries);
    commitIndex(policy, folder, items.last(limit), items.first(items.size() - limit));
}

std::vector<ScreenshotHistoryEntry> listScreenshots(const StoragePolicyInfo& policy, int limit) {
    if (limit <= 0) return {};
    std::vector<ScreenshotHistoryEntry> entries;
    if (!readIndex(policy, historyDirectory(policy), entries)) return {};
    if (entries.size() > std::size_t(limit)) entries.erase(entries.begin(), entries.end() - limit);
    return entries;
}

ImageBuffer readScreenshotFrame(const StoragePolicyInfo& policy, const ScreenshotHistoryEntry& entry) {
    const auto folder = historyDirectory(policy);
    const auto path = imagePath(policy, folder, QString::fromStdString(entry.imageFile));
    if (path.empty()) return {};
    const QFileInfo file(config::fileName(path));
    if (!file.isFile() || file.size() <= 0 || file.size() > maxImageBytes) return {};
    QImageReader reader(file.filePath(), "PNG");
    const auto dimensions = reader.size();
    if (!dimensions.isValid() || qint64(dimensions.width()) * dimensions.height() > maxFramePixels) return {};
    const auto result = reader.read().convertToFormat(QImage::Format_RGBA8888);
    return ImageBuffer::fromRaw(result.constBits(), result.width(), result.height(), result.bytesPerLine());
}

bool removeScreenshot(const StoragePolicyInfo& policy, const std::string& key) {
    if (key.empty()) return false;
    const auto folder = historyDirectory(policy);
    const auto lockPath = childPath(policy, folder, QStringLiteral("index.json.lock"));
    if (lockPath.empty() || !QFileInfo(config::fileName(folder)).isDir()) return false;
    QLockFile lock(config::fileName(lockPath));
    if (!lock.tryLock(2000)) return false;
    std::vector<ScreenshotHistoryEntry> entries;
    if (!readIndex(policy, folder, entries)) return false;
    std::vector<ScreenshotHistoryEntry> discarded;
    std::erase_if(entries, [&](const auto& entry) {
        if (entry.key != key) return false;
        discarded.push_back(entry);
        return true;
    });
    return !discarded.empty() && commitIndex(policy, folder, entries, discarded);
}

}  // namespace swooframe::core::archive
