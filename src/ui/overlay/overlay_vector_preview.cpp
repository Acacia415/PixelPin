#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <QPainter>

namespace pixelpin::ui {

bool OverlayCanvasBridge::paintVectorPreview(
    QPainter& painter, const contracts::AnnotationPrimitive& item,
    const contracts::PixelRect& selection, const contracts::PixelRect& viewport) const {
    const auto paintLayer = [&](const contracts::AnnotationLayer& layer) {
        const auto& pixels = layer.pixels;
        if (pixels.empty()) return;
        const QImage image(pixels.data(), pixels.width(), pixels.height(), pixels.stride(), QImage::Format_RGBA8888);
        const QPoint origin(selection.x + layer.bounds.x, selection.y + layer.bounds.y);
        const bool multiply = item.kind == contracts::AnnotationKind::Highlighter;
        painter.save();
        if (multiply) painter.setCompositionMode(QPainter::CompositionMode_Multiply);
        painter.drawImage(origin, image);
        painter.restore();
    };
    if (const auto* saved = vectorPreviews_.object(item.id); saved && saved->viewport == viewport && saved->item == item) {
        paintLayer(saved->layer);
        return true;
    }
    auto layer = engine_->rasterizeOverlay(item, viewport);
    if (!layer) return false;
    paintLayer(*layer);
    const auto bytes = std::max<std::size_t>(1, layer->pixels.byteCount());
    if (item.id && bytes <= std::size_t(vectorPreviews_.maxCost()))
        vectorPreviews_.insert(item.id, new VectorPreview{item, viewport, std::move(*layer)}, qsizetype(bytes));
    return true;
}

}  // namespace pixelpin::ui
