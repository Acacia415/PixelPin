#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <algorithm>
#include <functional>

#include <QFont>
#include <QKeyEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <utility>

#include "ui/overlay/overlay_frame_painter.hpp"
#include "ui/overlay/overlay_screen_widget.hpp"

namespace pixelpin::ui {

namespace {

class AnnotationTextEdit final : public QPlainTextEdit {
public:
    AnnotationTextEdit(QWidget* parent, std::function<void(bool)> finish)
        : QPlainTextEdit(parent), finish_(std::move(finish)) {}

protected:
    void keyPressEvent(QKeyEvent* event) override {
        const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
        if (event->key() == Qt::Key_Escape || (enter && !event->modifiers().testFlag(Qt::ShiftModifier))) {
            event->accept();
            finish_(enter);
        } else QPlainTextEdit::keyPressEvent(event);
    }

private:
    std::function<void(bool)> finish_;
};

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
    dragging_ = secondaryEditing_ = continuingExistingStroke_ = false;
    activeEditId_.reset();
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

void OverlayCanvasBridge::openInlineTextEditor(
    contracts::PixelPoint canvasPt, const contracts::PixelRect& selection, QWidget* overlayHost,
    std::optional<uint64_t> editing) {
    cancelInlineTextEditor();
    textCanvasAnchor_ = canvasPt;
    editingTextId_ = editing;
    const QPointer<OverlayCanvasBridge> canvas(this);
    auto* ed = new AnnotationTextEdit(overlayHost, [canvas, selection](bool save) {
        if (!canvas) return;
        if (save) canvas->commitInlineTextEditor(selection);
        else { canvas->cancelInlineTextEditor(); emit canvas->canvasChanged(); }
    });
    if (editing)
        if (const auto* item = engine_->findById(*editing)) ed->setPlainText(QString::fromStdString(item->text));
    ed->setObjectName(QStringLiteral("inlineAnnotationTextEditor"));
    QFont f(QString::fromStdString(uiStyle_.coreStyle.fontFamily));
    f.setPixelSize(std::max(10, uiStyle_.coreStyle.fontSize));
    ed->setFont(f);
    ed->setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background: rgba(255,255,255,215); color: %1; border: 1px dashed #1677ff; border-radius: 4px; padding: 2px; }")
                          .arg(uiStyle_.qStrokeColor().name()));
    if (overlayHost) {
        int lx = selection.x + canvasPt.x;
        int ly = selection.y + canvasPt.y;
        if (const auto* screenWin = qobject_cast<const OverlayScreenWidget*>(overlayHost)) {
            const auto loc = screenWin->displayGeometry().physicalToLocal({lx, ly});
            lx = static_cast<int>(std::lround(loc.x));
            ly = static_cast<int>(std::lround(loc.y));
        }
        ed->setGeometry(lx, ly, 180, 44);
        ed->show();
        ed->setFocus();
    }
    textEditor_ = ed;
    emit canvasChanged();
}

bool OverlayCanvasBridge::commitInlineTextEditor(const contracts::PixelRect& /*selection*/) {
    if (textEditor_.isNull()) return false;
    const QString text = textEditor_->toPlainText().trimmed();
    QPlainTextEdit* ed = textEditor_.data();
    textEditor_.clear();
    ed->hide();
    ed->deleteLater();
    if (auto target = std::exchange(editingTextId_, std::nullopt)) {
        if (const auto* existing = engine_->findById(*target)) {
            auto updated = *existing;
            updated.text = text.toStdString();
            if (text.isEmpty() && updated.kind == contracts::AnnotationKind::FeatheredText) {
                engine_->removePrimitive(*target);
                focusedId_.reset();
            } else {
                engine_->updatePrimitive(*target, updated);
            }
        }
        emit canvasChanged();
        return true;
    }
    if (text.isEmpty()) { emit canvasChanged(); return false; }

    contracts::AnnotationPrimitive prim;
    prim.kind = contracts::AnnotationKind::FeatheredText;
    prim.style = uiStyle_.coreStyle;
    prim.text = text.toStdString();
    const int32_t estW = std::max<int32_t>(40, static_cast<int32_t>(text.size()) * uiStyle_.coreStyle.fontSize);
    const int32_t estH = std::max<int32_t>(24, uiStyle_.coreStyle.fontSize + 10);
    prim.bounds = contracts::PixelRect{textCanvasAnchor_.x, textCanvasAnchor_.y, estW, estH};
    focusedId_ = engine_->addPrimitive(prim);
    emit canvasChanged();
    return true;
}

void OverlayCanvasBridge::cancelInlineTextEditor() {
    editingTextId_.reset();
    if (!textEditor_.isNull()) {
        QPlainTextEdit* ed = textEditor_.data();
        textEditor_.clear();
        ed->hide();
        ed->deleteLater();
    }
}

bool OverlayCanvasBridge::undo() {
    const bool ok = engine_->undo();
    if (ok) { focusedId_.reset(); emit canvasChanged(); }
    return ok;
}

bool OverlayCanvasBridge::redo() {
    const bool ok = engine_->redo();
    if (ok) { focusedId_.reset(); emit canvasChanged(); }
    return ok;
}

void OverlayCanvasBridge::clearAll() {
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
        next.coreStyle.fontSize = std::clamp(next.coreStyle.fontSize + step * 2, 8, 96);
    } else if (activeSlot_ == QStringLiteral("mosaic")) {
        next.coreStyle.effectStrength = std::clamp(next.coreStyle.effectStrength + step * 2, 4, 40);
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
    std::optional<contracts::PixelRect> annotationBounds) const {
    if (!selection.isValid()) return;
    std::erase_if(erasePreviews_, [this](const auto& preview) {
        const auto id = preview.item.id;
        return id != 0 && !engine_->findById(id);
    });
    const auto worldBounds = annotationBounds.value_or(selection);
    const contracts::PixelRect viewport{worldBounds.x - selection.x, worldBounds.y - selection.y,
                                        worldBounds.width, worldBounds.height};
    const auto paintItem = [&](const contracts::AnnotationPrimitive& item) {
        if (!paintVectorPreview(worldPainter, item, selection, viewport) &&
            !paintSmartErasePreview(worldPainter, item, selection, cleanSelectionImage))
            paintAnnotationPrimitive(worldPainter, item, selection, cleanSelectionImage);
    };
    for (const auto& item : engine_->primitives()) {
        if (item.kind == contracts::AnnotationKind::Watermark ||
            (item.kind == contracts::AnnotationKind::FeatheredText && item.id == editingTextId_) ||
            (draftPreview_ && draftPreview_->id == item.id)) continue;
        paintItem(item);
    }
    if (draftPreview_) paintItem(*draftPreview_);
    paintDocumentWatermark(worldPainter, selection);
    if (isAutoMosaicActive()) autoMosaic_.paint(worldPainter, selection, *engine_);
    if (focusedId_.has_value() && focusedId_ != editingTextId_ && settings_.mark_secondary_editing != 2) {
        if (const auto* f = engine_->findById(*focusedId_); f && f->kind != contracts::AnnotationKind::Arrow) {
            const QRectF wr(selection.x + f->bounds.x, selection.y + f->bounds.y, f->bounds.width, f->bounds.height);
            paintSelectionFrame(worldPainter, wr, 1.5, 1.0, 1, QColor{QLatin1StringView(kToolbarAccentBlueHex)}, true, true);
        }
    }
    paintArrowCurveHandle(worldPainter, selection);
    paintGeometryCornerHandles(worldPainter, selection, handleScale);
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
