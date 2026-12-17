#include "overlay_canvas_bridge.hpp"

#include <algorithm>

#include <QPainter>

namespace swooframe::ui {

bool OverlayCanvasBridge::syncWatermarkDocument(bool ensure) {
    const auto items = engine_->primitives();
    const auto old = std::ranges::find(items, contracts::AnnotationKind::Watermark, &contracts::AnnotationPrimitive::kind);
    const bool hadWatermark = old != items.end();
    if (uiStyle_.watermark.text.trimmed().isEmpty())
        return hadWatermark && engine_->removePrimitive(old->id);
    if (!ensure && !hadWatermark) return false;

    const auto timestamp = hadWatermark ? old->watermark.createdAtEpochMs : QDateTime::currentMSecsSinceEpoch();
    auto item = makeWatermarkAnnotation(uiStyle_.watermark, timestamp);
    if (hadWatermark) {
        item.id = old->id;
        return *old != item && engine_->updatePrimitive(old->id, item);
    }
    return engine_->addPrimitive(item) != 0;
}

void OverlayCanvasBridge::ensureWatermark() {
    if (syncWatermarkDocument(true)) emit canvasChanged();
}

void OverlayCanvasBridge::paintDocumentWatermark(QPainter& painter, const contracts::PixelRect& selection) const {
    const auto items = engine_->primitives();
    const auto found = std::ranges::find(items, contracts::AnnotationKind::Watermark, &contracts::AnnotationPrimitive::kind);
    if (found == items.end() || !found->visible) return;
    if (!cachedWatermark_ || *cachedWatermark_ != *found) {
        cachedWatermark_ = *found;
        watermarkStamp_ = WatermarkStamp::fromAnnotation(*found);
    }
    watermarkStamp_.paint(painter, QRectF(selection.x, selection.y, selection.width, selection.height));
}

}  // namespace swooframe::ui
