#include "overlay_canvas_bridge.hpp"

#include <algorithm>

#include <QPainter>
#include <QPainterPathStroker>

namespace pixelpin::ui {
namespace {

QPainterPath clippingPath(const contracts::AnnotationPrimitive& item) {
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    if (!item.mosaicRegions.empty()) {
        for (const auto& rect : item.mosaicRegions)
            path.addRect(QRectF(rect.x - 1.0, rect.y - 1.0, rect.width + 2.0, rect.height + 2.0));
    } else if (!item.points.empty()) {
        const auto first = item.points.front();
        const qreal width = std::max(1, item.style.strokeWidth);
        if (item.points.size() == 1) {
            path.addEllipse(QPointF(first.x + 0.5, first.y + 0.5), width / 2, width / 2);
        } else {
            path.moveTo(first.x + 0.5, first.y + 0.5);
            for (std::size_t i = 1; i < item.points.size(); ++i)
                path.lineTo(item.points[i].x + 0.5, item.points[i].y + 0.5);
            QPainterPathStroker stroke;
            stroke.setWidth(width);
            stroke.setCapStyle(Qt::RoundCap);
            stroke.setJoinStyle(Qt::RoundJoin);
            return stroke.createStroke(path);
        }
    } else {
        const QRectF box(item.bounds.x, item.bounds.y, item.bounds.width, item.bounds.height);
        if (item.style.mosaicShape == contracts::MosaicShape::Ellipse) path.addEllipse(box);
        else path.addRect(box);
    }
    return path;
}

}  // namespace

bool OverlayCanvasBridge::paintSmartErasePreview(QPainter& painter, const contracts::AnnotationPrimitive& item,
                                                  const contracts::PixelRect& selection, const QImage& clean) const {
    if (item.kind != contracts::AnnotationKind::SmartErase || !engine_->supportsSmartErase() || clean.isNull()) return false;
    if (!item.visible) return true;
    if (erasePreviewKey_ != clean.cacheKey()) {
        erasePreviewKey_ = clean.cacheKey();
        erasePreviews_.clear();
    }
    auto cached = std::ranges::find_if(erasePreviews_, [&](const auto& entry) { return entry.item.id == item.id; });
    if (cached == erasePreviews_.end() || cached->item != item) {
        const auto clip = clippingPath(item);
        const auto area = clip.boundingRect().toAlignedRect().intersected(clean.rect());
        if (area.isEmpty()) return true;
        const auto image = clean.convertToFormat(QImage::Format_RGBA8888);
        const auto source = contracts::ImageBuffer::fromRaw(image.constBits(), image.width(), image.height(), image.bytesPerLine());
        const auto result = engine_->rasterizePrimitive(source, item);
        if (result.empty()) return false;
        const QImage view(result.data(), result.width(), result.height(), result.stride(), QImage::Format_RGBA8888);
        ErasePreview preview{item, view.copy(area), area.topLeft(), clip};
        if (cached == erasePreviews_.end()) {
            erasePreviews_.push_back(std::move(preview));
            cached = erasePreviews_.end() - 1;
        } else {
            *cached = std::move(preview);
        }
    }
    painter.save();
    painter.translate(selection.x, selection.y);
    painter.setClipPath(cached->clip, Qt::IntersectClip);
    painter.drawImage(cached->offset, cached->pixels);
    painter.restore();
    return true;
}

}  // namespace pixelpin::ui
