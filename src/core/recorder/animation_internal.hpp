#pragma once

#include <array>

#include <QByteArray>

#include "recorder_internal.hpp"

namespace swooframe::core::recorder {

class GifPalette {
public:
    void sample(const ImageBuffer& frame);
    void build();
    QByteArray colors() const;
    uint8_t index(const uint8_t* rgba) const;

private:
    struct Bin {
        uint64_t weight = 0;
        std::array<uint64_t, 3> sum{};
    };
    std::array<Bin, 1 << 15> histogram_{};
    std::array<std::array<uint8_t, 3>, 256> colors_{};
    std::array<uint8_t, 1 << 15> nearest_{};
};

QByteArray webpPixels(const ImageBuffer& frame);

inline void appendLittle(QByteArray& bytes, uint32_t value, int count) {
    for (int i = 0; i < count; ++i) {
        bytes.append(static_cast<char>(value & 255));
        value >>= 8;
    }
}

class BitWriter {
public:
    explicit BitWriter(QByteArray& bytes) : bytes_(bytes) {}
    void put(uint32_t value, int bits) {
        pending_ |= value << count_;
        count_ += bits;
        while (count_ >= 8) {
            bytes_.append(static_cast<char>(pending_ & 255));
            pending_ >>= 8;
            count_ -= 8;
        }
    }
    void finish() { if (count_) put(0, 8 - count_); }

private:
    QByteArray& bytes_;
    uint32_t pending_ = 0;
    int count_ = 0;
};

}  // namespace swooframe::core::recorder
