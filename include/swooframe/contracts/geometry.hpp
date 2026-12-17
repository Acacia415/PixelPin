#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace swooframe::contracts {

struct PixelPoint {
    int32_t x = 0;
    int32_t y = 0;
    auto operator<=>(const PixelPoint&) const = default;
};

struct LogicalPoint {
    double x = 0.0;
    double y = 0.0;
    auto operator<=>(const LogicalPoint&) const = default;
};

// Physical pixel rectangle with exclusive right/bottom edges (matches core/geometry.py).
struct PixelRect {
    int32_t x = 0;
    int32_t y = 0;
    int32_t width = 0;
    int32_t height = 0;

    [[nodiscard]] constexpr bool isValid() const noexcept { return width > 0 && height > 0; }
    [[nodiscard]] constexpr int32_t right() const noexcept { return x + width; }
    [[nodiscard]] constexpr int32_t bottom() const noexcept { return y + height; }

    [[nodiscard]] constexpr bool contains(PixelPoint p) const noexcept {
        return isValid() && p.x >= x && p.x < right() && p.y >= y && p.y < bottom();
    }

    [[nodiscard]] constexpr std::optional<PixelRect> intersection(const PixelRect& other) const noexcept {
        if (!isValid() || !other.isValid()) {
            return std::nullopt;
        }
        const int32_t nx = std::max(x, other.x);
        const int32_t ny = std::max(y, other.y);
        const int32_t nr = std::min(right(), other.right());
        const int32_t nb = std::min(bottom(), other.bottom());
        if (nr <= nx || nb <= ny) {
            return std::nullopt;
        }
        return PixelRect{nx, ny, nr - nx, nb - ny};
    }

    [[nodiscard]] static constexpr PixelRect fromDrag(PixelPoint start, PixelPoint end) noexcept {
        const int32_t minX = std::min(start.x, end.x);
        const int32_t minY = std::min(start.y, end.y);
        const int32_t maxX = std::max(start.x, end.x);
        const int32_t maxY = std::max(start.y, end.y);
        return PixelRect{minX, minY, (maxX - minX) + 1, (maxY - minY) + 1};
    }

    [[nodiscard]] static std::optional<PixelRect> unionOf(std::span<const PixelRect> rects) noexcept {
        bool found = false;
        int32_t minX = 0, minY = 0, maxR = 0, maxB = 0;
        for (const auto& r : rects) {
            if (!r.isValid()) {
                continue;
            }
            if (!found) {
                minX = r.x;
                minY = r.y;
                maxR = r.right();
                maxB = r.bottom();
                found = true;
            } else {
                minX = std::min(minX, r.x);
                minY = std::min(minY, r.y);
                maxR = std::max(maxR, r.right());
                maxB = std::max(maxB, r.bottom());
            }
        }
        if (!found) {
            return std::nullopt;
        }
        return PixelRect{minX, minY, maxR - minX, maxB - minY};
    }

    bool operator==(const PixelRect&) const = default;
};

struct LogicalRect {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;

    [[nodiscard]] constexpr bool isValid() const noexcept { return width > 0.0 && height > 0.0; }
    [[nodiscard]] constexpr double right() const noexcept { return x + width; }
    [[nodiscard]] constexpr double bottom() const noexcept { return y + height; }
    [[nodiscard]] constexpr bool contains(LogicalPoint p) const noexcept {
        return isValid() && p.x >= x && p.x < right() && p.y >= y && p.y < bottom();
    }
    bool operator==(const LogicalRect&) const = default;
};

struct DisplayGeometry {
    std::string name;
    std::string label;
    PixelRect physical;
    PixelRect logical;
    double dpr = 1.0;
    bool isPrimary = false;
    bool isHdrActive = false;
    float sdrWhiteLevelNits = 80.0f;

    [[nodiscard]] LogicalPoint physicalToLocal(PixelPoint p) const noexcept {
        if (!physical.isValid() || !logical.isValid()) {
            return {};
        }
        return LogicalPoint{
            static_cast<double>(p.x - physical.x) * static_cast<double>(logical.width) / static_cast<double>(physical.width),
            static_cast<double>(p.y - physical.y) * static_cast<double>(logical.height) / static_cast<double>(physical.height)};
    }

    [[nodiscard]] PixelPoint localToPhysical(LogicalPoint p) const noexcept {
        if (!physical.isValid() || !logical.isValid()) {
            return {};
        }
        return PixelPoint{
            physical.x + static_cast<int32_t>(std::floor(p.x * static_cast<double>(physical.width) / static_cast<double>(logical.width))),
            physical.y + static_cast<int32_t>(std::floor(p.y * static_cast<double>(physical.height) / static_cast<double>(logical.height)))};
    }

    [[nodiscard]] LogicalRect localRect(const PixelRect& rect) const noexcept {
        const auto tl = physicalToLocal({rect.x, rect.y});
        const auto br = physicalToLocal({rect.right(), rect.bottom()});
        return LogicalRect{tl.x, tl.y, br.x - tl.x, br.y - tl.y};
    }
};

}  // namespace swooframe::contracts
