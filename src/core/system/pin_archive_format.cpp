#include "pin_archive_format.hpp"

#include <limits>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QLockFile>

#include "../windows/physical_dpi_context.hpp"

namespace swooframe::core::archive {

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

namespace {

std::optional<PixelPoint> readPinPosition(const QJsonValue& value) {
    const auto position = value.toArray();
    if (position.size() != 2) return {};
    const auto x = position[0].toInteger(INT64_MAX);
    const auto y = position[1].toInteger(INT64_MAX);
    if (x < -10'000'000 || x > 10'000'000 || y < -10'000'000 || y > 10'000'000) return {};
    return PixelPoint{static_cast<int32_t>(x), static_cast<int32_t>(y)};
}

void readThumbnail(const QJsonObject& metadata, PinArchiveItem& item) {
    if (!item.thumbnailCollapsed) return;
    const auto rect = metadata.value("thumb_rect").toArray();
    const auto size = metadata.value("thumb_size").toArray();
    if (rect.size() != 4 || size.size() != 2) return;
    contracts::PinArchiveThumbnail thumbnail;
    for (qsizetype index = 0; index < rect.size(); ++index) {
        const auto value = rect[index].toDouble(std::numeric_limits<double>::quiet_NaN());
        if (!std::isfinite(value)) return;
        thumbnail.sourceRect[index] = value;
    }
    const auto width = size[0].toInteger();
    const auto height = size[1].toInteger();
    const double normalScale = metadata.value("normal_zoom").toDouble(item.scale);
    if (thumbnail.sourceRect[2] <= 0 || thumbnail.sourceRect[3] <= 0 ||
        width <= 0 || width > 100'000 || height <= 0 || height > 100'000 || !(normalScale > 0 && normalScale <= 100))
        return;
    thumbnail.width = static_cast<int32_t>(width);
    thumbnail.height = static_cast<int32_t>(height);
    thumbnail.normalScale = normalScale;
    thumbnail.normalPosition = readPinPosition(metadata.value("native_normal_position"));
    thumbnail.moved = metadata.value("native_thumbnail_moved").toBool(!thumbnail.normalPosition.has_value());
    item.thumbnail = thumbnail;
}

}  // namespace

QJsonObject writePinMetadata(const PinArchiveItem& item, QJsonObject metadata) {
    if (metadata.value("version").toInt() != 1) metadata = {};
    const auto bounds = item.screenBounds;
    metadata.insert("version", 1);
    const auto position = item.windowPosition.value_or(PixelPoint{bounds.x, bounds.y});
    metadata.insert("pos", QJsonArray{position.x, position.y});
    if (item.windowPosition) metadata.insert("native_window_position", true);
    else metadata.remove("native_window_position");
    metadata.insert("zoom", item.scale);
    metadata.insert("opacity", item.opacityPercent / 100.0);
    metadata.insert("top", item.topmost);
    metadata.insert("thumbnail", item.thumbnailCollapsed);
    metadata.insert("title", QString::fromStdString(item.title));
    metadata.insert("hidden", item.hidden);
    metadata.insert("native_bounds", QJsonArray{bounds.x, bounds.y, bounds.width, bounds.height});
    metadata.insert("native_rotation", item.rotationDeg);
    metadata.insert("native_image_transformed", item.imageTransformed);
    metadata.insert("native_flip_horizontal", item.flipHorizontal);
    metadata.insert("native_flip_vertical", item.flipVertical);
    if (item.windowPosition) {
        metadata.insert("dpr", item.devicePixelRatio);
        metadata.insert("locked", item.locked);
    }
    if (item.textSelectable) metadata.insert("text_selectable", *item.textSelectable);
    if (item.thumbnail) {
        const auto& thumbnail = *item.thumbnail;
        const auto& source = thumbnail.sourceRect;
        metadata.insert("normal_zoom", thumbnail.normalScale);
        metadata.insert("thumb_rect", QJsonArray{source[0], source[1], source[2], source[3]});
        metadata.insert("thumb_size", QJsonArray{thumbnail.width, thumbnail.height});
        metadata.insert("native_thumbnail_moved", thumbnail.moved);
        if (thumbnail.normalPosition)
            metadata.insert("native_normal_position", QJsonArray{thumbnail.normalPosition->x, thumbnail.normalPosition->y});
        else metadata.remove("native_normal_position");
    } else if (item.windowPosition) {
        metadata.insert("normal_zoom", item.scale);
        metadata.insert("thumb_rect", QJsonArray{0, 0, 0, 0});
        metadata.insert("thumb_size", QJsonArray{60, 60});
        metadata.remove("native_normal_position");
        metadata.remove("native_thumbnail_moved");
    }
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
    item.imageTransformed = metadata.value("native_image_transformed").toBool();
    item.flipHorizontal = metadata.value("native_flip_horizontal").toBool();
    item.flipVertical = metadata.value("native_flip_vertical").toBool();
    item.locked = metadata.value("locked").toBool();
    const auto selectable = metadata.value("text_selectable");
    if (selectable.isBool()) item.textSelectable = selectable.toBool();
    item.devicePixelRatio = metadata.value("dpr").toDouble(1.0);
    if (!(item.devicePixelRatio > 0 && item.devicePixelRatio <= 100)) return false;
    item.topmost = metadata.value("top").toBool(true);
    item.thumbnailCollapsed = metadata.value("thumbnail").toBool();
    item.title = metadata.value("title").toString().toStdString();
    item.hidden = metadata.value("hidden").toBool();
    readThumbnail(metadata, item);
    if (readRect(metadata.value("native_bounds").toArray(), item.screenBounds)) {
        if (metadata.value("native_window_position").toBool()) item.windowPosition = readPinPosition(metadata.value("pos"));
        return true;
    }

    item.windowPosition = readPinPosition(metadata.value("pos"));
    if (!item.windowPosition) return false;
    qreal width = item.image.width() * item.scale / item.devicePixelRatio;
    qreal height = item.image.height() * item.scale / item.devicePixelRatio;
    const auto thumb = metadata.value("thumb_size").toArray();
    if (item.thumbnailCollapsed && thumb.size() == 2) {
        width = thumb[0].toDouble(width);
        height = thumb[1].toDouble(height);
    }
    if (width > INT32_MAX || height > INT32_MAX || width < 0 || height < 0) return false;
    return readRect({item.windowPosition->x, item.windowPosition->y, std::max(1, qRound(width)), std::max(1, qRound(height))},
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

}  // namespace swooframe::core::archive
