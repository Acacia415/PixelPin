#include "capture_internal.hpp"

#include <chrono>
#include <limits>
#include <mutex>

#include <QOperatingSystemVersion>

#include "swooframe/contracts/core_factories.hpp"

namespace swooframe::core {
namespace {

using namespace capture;

bool safeBounds(const PixelRect& rect) {
    return rect.isValid() && static_cast<int64_t>(rect.x) + rect.width <= std::numeric_limits<int32_t>::max() &&
           static_cast<int64_t>(rect.y) + rect.height <= std::numeric_limits<int32_t>::max();
}

class CaptureBackend final : public ICaptureBackend {
public:
    std::vector<DisplayGeometry> enumerateDisplays() const override {
        std::vector<DisplayGeometry> displays;
        for (auto& display : displayTopology()) displays.push_back(std::move(display.geometry));
        return displays;
    }

    CaptureSnapshot captureAllDisplays(CaptureBackendKind preferred, HdrToneMapFilter filter) override {
        return captureDisplays(preferred, filter, {});
    }

    ImageBuffer captureRegion(const PixelRect& region) override {
        if (!safeBounds(region) || int64_t(region.width) * region.height > maxPixels) return {};
#ifdef _WIN32
        auto image = captureGdiRegion(region);
        if (!image.empty()) return image;
#endif
        return composeSelection(captureDisplays(CaptureBackendKind::GdiFallback, HdrToneMapFilter::Raw, region), region);
    }

private:
    static constexpr int64_t maxPixels = 200000000;

    CaptureSnapshot captureDisplays(CaptureBackendKind preferred, HdrToneMapFilter filter, const PixelRect& region) {
        const std::scoped_lock lock(mutex_);
        CaptureSnapshot result;
        const auto topology = displayTopology();
        std::vector<PixelRect> bounds;
        const auto system = QOperatingSystemVersion::current();
        const int build = system.type() == QOperatingSystemVersion::Windows ? system.microVersion() : 0;
        duplicator_.retainDisplays(topology, preferred, build);
        for (const auto& display : topology) {
            if (region.isValid() && !region.intersection(display.geometry.physical)) continue;
            bounds.push_back(display.geometry.physical);
            ScreenFrame frame;
            frame.display = display.geometry;
            if (shouldUseDxgi(preferred, build, display.wideColor)) {
                frame.image = duplicator_.capture(display, filter, frame.wasHdrToneMapped);
                frame.usedBackend = CaptureBackendKind::DxgiDuplication;
            }
            if (frame.image.empty()) {
                frame.image = captureGdi(display);
                frame.usedBackend = CaptureBackendKind::GdiFallback;
                frame.wasHdrToneMapped = false;
            }
            if (frame.image.empty() || frame.image.width() != frame.display.physical.width ||
                frame.image.height() != frame.display.physical.height) return {};
            result.frames.push_back(std::move(frame));
        }
        if (!region.isValid() && !sameLayout(topology, displayLayout())) return {};
        result.virtualBounds = PixelRect::unionOf(bounds).value_or(PixelRect{});
        result.timestampMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::system_clock::now().time_since_epoch()).count();
        return result;
    }

public:
    ImageBuffer composeSelection(const CaptureSnapshot& snapshot, const PixelRect& selection) const override {
        if (snapshot.empty() || !safeBounds(selection) ||
            static_cast<int64_t>(selection.width) * selection.height > maxPixels) return {};

        ImageBuffer canvas(selection.width, selection.height);
        for (const auto& frame : snapshot.frames) {
            auto available = frame.display.physical;
            available.width = std::min(available.width, frame.image.width());
            available.height = std::min(available.height, frame.image.height());
            if (!safeBounds(available)) continue;
            const auto overlap = selection.intersection(available);
            if (!overlap) continue;
            const auto fromX = static_cast<std::size_t>(overlap->x - available.x) * 4;
            const auto toX = static_cast<std::size_t>(overlap->x - selection.x) * 4;
            const auto bytes = static_cast<std::size_t>(overlap->width) * 4;
            for (int y = overlap->y; y < overlap->bottom(); ++y) {
                std::memcpy(canvas.rowPtr(y - selection.y) + toX, frame.image.rowPtr(y - available.y) + fromX, bytes);
            }
        }
        return canvas;
    }

private:
    std::mutex mutex_;
    DesktopDuplicator duplicator_;
};

}  // namespace

std::unique_ptr<contracts::ICaptureBackend> createCaptureBackend() {
    return std::make_unique<CaptureBackend>();
}

}  // namespace swooframe::core
