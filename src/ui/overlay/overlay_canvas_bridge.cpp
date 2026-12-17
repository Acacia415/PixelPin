#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace swooframe::ui {

OverlayCanvasBridge::OverlayCanvasBridge(
    contracts::IAnnotationEngine* externalEngine,
    const contracts::SettingsData& settings,
    QObject* parent)
    : QObject(parent),
      settings_(settings) {
    setExternalEngine(externalEngine);
}

OverlayCanvasBridge::~OverlayCanvasBridge() { cancelInlineTextEditor(); }

void OverlayCanvasBridge::setExternalEngine(contracts::IAnnotationEngine* externalEngine) {
    vectorPreviews_.clear();
    eraserStroke_.reset();
    lensSamples_.clear();
    mosaicPreview_ = {};
    previewClean_ = {};
    previewCleanKey_ = 0;
    cachedWatermark_.reset();
    if (externalEngine) {
        if (externalEngine != ownedEngine_.get()) ownedEngine_.reset();
        engine_ = externalEngine;
    } else {
        if (!dynamic_cast<fakes::FakeAnnotationEngine*>(ownedEngine_.get()))
            ownedEngine_ = std::make_unique<fakes::FakeAnnotationEngine>();
        engine_ = ownedEngine_.get();
    }
}

void OverlayCanvasBridge::adoptAnnotationDocument(std::unique_ptr<contracts::IAnnotationEngine> document) {
    if (document) ownedEngine_ = std::move(document);
    setExternalEngine(ownedEngine_.get());
}

void OverlayCanvasBridge::setSettings(const contracts::SettingsData& settings) { settings_ = settings; }

void OverlayCanvasBridge::resetForSelection(const std::optional<contracts::PixelRect>& /*selection*/) {
    cancelInlineTextEditor();
    autoMosaic_.reset();
    engine_->clear();
    vectorPreviews_.clear();
    eraserStroke_.reset();
    lensSamples_.clear();
    mosaicPreview_ = {};
    previewClean_ = {};
    previewCleanKey_ = 0;
    dragging_ = secondaryEditing_ = continuingExistingStroke_ = false;
    lastSingleTapPrimitiveId_.reset();
    draftPoints_.clear();
    draftPreview_.reset();
    focusedId_.reset();
    annotationHover_.reset();
    activeEditId_.reset();
    emit canvasChanged();
}

void OverlayCanvasBridge::anchorDocumentToSelection(const contracts::PixelRect& selection) noexcept {
    // Keep undo, redo, and on-screen marks in the same desktop coordinates when the crop moves.
    if (!documentOrigin_) documentOrigin_ = contracts::PixelPoint{selection.x, selection.y};
}

contracts::PixelPoint OverlayCanvasBridge::documentOrigin(const contracts::PixelRect& selection) const noexcept {
    return documentOrigin_.value_or(contracts::PixelPoint{selection.x, selection.y});
}

contracts::PixelRect OverlayCanvasBridge::selectionInDocument(const contracts::PixelRect& selection) const noexcept {
    const auto origin = documentOrigin(selection);
    return {selection.x - origin.x, selection.y - origin.y, selection.width, selection.height};
}

contracts::PixelPoint OverlayCanvasBridge::toCanvasPoint(
    contracts::PixelPoint worldPoint, const contracts::PixelRect& selection) const noexcept {
    if (settings_.mark_limit_to_selection && selection.isValid()) {
        worldPoint.x = std::clamp(worldPoint.x, selection.x, selection.right() - 1);
        worldPoint.y = std::clamp(worldPoint.y, selection.y, selection.bottom() - 1);
    }
    const auto origin = documentOrigin(selection);
    return {worldPoint.x - origin.x, worldPoint.y - origin.y};
}

