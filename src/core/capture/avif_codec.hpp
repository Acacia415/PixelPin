#pragma once

#include "pixelpin/contracts/image_buffer.hpp"

namespace pixelpin::core {

std::vector<uint8_t> encodeAvif(const contracts::ImageBuffer& image, int quality);
bool isAvif(std::span<const uint8_t> bytes);
std::optional<contracts::ImageBuffer> decodeAvif(std::span<const uint8_t> bytes);

}  // namespace pixelpin::core
