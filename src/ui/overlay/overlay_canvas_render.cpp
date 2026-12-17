#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <algorithm>
#include <array>

#include <QKeyEvent>
#include <QPainter>

#include "ui/overlay/overlay_frame_painter.hpp"

namespace swooframe::ui {
namespace {

void moveAnnotation(contracts::AnnotationPrimitive& item, contracts::PixelPoint delta) {
    const auto move = [delta](auto& position) {
        position.x += delta.x;
        position.y += delta.y;
    };
    move(item.bounds);
    for (auto& point : item.points) move(point);
    if (item.curveControl) move(*item.curveControl);
    if (item.leaderTarget) move(*item.leaderTarget);
    for (auto& region : item.mosaicRegions) move(region);
}

}  // namespace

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
    // Focus changes the sampling grid. Restore it together with the tool on cancellation.
    const bool restore = editingMosaic();
    if (restore) {
        focusedId_ = beforeMosaicEdit_.focus;
        uiStyle_ = std::move(beforeMosaicEdit_.style);
    }
    dragging_ = secondaryEditing_ = continuingExistingStroke_ = false;
    activeEditId_.reset();
    eraserStroke_.reset();
    draftPoints_.clear();
    draftPreview_.reset();
    if (restore) emit styleSyncedFromFocus(uiStyle_);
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
    if (editingMosaic()) return cancelPointerInteraction();
    if (eraserStroke_) cancelPointerInteraction();
    const bool ok = engine_->undo();
    if (ok) { focusedId_.reset(); emit canvasChanged(); }
    return ok;
}

bool OverlayCanvasBridge::redo() {
    if (editingMosaic()) return cancelPointerInteraction();
    if (eraserStroke_) cancelPointerInteraction();
    const bool ok = engine_->redo();
    if (ok) { focusedId_.reset(); emit canvasChanged(); }
    return ok;
}

void OverlayCanvasBridge::clearAll() {
    if (eraserStroke_ || editingMosaic()) cancelPointerInteraction();
    engine_->clear();
    focusedId_.reset();
    emit canvasChanged();
}

bool OverlayCanvasBridge::deleteFocusedPrimitive() {
    if (!focusedId_.has_value()) return false;
    const auto id = *focusedId_;
    if (editingMosaic()) cancelPointerInteraction();
    const bool ok = engine_->removePrimitive(id, settings_.serial_auto_update_on_delete);
    focusedId_.reset();
    if (ok) emit canvasChanged();
    return ok;
}

