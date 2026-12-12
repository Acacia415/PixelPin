#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <QPainter>

namespace pixelpin::ui {

using namespace contracts;

bool OverlayCanvasBridge::canEditAnnotation(const AnnotationPrimitive& item) const {
    if (item.kind == AnnotationKind::Watermark || settings_.mark_secondary_editing == 2) return false;
    if (item.kind == AnnotationKind::EraserRectangle) return settings_.eraser_re_editing;
    return settings_.mark_secondary_editing == 1 || focusedId_ == item.id ||
           (settings_.mark_secondary_editing == 4 && item.kind == AnnotationKind::FeatheredText);
}

bool OverlayCanvasBridge::editAnnotationTextAt(PixelPoint world, const PixelRect& selection, QWidget* host) {
    if (!selection.isValid() || hasInlineTextEditor() ||
        (settings_.mark_limit_to_selection && !selection.contains(world))) return false;
    const auto point = toCanvasPoint(world, selection);
    const auto open = [&](AnnotationKind kind, int tolerance) {
        const auto hit = engine_->hitTest(point, tolerance, kind);
        const auto* target = hit.hit() ? engine_->findById(hit.primitiveId) : nullptr;
        if (!target || !canEditAnnotation(*target)) return false;
        const auto anchor = target->points.empty() ? PixelPoint{target->bounds.x, target->bounds.y} : target->points.front();
        focusedId_ = target->id;
        if (kind == AnnotationKind::FeatheredText) {
            auto& style = uiStyle_.coreStyle;
            style.strokeColor = target->style.strokeColor;
            style.fontSize = target->style.fontSize;
            style.fontFamily = target->style.fontFamily;
            style.textBold = target->style.textBold;
            style.textItalic = target->style.textItalic;
            style.featheredOutline = target->style.featheredOutline;
            style.outlineColor = target->style.outlineColor;
            style.textBackground = target->style.textBackground;
            style.textBackgroundColor = target->style.textBackgroundColor;
            emit styleSyncedFromFocus(uiStyle_);
        }
        openInlineTextEditor(anchor, selection, host, target->id);
        return true;
    };
    if (!pinMarkup_ && activeSlot_ != QStringLiteral("text") && !settings_.arrow_disable_double_click_comment &&
        open(AnnotationKind::Arrow, 8)) return true;
    return open(AnnotationKind::FeatheredText, 4);
}

bool OverlayCanvasBridge::resetArrowCurveAt(PixelPoint world, const PixelRect& selection) {
    if (settings_.arrow_disable_curve_control_point || !selection.isValid() || dragging_) return false;
    const auto hit = engine_->hitTest(toCanvasPoint(world, selection), 8, AnnotationKind::Arrow);
    const auto* arrow = hit.handle == HandleRole::CurveControl ? engine_->findById(hit.primitiveId) : nullptr;
    if (!arrow || !canEditAnnotation(*arrow) || !arrow->curveControl) return false;
    auto straightened = *arrow;
    straightened.curveControl.reset();
    engine_->updatePrimitive(arrow->id, straightened);
    focusedId_ = straightened.id;
    emit canvasChanged();
    return true;
}

bool OverlayCanvasBridge::finishPolylineAt(PixelPoint world, const PixelRect& selection, bool shiftPressed) {
    if (!dragging_ || activeSlot_ != QStringLiteral("arrow") || uiStyle_.arrowKind != AnnotationKind::Polyline ||
        draftPoints_.empty()) return false;
    const auto point = snapAnnotationEnd(draftPoints_.back(), toCanvasPoint(world, selection), selection, shiftPressed);
    if (draftPoints_.back() != point) draftPoints_.push_back(point);
    return handleRightClick(selection);
}

void OverlayCanvasBridge::paintArrowCurveHandle(QPainter& painter, const PixelRect& selection) const {
    if (settings_.arrow_disable_curve_control_point ||
        (dragging_ && (!secondaryEditing_ || activeEditHandle_ != HandleRole::CurveControl))) return;
    auto paintHandle = [&](const AnnotationPrimitive* arrow) {
        if (!arrow || arrow->kind != AnnotationKind::Arrow || arrow->points.size() < 2 || !canEditAnnotation(*arrow)) return;
        const auto from = arrow->points.front(), to = arrow->points.back();
        if (from == to) return;
        const auto mid = arrow->curveControl
            ? QPointF(arrow->curveControl->x + 0.5, arrow->curveControl->y + 0.5)
            : QPointF((double(from.x) + to.x) / 2 + 0.5, (double(from.y) + to.y) / 2 + 0.5);
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(QColor(255, 255, 255, 224));
        painter.setPen(QPen(QColor(QStringLiteral("#3288ff")), 1.5));
        painter.drawEllipse(mid + QPointF(selection.x, selection.y), 6, 6);
        painter.restore();
    };
    if (focusedId_) paintHandle(draftPreview_ && draftPreview_->id == *focusedId_
                                ? &*draftPreview_ : engine_->findById(*focusedId_));
    if (!pinMarkup_ && !dragging_ && annotationHover_) {
        const auto hit = engine_->hitTest(*annotationHover_, 10, AnnotationKind::Arrow);
        if (hit.hit() && hit.primitiveId != focusedId_) paintHandle(engine_->findById(hit.primitiveId));
    }
}

}  // namespace pixelpin::ui
