#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "swooframe/contracts/geometry.hpp"

namespace swooframe::contracts {

enum class EncodedImageFormat : uint8_t {
    Png = 0,
    Jpeg = 1,
    Webp = 2,
    Bmp = 3,
    Tiff = 4,
    Avif = 5
};

[[nodiscard]] constexpr std::optional<EncodedImageFormat> imageFormatForExtension(std::string_view extension) {
    if (extension == "png") return EncodedImageFormat::Png;
    if (extension == "jpg" || extension == "jpeg") return EncodedImageFormat::Jpeg;
    if (extension == "webp") return EncodedImageFormat::Webp;
    if (extension == "bmp") return EncodedImageFormat::Bmp;
    if (extension == "tiff" || extension == "tif") return EncodedImageFormat::Tiff;
    if (extension == "avif") return EncodedImageFormat::Avif;
    return std::nullopt;
}

// Contiguous RGBA8888 image buffer directly mappable to QImage::Format_RGBA8888.
class ImageBuffer {
public:
    ImageBuffer() = default;

    ImageBuffer(int32_t width, int32_t height, int32_t stride = 0) {
        if (width > 0 && height > 0) {
            width_ = width;
            height_ = height;
            stride_ = std::max(stride, width * 4);
            pixels_.assign(static_cast<std::size_t>(stride_) * static_cast<std::size_t>(height_), 0);
        }
    }

    [[nodiscard]] static ImageBuffer fromRaw(
        const uint8_t* src, int32_t width, int32_t height, int32_t srcStride = 0) {
        if (!src || width <= 0 || height <= 0) {
            return {};
        }
        const int32_t tightStride = width * 4;
        const int32_t effectiveSrcStride = (srcStride >= tightStride) ? srcStride : tightStride;
        ImageBuffer out(width, height, tightStride);
        for (int32_t y = 0; y < height; ++y) {
            std::memcpy(
                out.rowPtr(y),
                src + static_cast<std::size_t>(y) * static_cast<std::size_t>(effectiveSrcStride),
                static_cast<std::size_t>(tightStride));
        }
        return out;
    }

    [[nodiscard]] bool empty() const noexcept { return pixels_.empty() || width_ <= 0 || height_ <= 0; }
    [[nodiscard]] bool isValid() const noexcept { return !empty(); }
    [[nodiscard]] bool hasTransparency() const noexcept {
        for (int32_t y = 0; y < height_; ++y) {
            const auto* pixels = rowPtr(y);
            for (int32_t x = 0; x < width_; ++x) {
                if (pixels[x * 4 + 3] != 255) return true;
            }
        }
        return false;
    }
    [[nodiscard]] int32_t width() const noexcept { return width_; }
    [[nodiscard]] int32_t height() const noexcept { return height_; }
    [[nodiscard]] int32_t stride() const noexcept { return stride_; }
    [[nodiscard]] std::size_t byteCount() const noexcept { return pixels_.size(); }

    [[nodiscard]] uint8_t* data() noexcept { return pixels_.empty() ? nullptr : pixels_.data(); }
    [[nodiscard]] const uint8_t* data() const noexcept { return pixels_.empty() ? nullptr : pixels_.data(); }
    [[nodiscard]] std::span<const uint8_t> bytes() const noexcept { return pixels_; }
    [[nodiscard]] std::span<uint8_t> mutableBytes() noexcept { return pixels_; }

    [[nodiscard]] uint8_t* rowPtr(int32_t y) noexcept {
        return data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride_);
    }
    [[nodiscard]] const uint8_t* rowPtr(int32_t y) const noexcept {
        return data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride_);
    }

    void fillRgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) noexcept {
        for (int32_t y = 0; y < height_; ++y) {
            uint8_t* row = rowPtr(y);
            for (int32_t x = 0; x < width_; ++x) {
                row[x * 4 + 0] = r;
                row[x * 4 + 1] = g;
                row[x * 4 + 2] = b;
                row[x * 4 + 3] = a;
            }
        }
    }

    [[nodiscard]] ImageBuffer crop(const PixelRect& region) const {
        if (empty()) {
            return {};
        }
        const PixelRect bounds{0, 0, width_, height_};
        const auto clipped = bounds.intersection(region);
        if (!clipped.has_value()) {
            return {};
        }
        ImageBuffer out(clipped->width, clipped->height);
        const std::size_t rowBytes = static_cast<std::size_t>(clipped->width) * 4;
        for (int32_t y = 0; y < clipped->height; ++y) {
            const uint8_t* srcRow = rowPtr(clipped->y + y) + static_cast<std::size_t>(clipped->x) * 4;
            std::memcpy(out.rowPtr(y), srcRow, rowBytes);
        }
        return out;
    }

private:
    int32_t width_ = 0;
    int32_t height_ = 0;
    int32_t stride_ = 0;
    std::vector<uint8_t> pixels_;
};

class IImageCodec {
public:
    virtual ~IImageCodec() = default;
    [[nodiscard]] virtual std::vector<uint8_t> encode(
        const ImageBuffer& image, EncodedImageFormat format = EncodedImageFormat::Png, int quality = 100,
        bool writeExif = false) const = 0;
    [[nodiscard]] virtual std::optional<ImageBuffer> decode(std::span<const uint8_t> encodedBytes) const = 0;
};

}  // namespace swooframe::contracts