bool OverlayCanvasBridge::beginPointerInteraction(
    contracts::PixelPoint worldPoint, const contracts::PixelRect& selection,
    bool altPressed, bool shiftPressed, QWidget* overlayHost) {
    if (!selection.isValid()) return false;
    const contracts::PixelPoint canvasPt = toCanvasPoint(worldPoint, selection);
    if (lastSingleTapPrimitiveId_.has_value()
        && (std::abs(canvasPt.x - lastSingleTapCanvasPt_.x) > 4 || std::abs(canvasPt.y - lastSingleTapCanvasPt_.y) > 4)) {
        lastSingleTapPrimitiveId_.reset();
    }

    if (!textEditor_.isNull()) {
        commitInlineTextEditor(selection);
        return true;
    }

    if (!dragging_ && (!settings_.mark_limit_to_selection || selection.contains(worldPoint)) &&
        beginEraserRectangleEdit(canvasPt, altPressed)) return true;
    if (!dragging_ && isCornerHandleAt(worldPoint, selection, altPressed)) {
        beginPrimitiveDrag(*focusedRectangle(), contracts::HandleRole::CornerRadius, canvasPt);
        return true;
    }

    if (!dragging_ && !altPressed && !shiftPressed) {
        if (const auto* mask = movableMosaicAt(worldPoint, selection)) {
            beginPrimitiveDrag(*mask, contracts::HandleRole::Body, canvasPt);
            return true;
        }
    }
    const bool allowSecondary = activeSlot_.isEmpty() || (altPressed && activeSlot_ != QStringLiteral("eraser"));
    const bool allowArrowBend = activeSlot_ == QStringLiteral("arrow") && !settings_.arrow_disable_curve_control_point;
    if (allowSecondary || allowArrowBend) {
        const auto hit = engine_->hitTest(canvasPt, 8, allowSecondary ? std::nullopt
                                                                    : std::optional(contracts::AnnotationKind::Arrow));
        const bool curve = hit.handle == contracts::HandleRole::CurveControl;
        if (hit.hit() && (allowSecondary || curve)) {
            if (const auto* prim = engine_->findById(hit.primitiveId);
                prim && prim->kind != contracts::AnnotationKind::EraserRectangle && canEditAnnotation(*prim)) {
                const auto handle = curve && settings_.arrow_disable_curve_control_point
                    ? contracts::HandleRole::Body : hit.handle;
                beginPrimitiveDrag(*prim, handle, canvasPt);
                return true;
            }
        } else if (activeSlot_.isEmpty()) {
            focusedId_.reset();
            emit canvasChanged();
            return false;
        }
    }

    if (activeSlot_.isEmpty()) return false;
    if (settings_.mark_limit_to_selection && !selection.contains(worldPoint)) return false;
    if (isAutoMosaicActive()) {
        if (autoMosaic_.toggle(canvasPt, uiStyle_.autoMosaic, *engine_)) emit canvasChanged();
        return true;
    }
    if (activeSlot_ == QStringLiteral("text")) {
        if (uiStyle_.watermarkMode || editAnnotationTextAt(worldPoint, selection, overlayHost)) return true;
        focusedId_.reset();
        openInlineTextEditor(canvasPt, selection, overlayHost);
        return true;
    }

    focusedId_.reset();
    secondaryEditing_ = continuingExistingStroke_ = false;

    if (activeSlot_ == QStringLiteral("eraser") && !uiStyle_.eraserRectangle) {
        const auto items = engine_->primitives();
        eraserStroke_.emplace();
        eraserStroke_->initial.assign(items.begin(), items.end());
        eraserStroke_->working = engine_->eraseAt(items, canvasPt, eraserRadius(), settings_.serial_auto_update_on_delete);
        dragging_ = true;
        emit canvasChanged();
        return true;
    }

    const contracts::AnnotationKind kind = uiStyle_.activeKindForSlot(activeSlot_);
    if (kind == contracts::AnnotationKind::SerialNumber) {
        contracts::AnnotationPrimitive prim;
        prim.kind = contracts::AnnotationKind::SerialNumber;
        prim.style = uiStyle_.coreStyle;
        prim.serialNumber = takeSerialNumber();
        prim.style.serialTextSizeLevel = settings_.serial_text_size_level;
        prim.style.serialArrowSizeLevel = settings_.serial_arrow_size_level;
        prim.style.filled = false;
        const QColor foreground(QString::fromStdString(settings_.serial_outline_color));
        prim.style.serialCustomForeground = settings_.serial_outline_color_mode == "color" && foreground.isValid();
        if (prim.style.serialCustomForeground)
            prim.style.outlineColor = {uint8_t(foreground.red()), uint8_t(foreground.green()),
                                      uint8_t(foreground.blue()), uint8_t(foreground.alpha())};
        const auto radius = std::array{11, 14, 18}[std::clamp(uiStyle_.sizeIndex, 0, 2)];
        prim.points = {canvasPt};
        prim.bounds = contracts::PixelRect{canvasPt.x - radius, canvasPt.y - radius, radius * 2, radius * 2};
        draftPreview_ = std::move(prim);
        startCanvasPt_ = canvasPt;
        lastSingleTapPrimitiveId_.reset();
        dragging_ = true;
        emit canvasChanged();
        return true;
    }

    if (kind == contracts::AnnotationKind::Polyline && !draftPoints_.empty()) {
        const auto vertex = snapAnnotationEnd(draftPoints_.back(), canvasPt, selection, shiftPressed);
        if (draftPoints_.back() != vertex) draftPoints_.push_back(vertex);
        draftPreview_ = buildDraftPrimitive(vertex, selection, false, false);
        dragging_ = true;
        emit canvasChanged();
        return true;
    }

    if (const auto contId = probeStrokeOrEdgeContinuation(canvasPt, kind, selection); contId.has_value()) {
        if (const auto* prev = engine_->findById(*contId)) {
            continuingExistingStroke_ = dragging_ = true;
            activeEditId_ = *contId;
            editOriginalPrimitive_ = *prev;
            draftPoints_ = prev->points;
            strokeLinePrefix_.reset();
            pinStrokeEnd_.reset();
            addStrokePoint(canvasPt, selection, shiftPressed);
            contracts::AnnotationPrimitive updated = *prev;
            updated.points = strokePoints();
            updated.bounds = boundsOfPoints(updated.points);
            engine_->updatePrimitive(*contId, updated);
            emit canvasChanged();
            return true;
        }
    }

    startCanvasPt_ = canvasPt;
    draftPoints_ = {canvasPt};
    pinStrokeEnd_.reset();
    strokeLinePrefix_ = !pinMarkup_ && activeSlot_ == QStringLiteral("pencil") && strokeUsesLine(shiftPressed)
        ? std::optional<std::size_t>(1) : std::nullopt;
    draftPreview_ = buildDraftPrimitive(canvasPt, selection, shiftPressed, altPressed);
    dragging_ = true;
    emit canvasChanged();
    return true;
}

