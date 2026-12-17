#pragma once

#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "swooframe/contracts/i_capture_backend.hpp"

namespace swooframe::fakes {

// Deterministic multi-monitor checkerboard capture fake supporting negative coords & mixed DPI.
class FakeCaptureBackend final : public contracts::ICaptureBackend {
public:
    FakeCaptureBackend() {
        displays_.push_back(contracts::DisplayGeometry{
            "\\\\.\\DISPLAY1", "Primary FHD", {0, 0, 640, 360}, {0, 0, 640, 360}, 1.0, true, false, 80.0f});
        displays_.push_back(contracts::DisplayGeometry{
            "\\\\.\\DISPLAY2", "Left HiDPI", {-400, 0, 400, 300}, {-320, 0, 320, 240}, 1.25, false, false, 80.0f});
    }

    void setDisplays(std::vector<contracts::DisplayGeometry> displays) {
        displays_ = std::move(displays);
    }

    [[nodiscard]] std::vector<contracts::DisplayGeometry> enumerateDisplays() const override {
        return displays_;
    }

    [[nodiscard]] contracts::CaptureSnapshot captureAllDisplays(
        contracts::CaptureBackendKind preferred = contracts::CaptureBackendKind::Auto,
        contracts::HdrToneMapFilter hdrFilter = contracts::HdrToneMapFilter::AcesFilmic) override {
        contracts::CaptureSnapshot snap;
        std::vector<contracts::PixelRect> rects;
        for (std::size_t i = 0; i < displays_.size(); ++i) {
            const auto& disp = displays_[i];
            rects.push_back(disp.physical);
            contracts::ImageBuffer img(disp.physical.width, disp.physical.height);
            for (int32_t y = 0; y < img.height(); ++y) {
                uint8_t* row = img.rowPtr(y);
                for (int32_t x = 0; x < img.width(); ++x) {
                    const bool checker = (((x / 16) + (y / 16)) % 2) == 0;
                    const uint8_t base = checker ? 48 : 96;
                    row[x * 4 + 0] = static_cast<uint8_t>(base + (i == 0 ? 40 : 10));
                    row[x * 4 + 1] = static_cast<uint8_t>(base + (x % 64));
                    row[x * 4 + 2] = static_cast<uint8_t>(base + (y % 64));
                    row[x * 4 + 3] = 255;
                }
            }
            snap.frames.push_back(contracts::ScreenFrame{
                disp,
                std::move(img),
                preferred == contracts::CaptureBackendKind::Auto
                    ? contracts::CaptureBackendKind::DxgiDuplication
                    : preferred,
                disp.isHdrActive && hdrFilter != contracts::HdrToneMapFilter::Raw});
        }
        if (const auto u = contracts::PixelRect::unionOf(rects); u.has_value()) {
            snap.virtualBounds = *u;
        }
        snap.timestampMs = ++captureCounter_ * 16;
        return snap;
    }

    [[nodiscard]] contracts::ImageBuffer composeSelection(
        const contracts::CaptureSnapshot& snapshot,
        const contracts::PixelRect& selection) const override {
        if (snapshot.empty() || !selection.isValid()) {
            return {};
        }
        contracts::ImageBuffer canvas(selection.width, selection.height);
        canvas.fillRgba(0, 0, 0, 255);
        for (const auto& frame : snapshot.frames) {
            const auto overlap = selection.intersection(frame.display.physical);
            if (!overlap.has_value() || frame.image.empty()) {
                continue;
            }
            const int32_t srcStartX = overlap->x - frame.display.physical.x;
            const int32_t srcStartY = overlap->y - frame.display.physical.y;
            const int32_t dstStartX = overlap->x - selection.x;
            const int32_t dstStartY = overlap->y - selection.y;
            const std::size_t copyBytes = static_cast<std::size_t>(overlap->width) * 4;
            for (int32_t row = 0; row < overlap->height; ++row) {
                std::memcpy(
                    canvas.rowPtr(dstStartY + row) + static_cast<std::size_t>(dstStartX) * 4,
                    frame.image.rowPtr(srcStartY + row) + static_cast<std::size_t>(srcStartX) * 4,
                    copyBytes);
            }
        }
        return canvas;
    }

private:
    std::vector<contracts::DisplayGeometry> displays_;
    int64_t captureCounter_ = 0;
};

}  // namespace swooframe::fakes
