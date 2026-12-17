#include "capture_internal.hpp"

#include <bit>

#include <qfloat16.h>

namespace swooframe::core::capture {
namespace {

float clean(float channel) {
    return std::isfinite(channel) ? std::max(0.0f, channel) : 0.0f;
}

float halfValue(uint16_t bits) {
    const int exponent = (bits >> 10) & 31;
    if (bits & 0x8000 || exponent == 31) return 0.0f;
    if (exponent == 0) return std::ldexp(static_cast<float>(bits & 1023), -24);
    return std::bit_cast<float>((static_cast<uint32_t>(exponent + 112) << 23) |
                               (static_cast<uint32_t>(bits & 1023) << 13));
}

uint8_t srgb(float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    const auto encoded = v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::nearbyint(encoded * 255.0f));
}

constexpr float m1 = 2610.0f / 16384.0f, m2 = 2523.0f / 32.0f;
constexpr float c1 = 3424.0f / 4096.0f, c2 = 2413.0f / 128.0f, c3 = 2392.0f / 128.0f;

float fromSt2084(float v) {
    const float root = std::pow(v, 1.0f / m2);
    return std::pow(std::max(root - c1, 0.0f) / std::max(c2 - c3 * root, 1e-6f), 1.0f / m1);
}

float mappedHighlightCeiling(float ceiling) {
    // Above the threshold Python clamps in PQ space. Cache the float32 round-trip per display.
    const float p = std::pow(ceiling, m1);
    return fromSt2084(std::pow((c1 + c2 * p) / (1.0f + c3 * p), m2));
}

float mapChannel(float channel, HdrToneMapFilter filter) {
    switch (filter) {
    case HdrToneMapFilter::AcesFilmic:
        return channel * (2.51f * channel + 0.03f) / (channel * (2.43f * channel + 0.59f) + 0.14f);
    case HdrToneMapFilter::StandardReinhard:
        return channel / (1.0f + channel);
    default:
        return channel;
    }
}

}  // namespace

HdrPixelTransform::HdrPixelTransform(const Display& display, HdrToneMapFilter filter)
    : filter_(display.geometry.isHdrActive ? filter : HdrToneMapFilter::Raw),
      whiteScale_(filter_ == HdrToneMapFilter::Raw ? 1.0f : std::max(0.001f, display.geometry.sdrWhiteLevelNits / 80.0f)),
      ceiling_(std::max(1.0f, display.peakNits / 1000.0f)),
      highlightThreshold_(std::bit_cast<uint16_t>(qfloat16(std::min(ceiling_ * whiteScale_, 65504.0f)))),
      mappedCeiling_(mappedHighlightCeiling(ceiling_)),
      hdr_(display.geometry.isHdrActive),
      halfToSrgb_(0x8000) {
    for (std::size_t bits = 0; bits < halfToSrgb_.size(); ++bits)
        halfToSrgb_[bits] = srgb(mapChannel(halfValue(static_cast<uint16_t>(bits)) / whiteScale_, filter_));
    // Positive infinity is a saturated LUT entry, never a finite highlight peak.
    halfToSrgb_[0x7c00] = srgb(mapChannel(10000.0f / whiteScale_, filter_));
}

void HdrPixelTransform::convert(float r, float g, float b, uint8_t* target) const {
    r = clean(r);
    g = clean(g);
    b = clean(b);
    const auto peak = std::max({r, g, b});
    // The legacy Standard rolloff caps the peak while keeping all channel ratios.
    const auto divisor = filter_ == HdrToneMapFilter::SdrWhiteClamp ? std::max(whiteScale_, peak / ceiling_) : whiteScale_;
    target[0] = srgb(mapChannel(r / divisor, filter_));
    target[1] = srgb(mapChannel(g / divisor, filter_));
    target[2] = srgb(mapChannel(b / divisor, filter_));
}

void HdrPixelTransform::scRgb(const uint16_t* pixel, uint8_t* target) const {
    const auto over = [this](uint16_t bits) { return bits > highlightThreshold_ && bits < 0x7c00; };
    if (filter_ == HdrToneMapFilter::SdrWhiteClamp && (over(pixel[0]) || over(pixel[1]) || over(pixel[2]))) {
        const auto nan = [](uint16_t bits) { return (bits & 0x7fff) > 0x7c00; };
        if (!nan(pixel[0]) && !nan(pixel[1]) && !nan(pixel[2])) {
            // For a mixed infinite/finite highlight the original normalization yields zero.
            if (pixel[0] == 0x7c00 || pixel[1] == 0x7c00 || pixel[2] == 0x7c00) {
                std::fill_n(target, 3, uint8_t{0});
                return;
            }
            const float r = halfValue(pixel[0]) / whiteScale_;
            const float g = halfValue(pixel[1]) / whiteScale_;
            const float b = halfValue(pixel[2]) / whiteScale_;
            const float scale = mappedCeiling_ / std::max({r, g, b});
            target[0] = srgb(r * scale);
            target[1] = srgb(g * scale);
            target[2] = srgb(b * scale);
            return;
        }
    }
    for (int channel = 0; channel < 3; ++channel)
        target[channel] = pixel[channel] < halfToSrgb_.size() ? halfToSrgb_[pixel[channel]] : 0;
}

void HdrPixelTransform::pq(uint32_t pixel, uint8_t* target) const {
    const float r = (pixel & 1023) / 1023.0f;
    const float g = ((pixel >> 10) & 1023) / 1023.0f;
    const float b = ((pixel >> 20) & 1023) / 1023.0f;
    if (!hdr_) {
        target[0] = static_cast<uint8_t>(std::lround(r * 255));
        target[1] = static_cast<uint8_t>(std::lround(g * 255));
        target[2] = static_cast<uint8_t>(std::lround(b * 255));
        return;
    }
    const float lr = 125.0f * fromSt2084(r), lg = 125.0f * fromSt2084(g), lb = 125.0f * fromSt2084(b);
    // Linear Rec.2020 to linear sRGB primaries.
    convert(1.6605f * lr - 0.5876f * lg - 0.0728f * lb,
           -0.1246f * lr + 1.1329f * lg - 0.0083f * lb,
           -0.0182f * lr - 0.1006f * lg + 1.1187f * lb, target);
}

}  // namespace swooframe::core::capture
