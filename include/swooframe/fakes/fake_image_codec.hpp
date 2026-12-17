#pragma once

#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::fakes {

// Deterministic header-only memory codec for headless tests (roundtrips RGBA8888 pixels losslessly).
class FakeImageCodec final : public contracts::IImageCodec {
public:
    [[nodiscard]] std::vector<uint8_t> encode(
        const contracts::ImageBuffer& image,
        contracts::EncodedImageFormat format = contracts::EncodedImageFormat::Png,
        int quality = 100, bool = false) const override {
        if (image.empty()) {
            return {};
        }
        const int32_t w = image.width();
        const int32_t h = image.height();
        const std::size_t rowBytes = static_cast<std::size_t>(w) * 4;
        std::vector<uint8_t> out(16 + rowBytes * static_cast<std::size_t>(h), 0);
        std::memcpy(out.data(), "PPFK1", 5);
        out[6] = static_cast<uint8_t>(format);
        out[7] = static_cast<uint8_t>(quality & 0xFF);
        std::memcpy(out.data() + 8, &w, sizeof(int32_t));
        std::memcpy(out.data() + 12, &h, sizeof(int32_t));
        for (int32_t y = 0; y < h; ++y) {
            std::memcpy(out.data() + 16 + static_cast<std::size_t>(y) * rowBytes, image.rowPtr(y), rowBytes);
        }
        return out;
    }

    [[nodiscard]] std::optional<contracts::ImageBuffer> decode(
        std::span<const uint8_t> encodedBytes) const override {
        if (encodedBytes.size() < 16 || std::memcmp(encodedBytes.data(), "PPFK1", 5) != 0) {
            return std::nullopt;
        }
        int32_t w = 0, h = 0;
        std::memcpy(&w, encodedBytes.data() + 8, sizeof(int32_t));
        std::memcpy(&h, encodedBytes.data() + 12, sizeof(int32_t));
        if (w <= 0 || h <= 0) {
            return std::nullopt;
        }
        const std::size_t needed = 16 + static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4;
        if (encodedBytes.size() < needed) {
            return std::nullopt;
        }
        return contracts::ImageBuffer::fromRaw(encodedBytes.data() + 16, w, h, w * 4);
    }
};

}  // namespace swooframe::fakes
