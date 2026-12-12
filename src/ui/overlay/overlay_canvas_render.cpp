#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <algorithm>
#include <array>

#include <QKeyEvent>
#include <QPainter>

#include "ui/overlay/overlay_frame_painter.hpp"

namespace pixelpin::ui {

bool OverlayCanvasBridge::handleRightClick(const contracts::PixelRect& /*selection*/) {
    if (dragging_ && uiStyle_.activeKindForSlot(activeSlot_) == contracts::AnnotationKind::Polyline && draftPoints_.size() >= 2) {
        contracts::AnnotationPrimitive poly;
        poly.kind = contracts::AnnotationKind::Polyline;
        poly.style = uiStyle_.coreStyle;
        poly.style.roundLineCap = settings_.broken_line_cap_style == 1;
        poly.style.roundLineJoin = settings_.broken_line_join_style == 1;
        poly.points = draftPoints_;
        int32_t minX = poly.points[0].x, maxX = poly.points[0].x, minY = poly.points[0].y, maxY = poly.points[0].y;
        for (const auto& p : poly.points) {
            minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
        }
        poly.bounds = contracts::PixelRect{minX, minY, (maxX - minX) + 1, (maxY - minY) + 1};
        focusedId_ = engine_->addPrimitive(poly);
        dragging_ = false;
        draftPoints_.clear();
        draftPreview_.reset();
        emit canvasChanged();
        return true;
    }
    return cancelPointerInteraction();
}

bool OverlayCanvasBridge::cancelPointerInteraction() {
    if (!dragging_) return false;
    dragging_ = secondaryEditing_ = continuingExistingStroke_ = false;
    activeEditId_.reset();
    eraserStroke_.reset();
    draftPoints_.clear();
    draftPreview_.reset();
    emit canvasChanged();
    return true;
}

bool OverlayCanvasBridge::prepareForDoubleClickCommit() {
    cancelInlineTextEditor();
    if (dragging_) {
        dragging_ = secondaryEditing_ = continuingExistingStroke_ = false;
        activeEditId_.reset();
        eraserStroke_.reset();
        draftPoints_.clear();
        draftPreview_.reset();
    }
    if (!lastSingleTapPrimitiveId_.has_value()) return false;
    const uint64_t targetId = *lastSingleTapPrimitiveId_;
    lastSingleTapPrimitiveId_.reset();
    bool stripped = engine_->discardTransientSinglePointStroke(3);
    if (!stripped) {
        if (const auto* p = engine_->findById(targetId);
            p && p->kind == contracts::AnnotationKind::SerialNumber && !p->leaderTarget.has_value()) {
            stripped = engine_->removePrimitive(targetId);
        }
    }
    if (stripped) {
        focusedId_.reset();
        emit canvasChanged();
    }
    return stripped;
}

bool OverlayCanvasBridge::undo() {
    if (eraserStroke_) cancelPointerInteraction();
    const bool ok = engine_->undo();
    if (ok) { focusedId_.reset(); emit canvasChanged(); }
    return ok;
}

bool OverlayCanvasBridge::redo() {
    if (eraserStroke_) cancelPointerInteraction();
    const bool ok = engine_->redo();
    if (ok) { focusedId_.reset(); emit canvasChanged(); }
    return ok;
}

void OverlayCanvasBridge::clearAll() {
    if (eraserStroke_) cancelPointerInteraction();
    engine_->clear();
    focusedId_.reset();
    emit canvasChanged();
}

bool OverlayCanvasBridge::deleteFocusedPrimitive() {
    if (!focusedId_.has_value()) return false;
    const bool ok = engine_->removePrimitive(*focusedId_, settings_.serial_auto_update_on_delete);
    focusedId_.reset();
    if (ok) emit canvasChanged();
    return ok;
}

bool OverlayCanvasBridge::adjustStyleByWheel(int delta) {
    if (delta == 0 || settings_.mark_disable_wheel_adjust || activeSlot_.isEmpty()) return false;
    const int step = (delta > 0) ? 1 : -1;
    ToolbarUiStyle next = uiStyle_;
    if (activeSlot_ == QStringLiteral("text")) {
        next.coreStyle.fontSize = std::clamp(next.coreStyle.fontSize + step * 2, 8, 144);
    } else if (activeSlot_ == QStringLiteral("eraser")) {
        next.sizeIndex = std::clamp(next.sizeIndex + step, 0, 2);
    } else if (activeSlot_ == QStringLiteral("mosaic")) {
        next.sizeIndex = std::clamp(next.sizeIndex + step, 0, 2);
        next.coreStyle.effectStrength = std::array{8, 14, 22}[next.sizeIndex];
    } else {
        if (activeSlot_ == QStringLiteral("pencil") && uiStyle_.pencilKind == contracts::AnnotationKind::Highlighter) {
            if ((step < 0 && pencilWidth() == 1) || (step > 0 && pencilWidth() == 999)) return false;
            next.coreStyle.strokeWidth += step;
        } else {
            const int maxWidth = std::max(1, settings_.max_pencil_width);
            next.coreStyle.strokeWidth = std::clamp(next.coreStyle.strokeWidth + step, 1, maxWidth);
        }
        if (activeSlot_ != QStringLiteral("pencil"))
            next.sizeIndex = (next.coreStyle.strokeWidth <= 2) ? 0 : ((next.coreStyle.strokeWidth <= 5) ? 1 : 2);
    }
    if (next == uiStyle_) return false;
    setUiStyle(next);
    emit styleSyncedFromFocus(uiStyle_);
    return true;
}

bool OverlayCanvasBridge::handleKeyPress(QKeyEvent* event, const std::optional<contracts::PixelRect>& selection) {
    if (!event) return false;
    if (!textEditor_.isNull()) {
        if (event->key() == Qt::Key_Escape) { cancelInlineTextEditor(); return true; }
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            && !event->modifiers().testFlag(Qt::ShiftModifier) && selection.has_value()) {
            commitInlineTextEditor(*selection);
            return true;
        }
        return false;
    }
    if (event->modifiers().testFlag(Qt::ControlModifier) && event->key() == Qt::Key_Z) {
        return event->modifiers().testFlag(Qt::ShiftModifier) ? redo() : undo();
    }
    if (event->modifiers().testFlag(Qt::ControlModifier) && event->key() == Qt::Key_Y) return redo();
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) return deleteFocusedPrimitive();
    return false;
}