bool OverlayCanvasBridge::adjustStyleByWheel(int delta) {
    if (delta == 0 || settings_.mark_disable_wheel_adjust || activeSlot_.isEmpty() || editingMosaic()) return false;
    const int step = (delta > 0) ? 1 : -1;
    ToolbarUiStyle next = uiStyle_;
    if (activeSlot_ == QStringLiteral("text")) {
        next.coreStyle.fontSize = std::clamp(next.coreStyle.fontSize + step * 2, 8, 144);
    } else if (activeSlot_ == QStringLiteral("eraser")) {
        next.sizeIndex = std::clamp(next.sizeIndex + step, 0, 2);
    } else if (activeSlot_ == QStringLiteral("mosaic")) {
        if (isAutoMosaicActive()) return adjustAutoMosaicStrength(delta);
        if (next.mosaicKind == contracts::AnnotationKind::SmartErase) return false;
        const bool blur = next.mosaicKind == contracts::AnnotationKind::GaussianBlur;
        next.setManualStrength(std::clamp(next.coreStyle.effectStrength + step, blur ? 3 : 2, blur ? 50 : 28));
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
    QPainter& worldPainter, const contracts::PixelRect& selection, const QImage& cleanSelectionImage,
    std::optional<contracts::PixelRect> annotationBounds, const std::function<void(QPainter&)>& repaintBase) const {
    if (!selection.isValid()) return;
    const auto origin = documentOrigin(selection);
    const auto worldBounds = annotationBounds.value_or(selection);
    const bool composed = paintMosaicPreview(worldPainter, selection, cleanSelectionImage);
    if (composed && worldBounds == selection) {
        paintDocumentWatermark(worldPainter, selection);
        return;
    }
    if (composed) {
        // Unrestricted marking can extend onto the dimmed desktop outside the crop.
        worldPainter.save();
        QRegion outside(worldBounds.x, worldBounds.y, worldBounds.width, worldBounds.height);
        outside -= QRect(selection.x, selection.y, selection.width, selection.height);
        worldPainter.setClipRegion(outside, Qt::IntersectClip);
    }
    const contracts::PixelRect viewport{worldBounds.x - origin.x, worldBounds.y - origin.y,
                                        worldBounds.width, worldBounds.height};
    const contracts::PixelPoint cropOffset{origin.x - selection.x, origin.y - selection.y};
    const contracts::PixelRect cropViewport{worldBounds.x - selection.x, worldBounds.y - selection.y,
                                            worldBounds.width, worldBounds.height};
    const auto paintItem = [&](const contracts::AnnotationPrimitive& item) {
        if (composed && (item.kind == contracts::AnnotationKind::Mosaic ||
                         item.kind == contracts::AnnotationKind::GaussianBlur ||
                         item.kind == contracts::AnnotationKind::SmartErase)) return;
        if (item.kind == contracts::AnnotationKind::EraserRectangle) {
            if (!item.visible || !item.bounds.isValid()) return;
            const auto& rect = item.bounds;
            const QRectF region(origin.x + rect.x, origin.y + rect.y, rect.width, rect.height);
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
        if (paintVectorPreview(worldPainter, item, origin, viewport)) return;
        auto shifted = std::optional<contracts::AnnotationPrimitive>{};
        if (cropOffset.x || cropOffset.y) {
            shifted = item;
            moveAnnotation(*shifted, cropOffset);
        }
        const auto& local = shifted ? *shifted : item;
        if (!paintBackdropEffectPreview(worldPainter, local, selection, cropViewport, cleanSelectionImage))
            paintAnnotationPrimitive(worldPainter, local, selection, cleanSelectionImage);
    };
    for (const auto& item : visibleAnnotations()) {
        if (item.kind == contracts::AnnotationKind::Watermark ||
            (item.kind == contracts::AnnotationKind::FeatheredText && item.id == editingTextId_)) continue;
        paintItem(draftPreview_ && draftPreview_->id == item.id ? *draftPreview_ : item);
    }
    if (draftPreview_ && !draftPreview_->id) paintItem(*draftPreview_);
    if (composed) worldPainter.restore();
    paintDocumentWatermark(worldPainter, selection);
}

void OverlayCanvasBridge::paintAnnotationGuides(
    QPainter& worldPainter, const contracts::PixelRect& selection, double handleScale) const {
    if (!selection.isValid()) return;
    const auto origin = documentOrigin(selection);
    if (isAutoMosaicActive()) autoMosaic_.paint(worldPainter, origin, selection.y - origin.y, *engine_);
    if (focusedId_.has_value() && focusedId_ != editingTextId_ && settings_.mark_secondary_editing != 2) {
        if (const auto* f = draftPreview_ && draftPreview_->id == *focusedId_
                ? &*draftPreview_ : engine_->findById(*focusedId_);
            f && f->kind != contracts::AnnotationKind::Arrow && f->kind != contracts::AnnotationKind::EraserRectangle) {
            const QRectF wr(origin.x + f->bounds.x, origin.y + f->bounds.y, f->bounds.width, f->bounds.height);
            paintSelectionFrame(worldPainter, wr, 1.5, 1.0, 1, QColor{QLatin1StringView(kToolbarAccentBlueHex)}, true, true);
        }
    }
    paintArrowCurveHandle(worldPainter, origin);
    paintGeometryCornerHandles(worldPainter, origin, handleScale);
    paintEraserGuides(worldPainter, origin);
    if (!draftPreview_ || draftPreview_->id) return;

    const auto& draft = *draftPreview_;
    const auto kind = draft.kind;
    const bool lens = kind == contracts::AnnotationKind::Spotlight || kind == contracts::AnnotationKind::MagnifierLens;
    const bool mosaicShape = (kind == contracts::AnnotationKind::Mosaic || kind == contracts::AnnotationKind::GaussianBlur ||
        kind == contracts::AnnotationKind::SmartErase) &&
        (draft.style.mosaicShape == contracts::MosaicShape::Rectangle || draft.style.mosaicShape == contracts::MosaicShape::Ellipse);
    if (!lens && !mosaicShape && kind != contracts::AnnotationKind::Polyline) return;
    worldPainter.save();
    worldPainter.translate(origin.x, origin.y);
    worldPainter.setRenderHint(QPainter::Antialiasing);
    worldPainter.setPen(QPen(QColor(QLatin1StringView(kToolbarAccentBlueHex)), std::max(1.0, handleScale), Qt::DashLine));
    if (kind == contracts::AnnotationKind::Polyline) {
        worldPainter.setBrush(Qt::white);
        const auto radius = std::max(3.5, 4.0 * handleScale);
        for (const auto& vertex : draftPoints_)
            worldPainter.drawEllipse(QPointF(vertex.x + 0.5, vertex.y + 0.5), radius, radius);
    } else {
        const auto& bounds = draft.bounds;
        const QRectF rect(bounds.x, bounds.y, bounds.width, bounds.height);
        worldPainter.setBrush(Qt::NoBrush);
        if (lens ? !draft.style.lens.rectangular : draft.style.mosaicShape == contracts::MosaicShape::Ellipse) {
            worldPainter.drawEllipse(rect);
        } else {
            const auto radius = lens ? std::clamp(draft.style.lens.cornerRadius, 0.0,
                                                 std::min(rect.width(), rect.height()) / 2) : 0.0;
            worldPainter.drawRoundedRect(rect, radius, radius);
        }
        if (lens) {
            const auto center = rect.center();
            const auto arm = std::min({6.0, rect.width() / 4, rect.height() / 4});
            if (arm >= 2) {
                worldPainter.drawLine(center - QPointF(arm, 0), center + QPointF(arm, 0));
                worldPainter.drawLine(center - QPointF(0, arm), center + QPointF(0, arm));
            }
        }
    }
    worldPainter.restore();
}

contracts::ImageBuffer OverlayCanvasBridge::rasterizeSelectionItems(
    const contracts::ImageBuffer& base, std::span<const contracts::AnnotationPrimitive> items,
    const contracts::PixelRect& selection, contracts::ImageBuffer* draftGrid) const {
    const auto origin = documentOrigin(selection);
    const contracts::PixelPoint cropOffset{origin.x - selection.x, origin.y - selection.y};
    const auto focused = [&](const auto& item) {
        return item.visible && item.kind == contracts::AnnotationKind::Mosaic &&
               !hasIndependentTiles(item) &&
               item.style.mosaicShape != contracts::MosaicShape::Inferred &&
               (item.id == 0 || item.id == focusedId_);
    };
    const bool scene = std::ranges::any_of(items, focused);
    if (!scene && !cropOffset.x && !cropOffset.y) return engine_->rasterizeItems(base, items);
    std::vector<contracts::AnnotationPrimitive> shifted(items.begin(), items.end());
    const auto render = [&](const contracts::ImageBuffer& source) {
        if (draftGrid && !shifted.empty() && shifted.back().mosaicUsesScene) {
            const auto prior = std::span(shifted).first(shifted.size() - 1);
            auto lower = prior.empty() ? source : engine_->rasterizeItems(source, prior);
            *draftGrid = engine_->prepareMosaicBackdrop(lower, shifted.back().kind, shifted.back().style.effectStrength);
            if (!draftGrid->empty()) return lower;
        }
        return engine_->rasterizeItems(source, shifted);
    };
    if (scene) {
        for (auto& item : shifted) item.mosaicUsesScene = focused(item);
        if (mosaicScene_ && selection != desktopBounds_ && desktopBounds_.intersection(selection) == selection &&
            base.width() == selection.width && base.height() == selection.height) {
            auto full = mosaicScene_();
            if (full.width() == desktopBounds_.width && full.height() == desktopBounds_.height) {
                const contracts::PixelRect area{selection.x - desktopBounds_.x, selection.y - desktopBounds_.y,
                                                selection.width, selection.height};
                // The crop may already contain an in-place translation.
                for (int y = 0; y < base.height(); ++y)
                    std::copy_n(base.rowPtr(y), base.width() * 4, full.rowPtr(y + area.y) + area.x * 4);
                for (auto& item : shifted) moveAnnotation(item, {origin.x - desktopBounds_.x, origin.y - desktopBounds_.y});
                auto rendered = render(full);
                if (draftGrid) *draftGrid = draftGrid->crop(area);
                return rendered.crop(area);
            }
        }
    }
    for (auto& item : shifted) moveAnnotation(item, cropOffset);
    return render(base);
}

contracts::ImageBuffer OverlayCanvasBridge::composeAnnotatedSelection(
    const contracts::ImageBuffer& cleanSelectionBuffer, const contracts::PixelRect& selection) const {
    if (cleanSelectionBuffer.empty() || engine_->primitives().empty()) {
        return cleanSelectionBuffer;
    }
    auto items = engine_->primitives();
    std::vector<contracts::AnnotationPrimitive> edits;
    if (editingMosaic() && draftPreview_) {
        edits.assign(items.begin(), items.end());
        for (auto& item : edits) if (item.id == activeEditId_) item = *draftPreview_;
        items = edits;
    }
    auto output = rasterizeSelectionItems(cleanSelectionBuffer, items, selection);
    if (!output.empty()) {
        QImage image(output.data(), output.width(), output.height(), output.stride(), QImage::Format_RGBA8888);
        QPainter painter(&image);
        paintDocumentWatermark(painter, {0, 0, selection.width, selection.height});
    }
    return output;
}

}  // namespace swooframe::ui
