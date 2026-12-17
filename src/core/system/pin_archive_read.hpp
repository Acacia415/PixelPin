#pragma once

#include <QByteArray>

#include "swooframe/contracts/i_ai_toolbox_and_system.hpp"

class QSqlQuery;

namespace swooframe::core::archive {

inline constexpr qint64 nanosPerMillis = 1'000'000;
inline constexpr qsizetype maxImageBytes = 128 * 1024 * 1024;

[[nodiscard]] std::optional<contracts::ImageBuffer> readImage(const contracts::IImageCodec& codec, const QByteArray& png);
[[nodiscard]] std::optional<contracts::PinArchiveItem> decodePinRow(
    const QSqlQuery& query, const contracts::IImageCodec& codec, const std::string& group);

}  // namespace swooframe::core::archive