void OverlayCanvasBridge::updatePointerInteraction(
    contracts::PixelPoint worldPoint, const contracts::PixelRect& selection, bool shiftPressed, bool altPressed) {
    if (!dragging_ || !selection.isValid()) return;
    const contracts::PixelPoint canvasPt = toCanvasPoint(worldPoint, selection);
    if (eraserStroke_) {
        eraserStroke_->working = engine_->eraseAt(eraserStroke_->working, canvasPt, eraserRadius(),
                                                  settings_.serial_auto_update_on_delete);
        emit canvasChanged();
        return;
    }
    if (std::abs(canvasPt.x - startCanvasPt_.x) > 3 || std::abs(canvasPt.y - startCanvasPt_.y) > 3) {
        lastSingleTapPrimitiveId_.reset();
    }

    if (secondaryEditing_ && activeEditId_.has_value()) {
        if (editingMosaic()) {
            updateMosaicEdit(canvasPt, selection);
            emit canvasChanged();
            return;
        }
        if (editOriginalPrimitive_.kind == contracts::AnnotationKind::EraserRectangle) {
            updateEraserRectangleEdit(canvasPt, selection);
            emit canvasChanged();
            return;
        }
        const int32_t dx = canvasPt.x - startCanvasPt_.x;
        const int32_t dy = canvasPt.y - startCanvasPt_.y;
        contracts::AnnotationPrimitive updated = editOriginalPrimitive_;
        if (activeEditHandle_ == contracts::HandleRole::CurveControl ||
            activeEditHandle_ == contracts::HandleRole::CornerRadius) {
            if (dx || dy) {
                if (activeEditHandle_ == contracts::HandleRole::CurveControl) updated.curveControl = canvasPt;
                else {
                    const auto& r = updated.bounds;
                    const auto radius = std::max(0, std::min({
                        canvasPt.x - r.x, r.right() - canvasPt.x, canvasPt.y - r.y, r.bottom() - canvasPt.y}));
                    if (updated.kind == contracts::AnnotationKind::Rectangle) updated.style.cornerRadius = radius;
                    else updated.style.lens.cornerRadius = radius;
                }
            }
            draftPreview_ = updated;
            emit canvasChanged();
            return;
        }
        if (activeEditHandle_ == contracts::HandleRole::TopLeft) {
            updated.bounds = contracts::PixelRect::fromDrag(
                {editOriginalPrimitive_.bounds.x + dx, editOriginalPrimitive_.bounds.y + dy},
                {editOriginalPrimitive_.bounds.right() - 1, editOriginalPrimitive_.bounds.bottom() - 1});
        } else if (activeEditHandle_ == contracts::HandleRole::BottomRight) {
            updated.bounds = contracts::PixelRect::fromDrag(
                {editOriginalPrimitive_.bounds.x, editOriginalPrimitive_.bounds.y},
                {editOriginalPrimitive_.bounds.right() - 1 + dx, editOriginalPrimitive_.bounds.bottom() - 1 + dy});
        } else {
            updated.bounds.x += dx;
            updated.bounds.y += dy;
            for (auto& pt : updated.points) { pt.x += dx; pt.y += dy; }
        }
        engine_->updatePrimitive(*activeEditId_, updated);
        emit canvasChanged();
        return;
    }

    if (continuingExistingStroke_ && activeEditId_.has_value()) {
        addStrokePoint(canvasPt, selection, shiftPressed);
        contracts::AnnotationPrimitive updated = editOriginalPrimitive_;
        updated.points = strokePoints();
        updated.bounds = boundsOfPoints(updated.points);
        engine_->updatePrimitive(*activeEditId_, updated);
        emit canvasChanged();
        return;
    }

    if (draftPreview_ && draftPreview_->kind == contracts::AnnotationKind::SerialNumber) {
        if (std::hypot(canvasPt.x - startCanvasPt_.x, canvasPt.y - startCanvasPt_.y) >= 6.0) {
            draftPreview_->leaderTarget = canvasPt;
        } else {
            draftPreview_->leaderTarget.reset();
        }
        emit canvasChanged();
        return;
    }

    const auto kind = uiStyle_.activeKindForSlot(activeSlot_);
    if (kind == contracts::AnnotationKind::Brush || kind == contracts::AnnotationKind::Highlighter)
        addStrokePoint(canvasPt, selection, shiftPressed);
    else if (usesMosaicBrush() && draftPoints_.back() != canvasPt) draftPoints_.push_back(canvasPt);
    draftPreview_ = buildDraftPrimitive(canvasPt, selection, shiftPressed, altPressed);
    emit canvasChanged();
}

