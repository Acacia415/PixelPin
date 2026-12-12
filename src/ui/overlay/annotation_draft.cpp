#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace pixelpin::ui {

bool OverlayCanvasBridge::usesMosaicBrush() const {
    return activeSlot_ == QStringLiteral("mosaic") && uiStyle_.coreStyle.mosaicShape == contracts::MosaicShape::Brush;
}

int OverlayCanvasBridge::eraserRadius() const {
    return std::array{8, 14, 22}[std::clamp(uiStyle_.sizeIndex, 0, 2)];
}

std::span<const contracts::AnnotationPrimitive> OverlayCanvasBridge::visibleAnnotations() const {
    return eraserStroke_ ? std::span<const contracts::AnnotationPrimitive>(eraserStroke_->working) : engine_->primitives();
}

int OverlayCanvasBridge::mosaicBrushWidth() const {
    return std::array{16, 26, 38}[std::clamp(uiStyle_.sizeIndex, 0, 2)];
}

contracts::PixelRect OverlayCanvasBridge::boundsOfPoints(std::span<const contracts::PixelPoint> pts) noexcept {
    if (pts.empty()) return {};
    int32_t minX = pts[0].x, maxX = pts[0].x, minY = pts[0].y, maxY = pts[0].y;
    for (const auto& p : pts) {
        minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
    }
    return contracts::PixelRect{minX, minY, (maxX - minX) + 1, (maxY - minY) + 1};
}

contracts::AnnotationPrimitive OverlayCanvasBridge::buildDraftPrimitive(
    contracts::PixelPoint currentCanvasPt, bool shiftPressed) const {
    contracts::AnnotationPrimitive p;
    p.kind = uiStyle_.activeKindForSlot(activeSlot_);
    p.style = uiStyle_.coreStyle;
    p.style.roundLineCap = settings_.broken_line_cap_style == 1;
    p.style.roundLineJoin = settings_.broken_line_join_style == 1;
    if (p.kind == contracts::AnnotationKind::EraserRectangle) p.style.cornerRadius = uiStyle_.eraserCornerRadius;

    if (activeSlot_ == QStringLiteral("mosaic")) {
        p.style.strokeWidth = mosaicBrushWidth();
        p.style.smoothBrush = false;
        if (usesMosaicBrush()) {
            p.points = draftPoints_;
            p.bounds = boundsOfPoints(p.points);
            return p;
        }
    }

    if (p.kind == contracts::AnnotationKind::Brush || p.kind == contracts::AnnotationKind::Highlighter
        || p.kind == contracts::AnnotationKind::Polyline) {
        p.points = p.kind == contracts::AnnotationKind::Polyline ? draftPoints_ : strokePoints();
        if (p.kind == contracts::AnnotationKind::Polyline) {
            if (p.points.empty() || p.points.back() != currentCanvasPt) p.points.push_back(currentCanvasPt);
        } else {
            p.style.strokeWidth = pencilWidth();
            p.style.smoothBrush = p.kind == contracts::AnnotationKind::Brush && settings_.pencil_smooth_handwriting;
        }
        p.bounds = boundsOfPoints(p.points);
        return p;
    }

    contracts::PixelPoint endPt = currentCanvasPt;
    if (shiftPressed) {
        const int32_t dx = endPt.x - startCanvasPt_.x;
        const int32_t dy = endPt.y - startCanvasPt_.y;
        if (p.kind == contracts::AnnotationKind::Line || p.kind == contracts::AnnotationKind::Arrow) {
            const auto heading = std::round(std::atan2(double(dy), double(dx)) / (std::numbers::pi / 4.0)) *
                                 (std::numbers::pi / 4.0);
            const double length = std::hypot(double(dx), double(dy));
            endPt = {startCanvasPt_.x + qRound(std::cos(heading) * length),
                     startCanvasPt_.y + qRound(std::sin(heading) * length)};
        } else {
            const int32_t side = std::max(std::abs(dx), std::abs(dy));
            endPt.x = startCanvasPt_.x + (dx >= 0 ? side : -side);
            endPt.y = startCanvasPt_.y + (dy >= 0 ? side : -side);
        }
    }
    if (activeSlot_ != QStringLiteral("mosaic")) p.points = {startCanvasPt_, endPt};
    p.bounds = contracts::PixelRect::fromDrag(startCanvasPt_, endPt);
    return p;
}

}  // namespace pixelpin::ui
