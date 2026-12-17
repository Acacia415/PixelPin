#include "longshot_internal.hpp"

#include <cmath>

namespace swooframe::core::longshot {
namespace {

uint8_t luma(const uint8_t* rgba) {
    // Composite transparent pixels over white, as capture consumers display them.
    const int gray = (77 * rgba[0] + 150 * rgba[1] + 29 * rgba[2]) >> 8;
    return static_cast<uint8_t>((gray * rgba[3] + 255 * (255 - rgba[3]) + 127) / 255);
}

int edgeLength(std::span<const double> activity, std::span<const double> texture, double pixelsPerLane) {
    const auto limit = activity.size() / 3;
    const auto sumAcross = [](std::span<const double> data) {
        double sum = 0;
        for (auto value : data) sum += value;
        return sum / data.size();
    };
    const auto moving = std::find_if(activity.begin(), activity.begin() + limit, [](double score) { return score >= 0.14; });
    const auto stationary = static_cast<std::size_t>(moving - activity.begin());
    if (moving != activity.begin() + limit && stationary >= 2 &&
        stationary * pixelsPerLane >= 3 && sumAcross(texture.first(stationary)) > 1.0 &&
        sumAcross(activity.subspan(stationary, std::min<std::size_t>(8, activity.size() - stationary))) >= 0.35)
        return static_cast<int>(stationary);

    const auto narrow = std::min<std::size_t>(18, std::max<std::size_t>(4, activity.size() / 12));
    const auto maxLanes = std::min(narrow, static_cast<std::size_t>(std::ceil(18 / pixelsPerLane)));
    for (auto count = maxLanes; count >= 2 && count + 6 <= activity.size(); --count) {
        if (count * pixelsPerLane < 4) break;
        const auto prefix = activity.first(count);
        if (sumAcross(prefix) < 0.26 && *std::max_element(prefix.begin(), prefix.end()) >= 0.03 &&
            prefix.back() < 0.30 && sumAcross(activity.subspan(count, 6)) > 0.52)
            return static_cast<int>(count);
    }
    return 0;
}

Edges sidebars(const GrayFrame& a, const GrayFrame& b, std::stop_token stop) {
    if (a.length < 16 || a.lanes < 36) return {};
    const int inner = a.lanes / 4;
    const int central = a.lanes - 2 * inner;
    std::vector<double> activity(a.lanes), sum(a.lanes), square(a.lanes);
    int rows = 0;
    const int step = std::max(1, a.length / 512);
    for (int y = 0; y < a.length; y += step) {
        if (stop.stop_requested()) return {};
        int active = 0;
        for (int x = inner; x < a.lanes - inner; ++x)
            active += std::abs(int(a.at(y, x)) - b.at(y, x)) > 8;
        if (active * 4 < central) continue;
        ++rows;
        for (int x = 0; x < a.lanes; ++x) {
            const double value = a.at(y, x);
            activity[x] += std::abs(value - b.at(y, x)) > 8;
            sum[x] += value;
            square[x] += value * value;
        }
    }
    if (rows < 12) return {};

    double centerActivity = 0;
    for (int x = 0; x < a.lanes; ++x) {
        activity[x] /= rows;
        const double mean = sum[x] / rows;
        square[x] = std::sqrt(std::max(0.0, square[x] / rows - mean * mean));
        if (x >= inner && x < a.lanes - inner) centerActivity += activity[x];
    }
    if (centerActivity / central < 0.35) return {};
    const double scale = double(a.crossPixels) / a.lanes;
    const auto left = edgeLength(activity, square, scale);
    std::reverse(activity.begin(), activity.end());
    std::reverse(square.begin(), square.end());
    const auto right = edgeLength(activity, square, scale);
    return {left, right};
}

Edges headers(const GrayFrame& before, const GrayFrame& after, Edges sides, std::stop_token stop) {
    const int width = before.lanes - sides.first - sides.last;
    const int pad = width >= 20 ? width / 25 : 0;
    const int x0 = sides.first + pad, x1 = before.lanes - sides.last - pad;
    int first = before.length, last = -1;
    for (int y = 0; y < before.length; ++y) {
        if ((y & 127) == 0 && stop.stop_requested()) return {};
        int active = 0;
        for (int x = x0; x < x1; ++x)
            active += std::abs(int(before.at(y, x)) - after.at(y, x)) > 6;
        if (active * 40 > x1 - x0) {
            first = std::min(first, y);
            last = y;
        }
    }
    if (last < first) return {};
    const int maxBar = static_cast<int>(int64_t(before.length) * 35 / 100);
    // A long unchanged edge can be part of the moving page. Treat only measured bars as fixed.
    const int leading = first <= maxBar ? first : 0;
    const int trailing = before.length - 1 - last;
    return {leading, trailing <= maxBar ? trailing : 0};
}

}  // namespace

int lengthOf(const ImageBuffer& image, Axis axis) { return axis == Axis::Vertical ? image.height() : image.width(); }
int crossOf(const ImageBuffer& image, Axis axis) { return axis == Axis::Vertical ? image.width() : image.height(); }

GrayFrame makeGray(const ImageBuffer& image, Axis axis, std::stop_token stop) {
    if (stop.stop_requested()) return {};
    GrayFrame output;
    output.length = lengthOf(image, axis);
    output.crossPixels = crossOf(image, axis);
    output.lanes = std::min(256, output.crossPixels);
    output.samples.resize(static_cast<std::size_t>(output.length) * output.lanes);
    // Keep every position along the scroll axis. Average lanes only across the viewport.
    for (int row = 0; row < output.length; ++row) {
        if ((row & 31) == 0 && stop.stop_requested()) return {};
        const auto* source = axis == Axis::Vertical ? image.rowPtr(row) : nullptr;
        auto* dest = output.samples.data() + static_cast<std::size_t>(row) * output.lanes;
        for (int lane = 0; lane < output.lanes; ++lane) {
            const auto low = static_cast<int>(int64_t(lane) * output.crossPixels / output.lanes);
            const auto high = static_cast<int>(int64_t(lane + 1) * output.crossPixels / output.lanes);
            const int count = std::min(4, high - low);
            int total = 0;
            for (int i = 0; i < count; ++i) {
                const auto sample = low + (2 * i + 1) * (high - low) / (2 * count);
                const auto* pixel = source ? source + std::size_t(sample) * 4 : image.rowPtr(sample) + std::size_t(row) * 4;
                total += luma(pixel);
            }
            dest[lane] = static_cast<uint8_t>(total / count);
        }
    }
    return output;
}

FixedRegions fixedRegions(const GrayFrame& before, const GrayFrame& after,
                          const LongShotConfig& config, std::stop_token stop) {
    const auto cross = config.stripFixedSidebars ? sidebars(before, after, stop) : Edges{};
    const auto along = config.stripFixedHeadersFooters ? headers(before, after, cross, stop) : Edges{};
    return {along, cross};
}

}  // namespace swooframe::core::longshot
