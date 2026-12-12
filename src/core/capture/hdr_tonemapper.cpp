#include "capture_internal.hpp"

#include <bit>

namespace pixelpin::core::capture {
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
    return static_cast<uint8_t>(std::lround(encoded * 255.0f));
}

float pqLinear(float v) {
    constexpr float m1 = 2610.0f / 16384.0f, m2 = 2523.0f / 32.0f;
    constexpr float c1 = 3424.0f / 4096.0f, c2 = 2413.0f / 128.0f, c3 = 2392.0f / 128.0f;
    const float root = std::pow(std::clamp(v, 0.0f, 1.0f), 1.0f / m2);
    return 125.0f * std::pow(std::max(root - c1, 0.0f) / (c2 - c3 * root), 1.0f / m1);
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
    if (filter_ == HdrToneMapFilter::SdrWhiteClamp &&
        std::max({halfValue(pixel[0]), halfValue(pixel[1]), halfValue(pixel[2])}) > ceiling_ * whiteScale_) {
        convert(halfValue(pixel[0]), halfValue(pixel[1]), halfValue(pixel[2]), target);
        return;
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
    const float lr = pqLinear(r), lg = pqLinear(g), lb = pqLinear(b);
    // Linear Rec.2020 to linear sRGB primaries.
    convert(1.6605f * lr - 0.5876f * lg - 0.0728f * lb,
           -0.1246f * lr + 1.1329f * lg - 0.0083f * lb,
           -0.0182f * lr - 0.1006f * lg + 1.1187f * lb, target);
}

}  // namespace pixelpin::core::capture
