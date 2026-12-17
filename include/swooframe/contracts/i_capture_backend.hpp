#pragma once

#include <cstdint>
#include <vector>

#include "swooframe/contracts/geometry.hpp"
#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::contracts {

enum class CaptureBackendKind : uint8_t {
    Auto = 0,
    DxgiDuplication = 1,
    GdiFallback = 2
};

enum class HdrToneMapFilter : uint8_t {
    Raw = 0,
    StandardReinhard = 1,
    AcesFilmic = 2,
    SdrWhiteClamp = 3
};

struct ScreenFrame {
    DisplayGeometry display;
    ImageBuffer image;
    CaptureBackendKind usedBackend = CaptureBackendKind::Auto;
    bool wasHdrToneMapped = false;
};

struct CaptureSnapshot {
    std::vector<ScreenFrame> frames;
    PixelRect virtualBounds;
    int64_t timestampMs = 0;

    [[nodiscard]] bool empty() const noexcept { return frames.empty() || !virtualBounds.isValid(); }
};

class ICaptureBackend {
public:
    virtual ~ICaptureBackend() = default;

    [[nodiscard]] virtual std::vector<DisplayGeometry> enumerateDisplays() const = 0;

    [[nodiscard]] virtual CaptureSnapshot captureAllDisplays(
        CaptureBackendKind preferred = CaptureBackendKind::Auto,
        HdrToneMapFilter hdrFilter = HdrToneMapFilter::AcesFilmic) = 0;

    [[nodiscard]] virtual ImageBuffer captureRegion(const PixelRect& region) {
        return composeSelection(captureAllDisplays(CaptureBackendKind::GdiFallback), region);
    }

    [[nodiscard]] virtual ImageBuffer composeSelection(
        const CaptureSnapshot& snapshot, const PixelRect& selection) const = 0;
};

}  // namespace swooframe::contracts