bool OverlayCanvasBridge::endPointerInteraction(
    contracts::PixelPoint worldPoint, const contracts::PixelRect& selection, bool shiftPressed, bool altPressed) {
    if (!dragging_) return false;
    const contracts::PixelPoint canvasPt = toCanvasPoint(worldPoint, selection);

    if (eraserStroke_) {
        auto stroke = std::move(*eraserStroke_);
        eraserStroke_.reset();
        dragging_ = false;
        auto cleaned = engine_->eraseAt(stroke.working, canvasPt, eraserRadius(), settings_.serial_auto_update_on_delete);
        engine_->commitErase(stroke.initial, std::move(cleaned));
        emit canvasChanged();
        return true;
    }

    if (draftPreview_ && draftPreview_->kind == contracts::AnnotationKind::SerialNumber) {
        updatePointerInteraction(worldPoint, selection, shiftPressed, altPressed);
        auto serial = std::move(*draftPreview_);
        draftPreview_.reset();
        dragging_ = false;
        const auto id = engine_->addPrimitive(serial);
        if (id && !serial.leaderTarget) {
            lastSingleTapPrimitiveId_ = id;
            lastSingleTapCanvasPt_ = startCanvasPt_;
        }
        emit canvasChanged();
        return id != 0;
    }

    if (secondaryEditing_ || continuingExistingStroke_) {
        updatePointerInteraction(worldPoint, selection, shiftPressed, altPressed);
        if (draftPreview_ && activeEditId_) {
            engine_->updatePrimitive(*activeEditId_, *draftPreview_);
            if (draftPreview_->kind == contracts::AnnotationKind::EraserRectangle &&
                draftPreview_->style.cornerRadius != editOriginalPrimitive_.style.cornerRadius)
                rememberEraserRadius(draftPreview_->style.cornerRadius);
            if (activeEditHandle_ == contracts::HandleRole::CornerRadius &&
                draftPreview_->style.lens.cornerRadius != editOriginalPrimitive_.style.lens.cornerRadius) {
                const auto old = uiStyle_;
                uiStyle_.coreStyle.lens.cornerRadius = draftPreview_->style.lens.cornerRadius;
                saveMarkStyle(old, uiStyle_);
            }
            draftPreview_.reset();
        }
        dragging_ = secondaryEditing_ = continuingExistingStroke_ = false;
        activeEditId_.reset();
        draftPoints_.clear();
        emit canvasChanged();
        return true;
    }

    const auto kind = uiStyle_.activeKindForSlot(activeSlot_);
    if (kind == contracts::AnnotationKind::Polyline) {
        draftPreview_ = buildDraftPrimitive(canvasPt, selection, shiftPressed, altPressed);
        emit canvasChanged();
        return true;
    }

    if (kind == contracts::AnnotationKind::Brush || kind == contracts::AnnotationKind::Highlighter)
        addStrokePoint(canvasPt, selection, shiftPressed);
    else if (usesMosaicBrush() && draftPoints_.back() != canvasPt) draftPoints_.push_back(canvasPt);
    const contracts::AnnotationPrimitive finalPrim = buildDraftPrimitive(canvasPt, selection, shiftPressed, altPressed);
    dragging_ = false;
    draftPreview_.reset();
    draftPoints_.clear();

    const bool isTinyDot = (finalPrim.bounds.width <= 3 && finalPrim.bounds.height <= 3 && finalPrim.points.size() <= 2);
    if (kind == contracts::AnnotationKind::Brush || kind == contracts::AnnotationKind::Highlighter || usesMosaicBrush() || !isTinyDot) {
        const uint64_t addedId = engine_->addPrimitive(finalPrim);
        if (kind != contracts::AnnotationKind::EraserRectangle || canEditAnnotation(finalPrim)) focusedId_ = addedId;
        annotationHover_ = canvasPt;
        if (isTinyDot && !usesMosaicBrush()) {
            lastSingleTapPrimitiveId_ = addedId;
            lastSingleTapCanvasPt_ = canvasPt;
        } else {
            lastSingleTapPrimitiveId_.reset();
        }
    }
    emit canvasChanged();
    return true;
}

}  // namespace swooframe::ui
