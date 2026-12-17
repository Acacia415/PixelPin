#include "longshot_internal.hpp"

#include <cmath>
#include <new>

namespace swooframe::core::longshot {
namespace {

void blend(const uint8_t* a, const uint8_t* b, double weight, uint8_t* out) {
    for (int channel = 0; channel < 4; ++channel)
        out[channel] = static_cast<uint8_t>(std::lround(a[channel] + weight * (int(b[channel]) - a[channel])));
}

void compact(Canvas::Segment& strip) noexcept {
    if (int64_t(strip.count) * 2 >= strip.pixels.height()) return;
    try {
        strip.pixels = ImageBuffer::fromRaw(strip.pixels.rowPtr(strip.start), strip.pixels.width(),
                                            strip.count, strip.pixels.stride());
        strip.start = 0;
    } catch (const std::bad_alloc&) {
        // Keep the surviving slice valid when there is no room for a smaller backing buffer.
    }
}

}  // namespace

ImageBuffer extractRows(const ImageBuffer& frame, Axis axis, int start, int count,
                        double phase, std::stop_token stop) {
    if (count <= 0) return {};
    const auto cross = crossOf(frame, axis);
    const auto length = lengthOf(frame, axis);
    ImageBuffer image(cross, count);
    for (int row = 0; row < count; ++row) {
        if ((row & 31) == 0 && stop.stop_requested()) return {};
        auto* output = image.rowPtr(row);
        const auto position = std::clamp(start + row + phase, 0.0, double(length - 1));
        const auto first = static_cast<int>(position);
        const auto second = std::min(length - 1, first + 1);
        const auto fraction = position - first;
        if (axis == Axis::Vertical) {
            const auto* a = frame.rowPtr(first);
            if (fraction == 0.0) {
                std::memcpy(output, a, static_cast<std::size_t>(cross) * 4);
                continue;
            }
            const auto* b = frame.rowPtr(second);
            for (int x = 0; x < cross; ++x, a += 4, b += 4, output += 4) blend(a, b, fraction, output);
        } else {
            for (int x = 0; x < cross; ++x, output += 4) {
                const auto* source = frame.rowPtr(x);
                const auto* a = source + static_cast<std::size_t>(first) * 4;
                if (fraction == 0.0) std::memcpy(output, a, 4);
                else blend(a, source + static_cast<std::size_t>(second) * 4, fraction, output);
            }
        }
    }
    return image;
}

Canvas::Segments Canvas::segment(ImageBuffer image) {
    Segments result;
    const auto count = image.height();
    if (count) result.push_back({std::move(image), 0, count});
    return result;
}

void Canvas::replace(Edge edge, int removed, Segments& addition) noexcept {
    length_ -= removed;
    const bool front = edge == Edge::Front;
    while (removed > 0) {
        auto& strip = front ? strips_.front() : strips_.back();
        if (removed < strip.count) {
            if (front) strip.start += removed;
            strip.count -= removed;
            compact(strip);
            break;
        }
        removed -= strip.count;
        if (front) strips_.pop_front();
        else strips_.pop_back();
    }
    for (const auto& item : addition) length_ += item.count;
    strips_.splice(front ? strips_.begin() : strips_.end(), addition);
}

void Canvas::clear() noexcept {
    strips_.clear();
    length_ = 0;
}

ImageBuffer Canvas::copyEdge(Edge edge, int count) const {
    if (!count) return {};
    ImageBuffer result(cross(), count);
    const auto stride = static_cast<std::size_t>(cross()) * 4;
    const auto copy = [&](const Segment& strip, int from, int target, int rows) {
        if (static_cast<std::size_t>(strip.pixels.stride()) == stride) {
            std::memcpy(result.rowPtr(target), strip.pixels.rowPtr(strip.start + from), stride * rows);
            return;
        }
        for (int row = 0; row < rows; ++row)
            std::memcpy(result.rowPtr(target + row), strip.pixels.rowPtr(strip.start + from + row), stride);
    };
    if (edge == Edge::Front) {
        int offset = 0;
        for (const auto& strip : strips_) {
            const auto take = std::min(strip.count, count - offset);
            copy(strip, 0, offset, take);
            offset += take;
            if (offset == count) break;
        }
    } else {
        int offset = count;
        for (auto strip = strips_.rbegin(); strip != strips_.rend() && offset > 0; ++strip) {
            const auto take = std::min(strip->count, offset);
            offset -= take;
            copy(*strip, strip->count - take, offset, take);
        }
    }
    return result;
}

ImageBuffer Canvas::render(Axis axis, Edges trim, bool preview) const {
    if (!length_) return {};
    constexpr int previewSide = 512;
    const auto across = cross() - trim.first - trim.last;
    const auto scale = preview ? std::min(1.0, double(previewSide) / std::max(across, length_)) : 1.0;
    const auto outputLength = std::max(1, static_cast<int>(std::lround(length_ * scale)));
    const auto outputCross = std::max(1, static_cast<int>(std::lround(across * scale)));
    const bool vertical = axis == Axis::Vertical;
    ImageBuffer result(vertical ? outputCross : outputLength, vertical ? outputLength : outputCross);

    auto strip = strips_.begin();
    int previous = 0;
    for (int cursor = 0; cursor < outputLength; ++cursor) {
        const int row = static_cast<int>((2LL * cursor + 1) * length_ / (2LL * outputLength));
        while (row >= previous + strip->count) {
            previous += strip->count;
            ++strip;
        }
        const auto* source = strip->pixels.rowPtr(strip->start + row - previous) + std::size_t(trim.first) * 4;
        if (vertical && outputCross == across) {
            std::memcpy(result.rowPtr(cursor), source, static_cast<std::size_t>(across) * 4);
            continue;
        }
        for (int x = 0; x < outputCross; ++x) {
            const int at = static_cast<int>((2LL * x + 1) * across / (2LL * outputCross));
            auto* target = vertical ? result.rowPtr(cursor) + std::size_t(x) * 4 :
                                      result.rowPtr(x) + std::size_t(cursor) * 4;
            std::memcpy(target, source + std::size_t(at) * 4, 4);
        }
    }
    return result;
}

}  // namespace swooframe::core::longshot
