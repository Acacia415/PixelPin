#include "ui/overlay/overlay_canvas_bridge.hpp"
#include "ui/overlay/selection_rect_controller.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace swooframe::ui {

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

contracts::PixelRect OverlayCanvasBridge::localAnnotationBounds(const contracts::PixelRect& selection) const noexcept {
    if (settings_.mark_limit_to_selection || !desktopBounds_.isValid()) return selectionInDocument(selection);
    const auto origin = documentOrigin(selection);
    return {desktopBounds_.x - origin.x, desktopBounds_.y - origin.y, desktopBounds_.width, desktopBounds_.height};
}

contracts::PixelPoint OverlayCanvasBridge::snapAnnotationEnd(
    contracts::PixelPoint start, contracts::PixelPoint end, const contracts::PixelRect& selection, bool shiftPressed) const noexcept {
    if (!shiftPressed || start == end) return end;
    const auto bounds = localAnnotationBounds(selection);
    const auto dx = double(end.x) - start.x;
    const auto dy = double(end.y) - start.y;
    constexpr auto step = std::numbers::pi / 4;
    const auto heading = std::round(std::atan2(dy, dx) / step) * step;
    const auto length = std::hypot(dx, dy);
    return {std::clamp(start.x + qRound(std::cos(heading) * length), bounds.x, bounds.right() - 1),
            std::clamp(start.y + qRound(std::sin(heading) * length), bounds.y, bounds.bottom() - 1)};
}

contracts::AnnotationPrimitive OverlayCanvasBridge::buildDraftPrimitive(
    contracts::PixelPoint currentCanvasPt, const contracts::PixelRect& selection, bool shiftPressed, bool altPressed) const {
    contracts::AnnotationPrimitive p;
    p.kind = uiStyle_.activeKindForSlot(activeSlot_);
    p.style = uiStyle_.styleFor(p.kind);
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
            const auto from = p.points.empty() ? startCanvasPt_ : p.points.back();
            const auto to = snapAnnotationEnd(from, currentCanvasPt, selection, shiftPressed);
            if (p.points.empty() || p.points.back() != to) p.points.push_back(to);
        } else {
            p.style.strokeWidth = pencilWidth();
            p.style.smoothBrush = p.kind == contracts::AnnotationKind::Brush && settings_.pencil_smooth_handwriting;
        }
        p.bounds = boundsOfPoints(p.points);
        return p;
    }

    if (p.kind == contracts::AnnotationKind::Line || p.kind == contracts::AnnotationKind::Arrow) {
        const auto end = snapAnnotationEnd(startCanvasPt_, currentCanvasPt, selection, shiftPressed);
        p.points = {startCanvasPt_, end};
        p.bounds = boundsOfPoints(p.points);
    } else if (pinMarkup_ && shiftPressed) {
        const int dx = currentCanvasPt.x - startCanvasPt_.x;
        const int dy = currentCanvasPt.y - startCanvasPt_.y;
        const auto side = std::max(std::abs(dx), std::abs(dy));
        const contracts::PixelPoint end{startCanvasPt_.x + (dx < 0 ? -side : side),
                                        startCanvasPt_.y + (dy < 0 ? -side : side)};
        p.bounds = computeDragRect(startCanvasPt_, end, localAnnotationBounds(selection));
    } else {
        const auto ratio = shiftPressed ? std::optional(1.0) : std::nullopt;
        p.bounds = computeDragRect(startCanvasPt_, currentCanvasPt, localAnnotationBounds(selection),
                                   ratio, altPressed && !pinMarkup_);
    }
    return p;
}

}  // namespace swooframe::ui
