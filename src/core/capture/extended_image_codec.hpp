#pragma once

#include <QByteArrayView>

#include "pixelpin/contracts/image_buffer.hpp"

namespace pixelpin::core {

std::vector<uint8_t> encodeExtendedRaster(const contracts::ImageBuffer& image, contracts::EncodedImageFormat format, int quality,
                                          QByteArrayView exif);
std::optional<contracts::ImageBuffer> decodeExtendedRaster(std::span<const uint8_t> bytes);

}  // namespace pixelpin::core
