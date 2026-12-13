#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <QPainter>

namespace pixelpin::ui {
namespace {

using namespace contracts;

std::array<QPointF, 4> cornerPositions(const AnnotationPrimitive& item, bool dragging) {
    const auto& r = item.bounds;
    const auto outerLimit = std::min(r.width, r.height) / 2.0;
    const auto radius = item.kind == AnnotationKind::Rectangle ? item.style.cornerRadius : item.style.lens.cornerRadius;
    const auto inset = std::clamp(radius, dragging ? 0.0 : 16.0, outerLimit);
    return {{{r.x + inset, r.y + inset}, {r.right() - inset, r.y + inset},
             {r.right() - inset, r.bottom() - inset}, {r.x + inset, r.bottom() - inset}}};
}

bool hasRoomForHandles(const PixelRect& bounds) {
    return bounds.width >= 32 && bounds.height >= 32;
}

}  // namespace

const contracts::AnnotationPrimitive* OverlayCanvasBridge::focusedRectangle() const {
    if (!focusedId_ || settings_.mark_secondary_editing == 2) return nullptr;
    const auto* item = draftPreview_ && draftPreview_->id == *focusedId_
        ? &*draftPreview_ : engine_->findById(*focusedId_);
    if (!item || !hasRoomForHandles(item->bounds)) return nullptr;
    const bool rectangularLens = (item->kind == AnnotationKind::Spotlight || item->kind == AnnotationKind::MagnifierLens)
        && item->style.lens.rectangular;
    return item->kind == AnnotationKind::Rectangle || rectangularLens ? item : nullptr;
}

void OverlayCanvasBridge::hoverAnnotationControls(PixelPoint world, const PixelRect& selection) {
    annotationHover_ = settings_.mark_limit_to_selection && !selection.contains(world)
        ? std::nullopt : std::optional(toCanvasPoint(world, selection));
}

bool OverlayCanvasBridge::isCornerHandleAt(PixelPoint world, const PixelRect& selection, bool alt) const {
    if (settings_.geometry_control_point_display == 0 ||
        (settings_.mark_limit_to_selection && !selection.contains(world))) return false;
    if (dragging_) return secondaryEditing_ && activeEditHandle_ == HandleRole::CornerRadius;
    if (!activeSlot_.isEmpty() && activeSlot_ != QStringLiteral("geometry") &&
        activeSlot_ != QStringLiteral("spotlight") && !alt) return false;
    const auto* item = focusedRectangle();
    if (!item) return false;
    const auto point = toCanvasPoint(world, selection);
    return std::ranges::any_of(cornerPositions(*item, false), [point](const QPointF& handle) {
        return std::hypot(point.x - handle.x(), point.y - handle.y()) <= 10.0;
    });
}

void OverlayCanvasBridge::beginPrimitiveDrag(
    const AnnotationPrimitive& primitive, HandleRole handle, PixelPoint point) {
    focusedId_ = activeEditId_ = primitive.id;
    activeEditHandle_ = handle;
    editOriginalPrimitive_ = primitive;
    startCanvasPt_ = point;
    secondaryEditing_ = dragging_ = true;
    if (primitive.kind == AnnotationKind::EraserRectangle) {
        uiStyle_.eraserCornerRadius = primitive.style.cornerRadius;
    } else if (handle != HandleRole::CornerRadius) {
        uiStyle_.coreStyle = primitive.style;
        if (primitive.kind == AnnotationKind::Spotlight || primitive.kind == AnnotationKind::MagnifierLens)
            uiStyle_.spotlightKind = primitive.kind;
        if (primitive.kind == AnnotationKind::Mosaic || primitive.kind == AnnotationKind::GaussianBlur ||
            primitive.kind == AnnotationKind::SmartErase) {
            uiStyle_.mosaicKind = primitive.kind;
            uiStyle_.setManualStrength(primitive.style.effectStrength);
        } else {
            uiStyle_.selectManualMosaic(uiStyle_.mosaicKind);
        }
        emit styleSyncedFromFocus(uiStyle_);
    }
    emit canvasChanged();
}

void OverlayCanvasBridge::paintGeometryCornerHandles(QPainter& painter, PixelPoint origin, double scale) const {
    const auto mode = settings_.geometry_control_point_display;
    const auto* item = focusedRectangle();
    const bool resizingCorner = dragging_ && secondaryEditing_ && activeEditHandle_ == HandleRole::CornerRadius;
    if (!item || mode == 0 || (dragging_ && !resizingCorner)) return;
    const auto& r = item->bounds;
    const QRectF bounds(r.x - 10.0, r.y - 10.0, r.width + 20.0, r.height + 20.0);
    if (mode == 2 && !pinMarkup_ && !resizingCorner &&
        (!annotationHover_ || !bounds.contains(QPointF(annotationHover_->x, annotationHover_->y)))) return;
    const QColor color(QString::fromStdString(settings_.theme_color));
    const QColor accent = color.isValid() ? color : QColor(QStringLiteral("#3388ff"));
    const auto radius = std::max(pinMarkup_ ? 3.5 : 4.0, 4.0 * scale);
    const auto innerRadius = std::max(1.1, radius * 0.25);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    for (const auto& point : cornerPositions(*item, resizingCorner)) {
        const auto center = point + QPointF(origin.x, origin.y);
        painter.setPen(QPen(accent, 1.5));
        painter.setBrush(Qt::white);
        painter.drawEllipse(center, radius, radius);
        painter.setPen(Qt::NoPen);
        painter.setBrush(accent);
        painter.drawEllipse(center, innerRadius, innerRadius);
    }
    painter.restore();
}

bool OverlayCanvasBridge::supportsElementMark() const {
    return activeSlot_ == QStringLiteral("geometry") || activeSlot_ == QStringLiteral("spotlight") ||
           (activeSlot_ == QStringLiteral("mosaic") && !isAutoMosaicActive() && !usesMosaicBrush());
}

bool OverlayCanvasBridge::addElementMark(const PixelRect& bounds, const PixelRect& selection) {
    if (bounds.width < 2 || bounds.height < 2) return false;
    AnnotationPrimitive item;
    item.kind = uiStyle_.activeKindForSlot(activeSlot_);
    item.style = uiStyle_.coreStyle;
    if (activeSlot_ == QStringLiteral("mosaic")) item.style.strokeWidth = mosaicBrushWidth();
    const auto origin = documentOrigin(selection);
    item.bounds = {bounds.x - origin.x, bounds.y - origin.y, bounds.width, bounds.height};
    const auto id = engine_->addPrimitive(item);
    if (!id) return false;
    focusedId_ = settings_.mark_secondary_editing == 2 ? std::nullopt : std::optional(id);
    emit canvasChanged();
    return true;
}

}  // namespace pixelpin::ui
