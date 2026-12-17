#include "ocr_internal.hpp"

#include <limits>

namespace swooframe::core::ocr {
namespace {

struct Moment {
    double x = 0, y = 0, xx = 0, yy = 0, xy = 0;
    double score = 0;
    int confident = 0;

    void observe(int px, int py, float probability) {
        x += px;
        y += py;
        xx += px * double(px);
        yy += py * double(py);
        xy += px * double(py);
        if (probability >= 0.30f) {
            score += probability;
            ++confident;
        }
    }

    double angle(double count) const {
        const auto a = xx - x * x / count;
        const auto b = yy - y * y / count;
        const auto cross = xy - x * y / count;
        const auto eccentricity = std::hypot(a - b, 2 * cross) / std::max(1.0, a + b);
        return eccentricity < 0.25 ? 0.0 : 0.5 * std::atan2(2 * cross, a - b);
    }
};

struct Extent {
    double low = std::numeric_limits<double>::max(), high = -std::numeric_limits<double>::max();
    void include(double value) { low = std::min(low, value); high = std::max(high, value); }
    double length() const { return high - low + 1; }
};

std::optional<Quad> contourBox(std::span<const int> region, const Moment& moment, int width, int height, QSize original) {
    if (moment.confident < 8 || moment.score / moment.confident < 0.50) return {};
    const auto angle = moment.angle(static_cast<double>(region.size()));
    const auto c = std::cos(angle), s = std::sin(angle);
    Extent along, across;
    for (int index : region) {
        const int x = index % width, y = index / width;
        along.include(x * c + y * s);
        across.include(-x * s + y * c);
    }
    if (across.length() < 3 || along.length() < 3) return {};
    const auto padding = 1.6 * along.length() * across.length() / (2 * (along.length() + across.length()));
    const double xFactor = double(original.width()) / width, yFactor = double(original.height()) / height;
    const auto convert = [&](double u, double v) {
        return QPointF(std::clamp((u * c - v * s + 0.5) * xFactor, 0.0, double(original.width())),
                       std::clamp((u * s + v * c + 0.5) * yFactor, 0.0, double(original.height())));
    };
    return Quad{convert(along.low - padding, across.low - padding),
                convert(along.high + padding, across.low - padding),
                convert(along.high + padding, across.high + padding),
                convert(along.low - padding, across.high + padding)};
}

}  // namespace

std::vector<Quad> textRegions(std::span<const float> probabilities, int width, int height,
                              QSize original, std::stop_token stop) {
    if (width <= 0 || height <= 0 || int64_t(width) * height > 5000000 || stop.stop_requested() ||
        probabilities.size() != static_cast<std::size_t>(width) * height) return {};
    std::vector<uint8_t> mask(probabilities.size());
    // A one-pixel dilation joins the small gaps in the DBNet foreground.
    for (int y = 0; y < height; ++y) {
        if (stop.stop_requested()) return {};
        for (int x = 0; x < width; ++x) {
            if (probabilities[y * width + x] < 0.30f || !std::isfinite(probabilities[y * width + x])) continue;
            mask[y * width + x] = 1;
            if (x + 1 < width) mask[y * width + x + 1] = 1;
            if (y + 1 < height) {
                mask[(y + 1) * width + x] = 1;
                if (x + 1 < width) mask[(y + 1) * width + x + 1] = 1;
            }
        }
    }
    std::vector<Quad> regions;
    std::vector<int> queue;
    for (std::size_t seed = 0; seed < mask.size() && regions.size() < 1000; ++seed) {
        if ((seed & 4095) == 0 && stop.stop_requested()) return {};
        if (!mask[seed]) continue;
        mask[seed] = 0;
        queue.clear();
        queue.push_back(static_cast<int>(seed));
        Moment moment;
        for (std::size_t i = 0; i < queue.size(); ++i) {
            if ((i & 4095) == 0 && stop.stop_requested()) return {};
            const auto at = queue[i];
            const int x = at % width, y = at / width;
            const auto probability = probabilities[at];
            moment.observe(x, y, std::isfinite(probability) ? probability : 0);
            for (int dy = -1; dy <= 1; ++dy) {
                if (y + dy < 0 || y + dy >= height) continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    if (x + dx < 0 || x + dx >= width) continue;
                    const int next = (y + dy) * width + x + dx;
                    if (mask[next]) {
                        mask[next] = 0;
                        queue.push_back(next);
                    }
                }
            }
        }
        if (auto box = contourBox(queue, moment, width, height, original)) regions.push_back(*box);
    }
    return regions;
}

}  // namespace swooframe::core::ocr
