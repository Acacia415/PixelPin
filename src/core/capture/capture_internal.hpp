#pragma once

#include <memory>

#include "pixelpin/contracts/i_capture_backend.hpp"

#ifdef _WIN32
#include "../windows/physical_dpi_context.hpp"
#endif

namespace pixelpin::core::capture {

using namespace contracts;

struct Display {
    DisplayGeometry geometry;
    bool wideColor = false;
    float peakNits = 1000.0f;
#ifdef _WIN32
    HMONITOR monitor = nullptr;
#endif
};

std::vector<Display> displayTopology();
ImageBuffer captureGdi(const Display& display);
#ifdef _WIN32
ImageBuffer captureGdiRegion(const PixelRect& bounds);
#endif

class DesktopDuplicator {
public:
    DesktopDuplicator();
    ~DesktopDuplicator();
    ImageBuffer capture(const Display& display, HdrToneMapFilter filter, bool& toneMapped);
    void retainDisplays(const std::vector<Display>& displays);

private:
    struct State;
    std::unique_ptr<State> state_;
};

struct HdrPixelTransform {
    HdrPixelTransform(const Display& display, HdrToneMapFilter filter);
    void scRgb(const uint16_t* pixel, uint8_t* target) const;
    void pq(uint32_t pixel, uint8_t* target) const;

private:
    void convert(float r, float g, float b, uint8_t* target) const;
    HdrToneMapFilter filter_;
    float whiteScale_;
    float ceiling_;
    bool hdr_;
    std::vector<uint8_t> halfToSrgb_;
};

}  // namespace pixelpin::core::capture
