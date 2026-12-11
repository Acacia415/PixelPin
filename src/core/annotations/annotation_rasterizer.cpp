#include "annotation_internal.hpp"

#include <QPainter>

namespace pixelpin::core::annotations {

ImageBuffer render(std::span<const AnnotationPrimitive> items, const ImageBuffer& base) {
    auto out = base;
    if (out.empty()) return out;
    const QImage clean(base.data(), base.width(), base.height(), base.stride(), QImage::Format_RGBA8888);
    QImage canvas(out.data(), out.width(), out.height(), out.stride(), QImage::Format_RGBA8888);
    for (const auto& item : items) {
        if (!item.visible || item.kind == AnnotationKind::Watermark) continue;
        if (effectKind(item.kind)) {
            drawEffect(canvas, clean, item);
            continue;
        }
        QPainter painter(&canvas);
        painter.setRenderHint(QPainter::Antialiasing);
        if (brushKind(item.kind)) {
            drawBrush(painter, item);
        } else if (item.kind == AnnotationKind::FeatheredText) {
            drawText(painter, item, canvas.rect());
        } else {
            drawGeometry(painter, item);
        }
    }
    return out;
}

}  // namespace pixelpin::core::annotations
