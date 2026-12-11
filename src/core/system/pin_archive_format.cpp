#include "pin_archive_format.hpp"

#include <limits>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QLockFile>

#include "../windows/physical_dpi_context.hpp"

namespace pixelpin::core::archive {

bool validRect(PixelRect rect) {
    return rect.isValid() && int64_t(rect.x) + rect.width <= INT32_MAX &&
           int64_t(rect.y) + rect.height <= INT32_MAX;
}

bool readRect(const QJsonArray& row, PixelRect& rect) {
    if (row.size() != 4) return false;
    constexpr auto missing = std::numeric_limits<qint64>::min();
    std::array<int, 4> fields;
    for (qsizetype i = 0; i < 4; ++i) {
        const auto value = row[i].toInteger(missing);
        if (value < INT32_MIN || value > INT32_MAX) return false;
        fields[i] = static_cast<int>(value);
    }
    rect = {fields[0], fields[1], fields[2], fields[3]};
    return validRect(rect);
}

std::optional<PixelRect> translate(PixelRect rect, int64_t x, int64_t y) {
    x += rect.x;
    y += rect.y;
    if (x < INT32_MIN || y < INT32_MIN || x > INT32_MAX || y > INT32_MAX) return {};
    rect.x = static_cast<int>(x);
    rect.y = static_cast<int>(y);
    if (!validRect(rect)) return {};
    return rect;
}

namespace {

constexpr int maxAreaBytes = 16 * 1024 * 1024;

PixelPoint virtualOrigin() {
#ifdef _WIN32
    const PhysicalDpiContext context;
    return {GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN)};
#else
    return {};
#endif
}

bool loadRelativeAreas(const config::Path& path, std::vector<PixelRect>& result) {
    if (!QFile::exists(config::fileName(path))) return true;
    QJsonObject json;
    if (!config::readObject(path, json, maxAreaBytes).ok || json.value("version").toInt() != 1 ||
        !json.value("areas").isArray()) return false;
    for (const auto row : json.value("areas").toArray()) {
        const auto entry = row.toObject();
        PixelRect rect;
        if (readRect({entry.value("dx"), entry.value("dy"), entry.value("width"), entry.value("height")}, rect))
            result.push_back(rect);
    }
    return true;
}

}  // namespace

QJsonObject writePinMetadata(const PinArchiveItem& item, QJsonObject metadata) {
    if (metadata.value("version").toInt() != 1) metadata = {};
    const auto bounds = item.screenBounds;
    metadata.insert("version", 1);
    metadata.insert("pos", QJsonArray{bounds.x, bounds.y});
    metadata.insert("zoom", item.scale);
    metadata.insert("opacity", item.opacityPercent / 100.0);
    metadata.insert("top", item.topmost);
    metadata.insert("thumbnail", item.thumbnailCollapsed);
    metadata.insert("title", QString::fromStdString(item.title));
    metadata.insert("hidden", item.hidden);
    metadata.insert("native_bounds", QJsonArray{bounds.x, bounds.y, bounds.width, bounds.height});
    metadata.insert("native_rotation", item.rotationDeg);
    const QJsonObject defaults{{"locked", false}, {"normal_zoom", item.scale}, {"dpr", 1.0},
                               {"thumb_rect", QJsonArray{0, 0, 0, 0}},
                               {"thumb_size", QJsonArray{std::clamp(bounds.width, 1, 100000),
                                                         std::clamp(bounds.height, 1, 100000)}}};
    for (auto it = defaults.begin(); it != defaults.end(); ++it)
        if (!metadata.contains(it.key())) metadata.insert(it.key(), it.value());
    return metadata;
}

