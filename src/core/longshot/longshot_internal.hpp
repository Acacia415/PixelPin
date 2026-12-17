#pragma once

#include <list>
#include <optional>
#include <span>

#include "swooframe/contracts/i_longshot_stitcher.hpp"

namespace swooframe::core::longshot {

using namespace contracts;

enum class Axis { Vertical, Horizontal };
enum class Edge { Front, Back };

struct Edges {
    int first = 0;
    int last = 0;
};

struct FixedRegions {
    Edges along;
    Edges cross;
};

struct GrayFrame {
    int length = 0;
    int crossPixels = 0;
    int lanes = 0;
    std::vector<uint8_t> samples;

    uint8_t at(int row, int lane) const { return samples[static_cast<std::size_t>(row) * lanes + lane]; }
};

struct Match {
    std::optional<double> shift;
    float confidence = 0.0f;
    FixedRegions regions;
};

int lengthOf(const ImageBuffer& frame, Axis axis);
int crossOf(const ImageBuffer& frame, Axis axis);
GrayFrame makeGray(const ImageBuffer& frame, Axis axis, std::stop_token stop);
FixedRegions fixedRegions(const GrayFrame& before, const GrayFrame& after,
                          const LongShotConfig& config, std::stop_token stop);
Match matchFrames(const GrayFrame& before, const GrayFrame& after,
                  const LongShotConfig& config, std::stop_token stop);

ImageBuffer extractRows(const ImageBuffer& frame, Axis axis, int start, int count,
                        double phase, std::stop_token stop = {});

class Canvas {
public:
    struct Segment {
        ImageBuffer pixels;
        int start;
        int count;
    };
    using Segments = std::list<Segment>;

    static Segments segment(ImageBuffer pixels);
    void replace(Edge edge, int removed, Segments& addition) noexcept;
    void clear() noexcept;
    int length() const noexcept { return length_; }
    int cross() const noexcept { return strips_.empty() ? 0 : strips_.front().pixels.width(); }
    ImageBuffer copyEdge(Edge edge, int count) const;
    ImageBuffer render(Axis axis, Edges trim, bool preview) const;

private:
    std::list<Segment> strips_;
    int length_ = 0;
};

}  // namespace swooframe::core::longshot
