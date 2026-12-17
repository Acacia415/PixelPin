#include "animation_internal.hpp"

#include <bit>

namespace swooframe::core::recorder {
namespace {

constexpr int cacheBits = 8;
constexpr int greenShortCodes = 2 * 512 - (256 + 24 + (1 << cacheBits));

uint32_t reverseCode(uint32_t code, int length) {
    code = ((code & 0x5555) << 1) | ((code >> 1) & 0x5555);
    code = ((code & 0x3333) << 2) | ((code >> 2) & 0x3333);
    code = ((code & 0x0f0f) << 4) | ((code >> 4) & 0x0f0f);
    return ((code << 8) | (code >> 8)) >> (16 - length) & ((1u << length) - 1);
}

void simpleTree(BitWriter& bits, uint8_t symbol, bool distance = false) {
    bits.put(1, 1);
    bits.put(distance, 1);
    bits.put(symbol > 1, 1);
    bits.put(symbol, symbol > 1 ? 8 : 1);
    if (distance) bits.put(1, 8);
}

void literalTree(BitWriter& bits, bool green) {
    // The green alphabet also carries run lengths and the color cache.
    constexpr std::array order{17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10};
    bits.put(0, 1);
    const int entries = green ? 14 : 12;
    bits.put(entries - 4, 4);
    for (int i = 0; i < entries; ++i) {
        const int length = order[i];
        bits.put(green ? (length == 9 || length == 10) : length == 8, 3);
    }
    bits.put(0, 1);
    if (green) {
        for (int i = 0; i < greenShortCodes; ++i) bits.put(0, 1);
        for (int i = greenShortCodes; i < 256 + 24 + (1 << cacheBits); ++i) bits.put(1, 1);
    }
}

void greenSymbol(BitWriter& bits, int symbol) {
    const bool shortCode = symbol < greenShortCodes;
    bits.put(reverseCode(shortCode ? symbol : symbol + greenShortCodes, shortCode ? 9 : 10), shortCode ? 9 : 10);
}

void runSymbol(BitWriter& bits, unsigned length, bool fromRowAbove) {
    const unsigned value = length - 1;
    const int extra = value < 4 ? 0 : std::bit_width(value) - 2;
    const int prefix = value < 4 ? value : 2 * (extra + 1) + ((value >> extra) & 1);
    greenSymbol(bits, 256 + prefix);
    bits.put(value & ((1u << extra) - 1), extra);
    bits.put(!fromRowAbove, 1);
}

}  // namespace

QByteArray webpPixels(const ImageBuffer& frame) {
    QByteArray result(1, '\x2f');
    const auto width = static_cast<std::size_t>(frame.width());
    const auto pixels = width * frame.height();
    const bool contiguous = static_cast<std::size_t>(frame.stride()) == width * 4;
    const auto pixel = [&](std::size_t offset) {
        const auto* data = contiguous ? frame.data() + offset * 4 :
                           frame.rowPtr(static_cast<int>(offset / width)) + (offset % width) * 4;
        return 0xff00'0000u | uint32_t(data[0]) << 16 | uint32_t(data[1]) << 8 | uint32_t(data[2]);
    };

    BitWriter bits(result);
    bits.put(frame.width() - 1, 14);
    bits.put(frame.height() - 1, 14);
    bits.put(0, 4);  // Opaque RGB, bitstream version 0.
    bits.put(0, 1);  // No transforms.
    bits.put(1, 1);
    bits.put(cacheBits, 4);
    bits.put(0, 1);  // One set of prefix codes for the image.
    literalTree(bits, true);
    literalTree(bits, false);
    literalTree(bits, false);
    simpleTree(bits, 255);
    simpleTree(bits, 0, true);

    std::array<uint32_t, 1 << cacheBits> cache{};
    const auto hash = [](uint32_t color) { return (0x1e35a7bdu * color) >> (32 - cacheBits); };
    for (std::size_t pos = 0; pos < pixels;) {
        const auto color = pixel(pos);
        const bool above = pos >= width && color == pixel(pos - width);
        const auto distance = above ? width : 1;
        std::size_t run = 0;
        if (pos >= distance && color == pixel(pos - distance)) {
            const auto limit = std::min<std::size_t>(4096, pixels - pos);
            do { ++run; } while (run < limit && pixel(pos + run) == pixel(pos + run - distance));
        }
        if (run >= 3) {
            runSymbol(bits, static_cast<unsigned>(run), above);
            for (const auto end = pos + run; pos < end; ++pos) {
                const auto item = pixel(pos);
                cache[hash(item)] = item;
            }
            continue;
        }

        const auto index = hash(color);
        if (cache[index] == color) {
            greenSymbol(bits, 256 + 24 + index);
        } else {
            greenSymbol(bits, (color >> 8) & 255);
            bits.put(reverseCode((color >> 16) & 255, 8), 8);
            bits.put(reverseCode(color & 255, 8), 8);
            cache[index] = color;
        }
        ++pos;
    }
    bits.finish();
    return result;
}

}  // namespace swooframe::core::recorder
