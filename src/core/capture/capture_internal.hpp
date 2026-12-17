#pragma once

#include <algorithm>
#include <cmath>
#include <memory>
#include <span>

#include "swooframe/contracts/i_capture_backend.hpp"

#ifdef _WIN32
#include "../windows/physical_dpi_context.hpp"
#endif

namespace swooframe::core::capture {

using namespace contracts;

struct Display {
    DisplayGeometry geometry;
    bool wideColor = false;
    float peakNits = 1000.0f;
#ifdef _WIN32
    HMONITOR monitor = nullptr;
#endif

    void setAdvancedColor(bool enabled, uint32_t whiteLevel) {
        wideColor = enabled;
        // If IDXGIOutput6 is unavailable the Windows setting is the only HDR signal.
        geometry.isHdrActive = enabled;
        geometry.sdrWhiteLevelNits = !enabled ? 80.0f : whiteLevel == 0 ? 240.0f
            : static_cast<float>(std::round(whiteLevel * 0.08));
    }

    void setDxgiColor(bool pq, float maxLuminance) {
        geometry.isHdrActive = wideColor && pq;
        peakNits = std::max(1000.0f, maxLuminance);
    }
};

constexpr bool shouldUseDxgi(CaptureBackendKind preferred, int windowsBuild, bool advancedColor) {
    if (preferred != CaptureBackendKind::Auto) return preferred == CaptureBackendKind::DxgiDuplication;
    return windowsBuild >= 20348 || (windowsBuild >= 19041 && advancedColor);
}

enum class DesktopUpdate { Wait, Reuse, Copy };

constexpr DesktopUpdate desktopUpdate(bool hasDesktop, int64_t lastPresentTime) {
    if (lastPresentTime != 0) return DesktopUpdate::Copy;
    return hasDesktop ? DesktopUpdate::Reuse : DesktopUpdate::Wait;
}

// Inspect the original surface, before conversion overwrites its alpha channel.
// Opaque black is valid. Uninitialized row padding is not desktop content.
inline bool hasSurfaceData(const uint8_t* pixels, std::size_t rowBytes, std::size_t pitch, unsigned rows) {
    if (!pixels || !rowBytes || pitch < rowBytes) return false;
    for (unsigned y = 0; y < rows; ++y) {
        const auto* row = pixels + y * pitch;
        if (std::any_of(row, row + rowBytes, [](uint8_t byte) { return byte != 0; })) return true;
    }
    return false;
}

bool applyScreenLayout(std::span<Display> displays, std::span<const DisplayGeometry> screens);
bool sameLayout(std::span<const Display> before, std::span<const Display> after);
std::vector<Display> displayLayout();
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
    void retainDisplays(const std::vector<Display>& displays, CaptureBackendKind preferred, int windowsBuild);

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
    uint16_t highlightThreshold_;
    float mappedCeiling_;
    bool hdr_;
    std::vector<uint8_t> halfToSrgb_;
};

}  // namespace swooframe::core::capture
