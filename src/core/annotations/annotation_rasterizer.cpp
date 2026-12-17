#include "annotation_internal.hpp"

#include <QPainter>

namespace swooframe::core::annotations {
namespace {

void drawVectorAnnotation(QPainter& painter, const AnnotationPrimitive& item, const QRect& canvas) {
    painter.setRenderHint(QPainter::Antialiasing);
    if (brushKind(item.kind)) drawBrush(painter, item);
    else if (item.kind == AnnotationKind::FeatheredText) drawText(painter, item, canvas);
    else drawGeometry(painter, item);
}

QRectF vectorPaintBounds(const AnnotationPrimitive& item) {
    const auto pad = penWidth(item) * 2 + 2;
    if (brushKind(item.kind))
        return brushPath(item).boundingRect().adjusted(-pad, -pad, pad, pad);
    if (item.kind == AnnotationKind::FeatheredText) {
        const auto margin = std::max(8.0, item.style.fontSize * 0.35);
        return textBounds(item).adjusted(-margin, -margin, margin, margin);
    }
    if (pathKind(item.kind)) {
        const auto path = linePath(item);
        auto bounds = path.boundingRect().adjusted(-pad, -pad, pad, pad);
        if (item.kind == AnnotationKind::Arrow) {
            bounds = bounds.united(arrowHead(path, penWidth(item)).boundingRect());
            const auto comment = arrowCommentBounds(item);
            if (comment.isValid()) bounds = bounds.united(comment.adjusted(-4, -4, 4, 4));
        }
        return bounds.adjusted(-2, -2, 2, 2);
    }
    auto bounds = box(item.bounds).adjusted(-pad, -pad, pad, pad);
    if (item.kind == AnnotationKind::SerialNumber)
        bounds = bounds.united(serialLeader(item).boundingRect()).adjusted(-2, -2, 2, 2);
    return bounds;
}

}  // namespace

ImageBuffer render(std::span<const AnnotationPrimitive> items, const ImageBuffer& base) {
    auto out = base;
    if (out.empty()) return out;
    const QImage clean(base.data(), base.width(), base.height(), base.stride(), QImage::Format_RGBA8888);
    QImage canvas(out.data(), out.width(), out.height(), out.stride(), QImage::Format_RGBA8888);
    for (const auto& item : items) {
        if (!item.visible || item.kind == AnnotationKind::Watermark) continue;
        if (item.kind == AnnotationKind::EraserRectangle) {
            QPainter eraser(&canvas);
            eraser.setRenderHint(QPainter::Antialiasing);
            eraser.setClipPath(boxPath(item));
            eraser.setCompositionMode(QPainter::CompositionMode_Source);
            eraser.drawImage(QPoint(0, 0), clean);
            continue;
        }
        if (effectKind(item.kind)) {
            drawEffect(canvas, clean, item);
            continue;
        }
        QPainter painter(&canvas);
        drawVectorAnnotation(painter, item, canvas.rect());
    }
    return out;
}

std::optional<AnnotationLayer> renderOverlay(const AnnotationPrimitive& item, PixelRect viewport) {
    if (effectKind(item.kind) || item.kind == AnnotationKind::Watermark || item.kind == AnnotationKind::EraserRectangle)
        return std::nullopt;
    if (!viewport.isValid() || !item.visible) return AnnotationLayer{};
    const auto area = vectorPaintBounds(item).intersected(box(viewport)).toAlignedRect();
    if (area.isEmpty()) return AnnotationLayer{};
    AnnotationLayer layer{{area.x(), area.y(), area.width(), area.height()}, ImageBuffer(area.width(), area.height())};
    QImage image(layer.pixels.data(), area.width(), area.height(), layer.pixels.stride(), QImage::Format_RGBA8888);
    QPainter painter(&image);
    painter.translate(-area.topLeft());
    drawVectorAnnotation(painter, item, area);
    painter.end();
    return layer;
}

}  // namespace swooframe::core::annotations
