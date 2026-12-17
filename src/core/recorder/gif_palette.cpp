#include "animation_internal.hpp"

#include <vector>

namespace swooframe::core::recorder {
namespace {

int colorBin(const uint8_t* rgb) {
    return (rgb[0] >> 3) << 10 | (rgb[1] >> 3) << 5 | (rgb[2] >> 3);
}

int component(int index, int channel) {
    return (index >> (10 - channel * 5)) & 31;
}

struct Box {
    std::size_t first = 0, last = 0;
    uint64_t weight = 0;
    uint64_t score = 0;
    int axis = 0;
};

}  // namespace

void GifPalette::sample(const ImageBuffer& frame) {
    const int xStep = std::max(1, frame.width() / 80);
    const int yStep = std::max(1, frame.height() / 56);
    for (int y = yStep / 2; y < frame.height(); y += yStep) {
        const auto* row = frame.rowPtr(y);
        for (int x = xStep / 2; x < frame.width(); x += xStep) {
            const auto* rgb = row + std::size_t(x) * 4;
            auto& bin = histogram_[colorBin(rgb)];
            ++bin.weight;
            for (int c = 0; c < 3; ++c) bin.sum[c] += rgb[c];
        }
    }
}

void GifPalette::build() {
    std::vector<int> occupied;
    for (int i = 0; i < static_cast<int>(histogram_.size()); ++i)
        if (histogram_[i].weight) occupied.push_back(i);
    if (occupied.empty()) return;

    const auto describe = [&](std::size_t first, std::size_t last) {
        Box box{first, last};
        std::array low{31, 31, 31}, high{0, 0, 0};
        for (auto i = first; i < last; ++i) {
            box.weight += histogram_[occupied[i]].weight;
            for (int c = 0; c < 3; ++c) {
                const auto value = component(occupied[i], c);
                low[c] = std::min(low[c], value);
                high[c] = std::max(high[c], value);
            }
        }
        int widest = 0;
        for (int c = 0; c < 3; ++c) {
            const auto spread = high[c] - low[c];
            if (spread > widest) {
                widest = spread;
                box.axis = c;
            }
        }
        box.score = uint64_t(widest) * widest * box.weight;
        return box;
    };

    std::vector<Box> boxes{describe(0, occupied.size())};
    boxes.reserve(colors_.size());
    while (boxes.size() < colors_.size()) {
        const auto box = std::max_element(boxes.begin(), boxes.end(),
            [](const Box& a, const Box& b) { return a.score < b.score; });
        if (!box->score) break;
        const int axis = box->axis;
        std::sort(occupied.begin() + box->first, occupied.begin() + box->last,
            [axis](int a, int b) { return component(a, axis) < component(b, axis); });
        auto split = box->first;
        uint64_t weight = 0;
        do { weight += histogram_[occupied[split++]].weight; }
        while (split + 1 < box->last && weight < box->weight / 2);
        const auto right = describe(split, box->last);
        *box = describe(box->first, split);
        boxes.push_back(right);
    }

    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const auto& box = boxes[i];
        std::array<uint64_t, 3> sum{};
        for (auto j = box.first; j < box.last; ++j)
            for (int c = 0; c < 3; ++c) sum[c] += histogram_[occupied[j]].sum[c];
        for (int c = 0; c < 3; ++c) colors_[i][c] = static_cast<uint8_t>((sum[c] + box.weight / 2) / box.weight);
    }

    for (int i = 0; i < static_cast<int>(nearest_.size()); ++i) {
        const auto& bin = histogram_[i];
        std::array<int, 3> rgb{};
        for (int c = 0; c < 3; ++c)
            rgb[c] = bin.weight ? static_cast<int>(bin.sum[c] / bin.weight) : component(i, c) * 8 + 4;
        int best = 3 * 256 * 256;
        for (std::size_t color = 0; color < boxes.size(); ++color) {
            int cost = 0;
            for (int c = 0; c < 3; ++c) {
                const int distance = rgb[c] - colors_[color][c];
                cost += distance * distance;
            }
            if (cost < best) {
                best = cost;
                nearest_[i] = static_cast<uint8_t>(color);
            }
        }
    }
}

QByteArray GifPalette::colors() const {
    QByteArray bytes;
    bytes.reserve(768);
    for (const auto& color : colors_)
        for (const auto component : color) bytes.append(static_cast<char>(component));
    return bytes;
}

uint8_t GifPalette::index(const uint8_t* rgba) const { return nearest_[colorBin(rgba)]; }

}  // namespace swooframe::core::recorder
