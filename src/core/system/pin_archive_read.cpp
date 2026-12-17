#include "pin_archive_read.hpp"
#include "pin_archive_format.hpp"

#include <QJsonDocument>
#include <QSqlQuery>
#include <QVariant>

namespace swooframe::core::archive {

std::optional<ImageBuffer> readImage(const IImageCodec& codec, const QByteArray& png) {
    if (png.isEmpty() || png.size() > maxImageBytes) return {};
    return codec.decode({reinterpret_cast<const uint8_t*>(png.constData()), static_cast<std::size_t>(png.size())});
}

std::optional<PinArchiveItem> decodePinRow(const QSqlQuery& query, const IImageCodec& codec, const std::string& group) {
    auto image = readImage(codec, query.value(3).toByteArray());
    if (!image) return {};
    PinArchiveItem item;
    item.id = query.value(0).toString().toStdString();
    item.groupId = group;
    item.createdAtEpochMs = query.value(1).toLongLong() / nanosPerMillis;
    item.image = std::move(*image);
    if (!query.isNull(4)) item.closedAtEpochNs = query.value(4).toLongLong();
    if (!query.isNull(5)) {
        auto display = readImage(codec, query.value(5).toByteArray());
        if (display && display->width() == item.image.width() && display->height() == item.image.height())
            item.displayImage = std::move(*display);
    }
    if (!readPinMetadata(QJsonDocument::fromJson(query.value(2).toByteArray()).object(), item)) return {};
    return item;
}

}  // namespace swooframe::core::archive
