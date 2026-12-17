#pragma once

#include <QByteArrayView>

#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::core {

std::vector<uint8_t> encodeAvif(const contracts::ImageBuffer& image, int quality, QByteArrayView exif);
bool isAvif(std::span<const uint8_t> bytes);
std::optional<contracts::ImageBuffer> decodeAvif(std::span<const uint8_t> bytes);

}  // namespace swooframe::core