bool readPinMetadata(const QJsonObject& metadata, PinArchiveItem& item) {
    if (metadata.value("version").toInt() != 1) return false;
    item.scale = metadata.value("zoom").toDouble(0);
    const auto opacity = metadata.value("opacity").toDouble(-1);
    if (!std::isfinite(item.scale) || item.scale <= 0 || item.scale > 100 || opacity < 0 || opacity > 1) return false;
    item.opacityPercent = qRound(opacity * 100);
    item.rotationDeg = metadata.value("native_rotation").toInt();
    item.topmost = metadata.value("top").toBool(true);
    item.thumbnailCollapsed = metadata.value("thumbnail").toBool();
    item.title = metadata.value("title").toString().toStdString();
    item.hidden = metadata.value("hidden").toBool();
    if (readRect(metadata.value("native_bounds").toArray(), item.screenBounds)) return true;

    const auto position = metadata.value("pos").toArray();
    if (position.size() != 2) return false;
    const auto dpr = metadata.value("dpr").toDouble(1.0);
    if (!std::isfinite(dpr) || dpr <= 0 || dpr > 100) return false;
    qreal width = item.image.width() * item.scale / dpr;
    qreal height = item.image.height() * item.scale / dpr;
    const auto thumb = metadata.value("thumb_size").toArray();
    if (item.thumbnailCollapsed && thumb.size() == 2) {
        width = thumb[0].toDouble(width);
        height = thumb[1].toDouble(height);
    }
    if (width > INT32_MAX || height > INT32_MAX || width < 0 || height < 0) return false;
    return readRect({position[0], position[1], std::max(1, qRound(width)), std::max(1, qRound(height))},
                    item.screenBounds);
}

namespace {

void updateAreas(const StoragePolicyInfo& policy, int limit, std::optional<PixelRect> newArea) {
    limit = std::clamp(limit, 0, maxHistoryCount);
    const auto path = config::permittedPath(policy, policy.dataDirectory / "history_areas.json");
    const auto lockPath = config::permittedPath(policy, policy.dataDirectory / "history_areas.json.lock");
    if (path.empty() || lockPath.empty()) return;
    if (newArea) {
        if (!QDir().mkpath(config::fileName(path.parent_path()))) return;
    } else if (!QFile::exists(config::fileName(path))) return;
    QLockFile lock(config::fileName(lockPath));
    if (!lock.tryLock(2000)) return;
    std::vector<PixelRect> entries;
    if (!loadRelativeAreas(path, entries)) return;
    const bool appended = newArea && (entries.empty() || entries.back() != *newArea);
    if (appended) entries.push_back(*newArea);
    if (!appended && entries.size() <= std::size_t(limit)) return;
    if (entries.size() > std::size_t(limit)) entries.erase(entries.begin(), entries.end() - limit);
    QJsonArray areas;
    for (const auto& rect : entries)
        areas.append(QJsonObject{{"dx", rect.x}, {"dy", rect.y}, {"width", rect.width}, {"height", rect.height}});
    config::writeObject(path, {{"version", 1}, {"areas", areas}}, maxAreaBytes);
}

}  // namespace

void recordArea(const StoragePolicyInfo& policy, const PixelRect& area, int maxHistory) {
    if (maxHistory <= 0 || !validRect(area)) return;
    const auto origin = virtualOrigin();
    if (const auto relative = translate(area, -int64_t(origin.x), -int64_t(origin.y)))
        updateAreas(policy, maxHistory, relative);
}

void trimAreas(const StoragePolicyInfo& policy, int limit) { updateAreas(policy, limit, std::nullopt); }

std::vector<PixelRect> readAreas(const StoragePolicyInfo& policy) {
    const auto path = config::permittedPath(policy, policy.dataDirectory / "history_areas.json");
    std::vector<PixelRect> entries;
    if (path.empty() || !loadRelativeAreas(path, entries)) return {};
    const auto origin = virtualOrigin();
    std::vector<PixelRect> result;
    for (const auto& rect : entries)
        if (const auto absolute = translate(rect, origin.x, origin.y)) result.push_back(*absolute);
    return result;
}

}  // namespace pixelpin::core::archive