void OverlayCanvasBridge::paintAnnotations(
    QPainter& worldPainter, const contracts::PixelRect& selection, const QImage& cleanSelectionImage, double handleScale,
    std::optional<contracts::PixelRect> annotationBounds, const std::function<void(QPainter&)>& repaintBase) const {
    if (!selection.isValid()) return;
    std::erase_if(erasePreviews_, [this](const auto& preview) {
        const auto id = preview.item.id;
        return id != 0 && !engine_->findById(id);
    });
    const auto worldBounds = annotationBounds.value_or(selection);
    const contracts::PixelRect viewport{worldBounds.x - selection.x, worldBounds.y - selection.y,
                                        worldBounds.width, worldBounds.height};
    const auto paintItem = [&](const contracts::AnnotationPrimitive& item) {
        if (item.kind == contracts::AnnotationKind::EraserRectangle) {
            if (!item.visible || !item.bounds.isValid()) return;
            const auto& rect = item.bounds;
            const QRectF region(selection.x + rect.x, selection.y + rect.y, rect.width, rect.height);
            const auto radius = std::clamp<double>(item.style.cornerRadius, 0.0, std::min(rect.width, rect.height) / 2.0);
            QPainterPath mask;
            mask.addRoundedRect(region, radius, radius);
            worldPainter.save();
            worldPainter.setRenderHint(QPainter::Antialiasing);
            worldPainter.setClipPath(mask, Qt::IntersectClip);
            worldPainter.setCompositionMode(QPainter::CompositionMode_Source);
            if (repaintBase) repaintBase(worldPainter);
            else if (!cleanSelectionImage.isNull()) worldPainter.drawImage(QPoint(selection.x, selection.y), cleanSelectionImage);
            worldPainter.restore();
            return;
        }
        if (!paintVectorPreview(worldPainter, item, selection, viewport) &&
            !paintBackdropEffectPreview(worldPainter, item, selection, viewport, cleanSelectionImage) &&
            !paintSmartErasePreview(worldPainter, item, selection, cleanSelectionImage))
            paintAnnotationPrimitive(worldPainter, item, selection, cleanSelectionImage);
    };
    for (const auto& item : visibleAnnotations()) {
        if (item.kind == contracts::AnnotationKind::Watermark ||
            (item.kind == contracts::AnnotationKind::FeatheredText && item.id == editingTextId_)) continue;
        paintItem(draftPreview_ && draftPreview_->id == item.id ? *draftPreview_ : item);
    }
    if (draftPreview_ && !draftPreview_->id) paintItem(*draftPreview_);
    paintDocumentWatermark(worldPainter, selection);
    if (isAutoMosaicActive()) autoMosaic_.paint(worldPainter, selection, *engine_);
    if (focusedId_.has_value() && focusedId_ != editingTextId_ && settings_.mark_secondary_editing != 2) {
        if (const auto* f = engine_->findById(*focusedId_);
            f && f->kind != contracts::AnnotationKind::Arrow && f->kind != contracts::AnnotationKind::EraserRectangle) {
            const QRectF wr(selection.x + f->bounds.x, selection.y + f->bounds.y, f->bounds.width, f->bounds.height);
            paintSelectionFrame(worldPainter, wr, 1.5, 1.0, 1, QColor{QLatin1StringView(kToolbarAccentBlueHex)}, true, true);
        }
    }
    paintArrowCurveHandle(worldPainter, selection);
    paintGeometryCornerHandles(worldPainter, selection, handleScale);
    paintEraserGuides(worldPainter, selection);
}

contracts::ImageBuffer OverlayCanvasBridge::composeAnnotatedSelection(
    const contracts::ImageBuffer& cleanSelectionBuffer, const contracts::PixelRect& selection) const {
    if (cleanSelectionBuffer.empty() || engine_->primitives().empty()) {
        return cleanSelectionBuffer;
    }
    auto output = engine_->rasterize(cleanSelectionBuffer);
    if (!output.empty()) {
        QImage image(output.data(), output.width(), output.height(), output.stride(), QImage::Format_RGBA8888);
        QPainter painter(&image);
        paintDocumentWatermark(painter, {0, 0, selection.width, selection.height});
    }
    return output;
}

}  // namespace pixelpin::ui
