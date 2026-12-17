#include "overlay_canvas_bridge.hpp"

#include <algorithm>

namespace swooframe::ui {

void OverlayCanvasBridge::setActiveToolSlot(const QString& slotOrEmpty) { selectMarkTool(slotOrEmpty, true); }

void OverlayCanvasBridge::dismissMarkTool() { selectMarkTool({}, false); }

void OverlayCanvasBridge::selectMarkTool(const QString& slot, bool persist) {
    if (activeSlot_ == slot) return;
    if (hasInlineTextEditor()) commitInlineTextEditor({});
    focusedId_.reset();
    eraserStroke_.reset();
    activeEditId_.reset();
    secondaryEditing_ = continuingExistingStroke_ = false;
    activeSlot_ = slot;
    syncMarkStrokeColor();
    if (persist) saveMarkTool();
    autoMosaic_.hover({INT32_MIN, INT32_MIN});
    draftPoints_.clear();
    draftPreview_.reset();
    dragging_ = false;
    if (activeSlot_ == QStringLiteral("text") && uiStyle_.watermarkMode) syncWatermarkDocument(true);
    emit canvasChanged();
}

bool OverlayCanvasBridge::activateToolShortcut(std::string_view action) {
    if (dragging_) return false;
    if (action == "marks.secondary") {
        settings_.mark_secondary_editing = settings_.mark_secondary_editing == 2 ? 1 : 2;
        focusedId_.reset();
        return true;
    }
    struct Binding {
        std::string_view id;
        const char* slot;
        contracts::AnnotationKind ToolbarUiStyle::*submode = nullptr;
        contracts::AnnotationKind kind = contracts::AnnotationKind::Rectangle;
    };
    using contracts::AnnotationKind;
    static constexpr Binding bindings[] = {
        {"marks.geometry", "geometry"}, {"marks.serial", "serial"}, {"marks.text", "text"}, {"marks.watermark", "text"},
        {"marks.mosaic", "mosaic"}, {"marks.mosaic_auto", "mosaic"}, {"marks.eraser", "eraser"},
        {"marks.spotlight", "spotlight", &ToolbarUiStyle::spotlightKind, AnnotationKind::Spotlight},
        {"marks.magnifier", "spotlight", &ToolbarUiStyle::spotlightKind, AnnotationKind::MagnifierLens},
        {"marks.line", "arrow", &ToolbarUiStyle::arrowKind, AnnotationKind::Line},
        {"marks.arrow", "arrow", &ToolbarUiStyle::arrowKind, AnnotationKind::Arrow},
        {"marks.pencil", "pencil", &ToolbarUiStyle::pencilKind, AnnotationKind::Brush},
        {"marks.marker", "pencil", &ToolbarUiStyle::pencilKind, AnnotationKind::Highlighter},
    };
    const auto found = std::ranges::find(bindings, action, &Binding::id);
    if (found == std::end(bindings)) return false;
    const auto slot = QString::fromLatin1(found->slot);
    if (!parseMarkToolbarSlots(QString::fromStdString(settings_.mark_toolbar_buttons)).contains(slot)) return false;
    const auto previous = uiStyle_;
    auto next = previous;
    if (action == "marks.mosaic" && next.automaticMosaic) next.coreStyle.mosaicShape = contracts::MosaicShape::Rectangle;
    if (action == "marks.mosaic" || action == "marks.mosaic_auto")
        next.automaticMosaic = action == "marks.mosaic_auto";
    if (action == "marks.text" || action == "marks.watermark") next.watermarkMode = action == "marks.watermark";
    if (found->submode) next.*(found->submode) = found->kind;
    const bool styleChanged = uiStyle_ != next;
    uiStyle_ = next;
    saveMarkStyle(previous, uiStyle_);
    if (activeSlot_ != slot) {
        focusedId_.reset();
        setActiveToolSlot(slot);
    } else if ((action == "marks.watermark" && syncWatermarkDocument(true)) || styleChanged) {
        emit canvasChanged();
    }
    return true;
}

void OverlayCanvasBridge::setUiStyle(const ToolbarUiStyle& style) {
    const auto previousSize = uiStyle_.sizeIndex;
    // A painted stroke and a bounded shape have incompatible geometry. Starting the
    // other tool must not turn a filled rectangle into an empty stroke (or vice versa).
    if (activeSlot_ == QStringLiteral("mosaic") && usesMosaicBrush() !=
        (style.coreStyle.mosaicShape == contracts::MosaicShape::Brush)) focusedId_.reset();
    saveMarkStyle(uiStyle_, style);
    if (style.autoMosaic != uiStyle_.autoMosaic) {
        autoMosaic_.save(style.autoMosaic);
        autoMosaic_.updateStyle(style.autoMosaic, *engine_);
    }
    const bool watermarkChanged = style.watermark != uiStyle_.watermark;
    uiStyle_ = style;
    if (textEditor_) updateInlineTextAppearance();
    const bool watermarkActive = activeSlot_ == QStringLiteral("text") && style.watermarkMode;
    if (watermarkChanged && markingStore_) saveWatermarkPreferences(*markingStore_, style.watermark);
    if (watermarkChanged || watermarkActive) syncWatermarkDocument(watermarkActive);
    if (isAutoMosaicActive() || watermarkActive) focusedId_.reset();
    if (focusedId_.has_value()) {
        if (const auto* existing = engine_->findById(*focusedId_)) {
            contracts::AnnotationPrimitive updated = *existing;
            const bool manualMosaic = activeSlot_ == QStringLiteral("mosaic") && !style.automaticMosaic &&
                (existing->kind == contracts::AnnotationKind::Mosaic || existing->kind == contracts::AnnotationKind::GaussianBlur ||
                 existing->kind == contracts::AnnotationKind::SmartErase);
            if (manualMosaic) updated.kind = style.mosaicKind;
            updated.style = uiStyle_.styleFor(updated.kind);
            if (manualMosaic) {
                updated.style.smoothBrush = existing->style.smoothBrush;
                updated.style.strokeWidth = usesMosaicBrush() && uiStyle_.sizeIndex != previousSize
                    ? mosaicBrushWidth() : existing->style.strokeWidth;
            }
            if (existing->kind == contracts::AnnotationKind::FeatheredText) updated.style.filled = false;
            if (existing->kind == contracts::AnnotationKind::Rectangle)
                updated.style.cornerRadius = existing->style.cornerRadius;
            if (activeSlot_ == QStringLiteral("spotlight") &&
                (existing->kind == contracts::AnnotationKind::Spotlight || existing->kind == contracts::AnnotationKind::MagnifierLens)) {
                updated.kind = style.spotlightKind;
                updated.style.lens.cornerRadius = existing->style.lens.cornerRadius;
            }
            if (existing->kind == contracts::AnnotationKind::SerialNumber) {
                updated.style.serialTextSizeLevel = existing->style.serialTextSizeLevel;
                updated.style.serialArrowSizeLevel = existing->style.serialArrowSizeLevel;
                updated.style.serialCustomForeground = existing->style.serialCustomForeground;
                updated.style.outlineColor = existing->style.outlineColor;
                updated.style.filled = false;
            }
            engine_->updatePrimitive(*focusedId_, updated);
        }
    }
    emit canvasChanged();
}

void OverlayCanvasBridge::bindMarkingServices(contracts::IOcrEngine* ocr, contracts::ISettingsStore* store) {
    markingStore_ = store;
    uiStyle_.autoMosaic = autoMosaic_.bind(ocr, store);
    uiStyle_.watermark = loadWatermarkPreferences(store);
    uiStyle_.smartEraseAvailable = engine_->supportsSmartErase();
}

void OverlayCanvasBridge::refreshAutoMosaic(const QImage& cleanImage, const contracts::PixelRect& selection) {
    const auto bounds = selectionInDocument(selection);
    if (isAutoMosaicActive() && autoMosaic_.prepare(cleanImage, {bounds.x, bounds.y}, settings_, uiStyle_.autoMosaic, *engine_))
        emit canvasChanged();
}

bool OverlayCanvasBridge::hoverAutoMosaic(contracts::PixelPoint worldPoint, contracts::PixelRect selection) {
    if (!isAutoMosaicActive()) return false;
    const auto origin = documentOrigin(selection);
    return autoMosaic_.hover({worldPoint.x - origin.x, worldPoint.y - origin.y});
}

bool OverlayCanvasBridge::adjustAutoMosaicStrength(int delta) {
    if (!isAutoMosaicActive() || delta == 0) return false;
    if (uiStyle_.autoMosaic.kind == contracts::AnnotationKind::SmartErase) return true;
    auto next = uiStyle_;
    const int step = delta > 0 ? 1 : -1;
    auto& mosaic = next.autoMosaic;
    if (mosaic.kind == contracts::AnnotationKind::GaussianBlur) mosaic.blurStrength = std::clamp(mosaic.blurStrength + step, 3, 50);
    else mosaic.pixelateStrength = std::clamp(mosaic.pixelateStrength + step, 2, 28);
    if (next != uiStyle_) setUiStyle(next);
    return true;
}

}  // namespace swooframe::ui
