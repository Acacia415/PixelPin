#include "ui/overlay/overlay_canvas_bridge.hpp"

#include <algorithm>
#include <iterator>

#include <QPainter>

namespace pixelpin::ui {
namespace {

using namespace contracts;

void dimOutsideAperture(QPainter& painter, const AnnotationPrimitive& item, const PixelRect& selection) {
    const QRectF area(selection.x, selection.y, selection.width, selection.height);
    const QRectF target(selection.x + item.bounds.x, selection.y + item.bounds.y, item.bounds.width, item.bounds.height);
    const auto radius = std::clamp(item.style.lens.cornerRadius, 0.0, std::min(target.width(), target.height()) / 2);
    QPainterPath shade;
    shade.setFillRule(Qt::OddEvenFill);
    shade.addRect(area);
    if (!item.style.lens.rectangular) shade.addEllipse(target);
    else if (radius > 0) shade.addRoundedRect(target, radius, radius);
    else shade.addRect(target);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setClipRect(area, Qt::IntersectClip);
    painter.fillPath(shade, QColor(0, 0, 0, 128));
    painter.restore();
}

}  // namespace

bool OverlayCanvasBridge::paintBackdropEffectPreview(
    QPainter& painter, const AnnotationPrimitive& item, const PixelRect& selection,
    const PixelRect& viewport, const QImage& clean) const {
    const bool lens = item.style.lens.magnification > 0 &&
        (item.kind == AnnotationKind::Spotlight || item.kind == AnnotationKind::MagnifierLens);
    const bool mosaic = item.style.mosaicShape != MosaicShape::Inferred &&
        (item.kind == AnnotationKind::Mosaic || item.kind == AnnotationKind::GaussianBlur);
    if (!lens && !mosaic) return false;
    if (!item.visible || (lens && (item.bounds.width < 2 || item.bounds.height < 2))) return true;

    const ImageBuffer empty;
    const ImageBuffer* sample = &empty;
    if (!clean.isNull() && (mosaic || item.style.lens.magnification > 1.001 || item.style.lens.eraseMarks)) {
        if (previewCleanKey_ != clean.cacheKey()) {
            const auto rgba = clean.convertToFormat(QImage::Format_RGBA8888);
            previewClean_ = ImageBuffer::fromRaw(rgba.constBits(), rgba.width(), rgba.height(), rgba.bytesPerLine());
            previewCleanKey_ = clean.cacheKey();
            lensSamples_.clear();
            mosaicBackdrops_.clear();
        }
        sample = &previewClean_;
        if (mosaic) {
            const auto strength = item.style.effectStrength;
            auto backdrop = std::ranges::find_if(mosaicBackdrops_, [&](const auto& cached) {
                return cached.kind == item.kind && cached.strength == strength;
            });
            if (backdrop == mosaicBackdrops_.end()) {
                if (mosaicBackdrops_.size() >= 2) mosaicBackdrops_.erase(mosaicBackdrops_.begin());
                mosaicBackdrops_.push_back({item.kind, strength, engine_->prepareMosaicBackdrop(previewClean_, item.kind, strength)});
                backdrop = std::prev(mosaicBackdrops_.end());
            }
            sample = &backdrop->pixels;
        } else if (!item.style.lens.eraseMarks) {
            const auto items = visibleAnnotations();
            const auto until = std::ranges::find(items, item.id, &AnnotationPrimitive::id);
            const auto before = items.first(static_cast<std::size_t>(until - items.begin()));
            if (!before.empty()) {
                auto cached = std::ranges::find(lensSamples_, item.id, &LensSample::beforeId);
                if (cached != lensSamples_.end() && !std::ranges::equal(cached->prior, before))
                    cached = lensSamples_.erase(cached);
                if (cached == lensSamples_.end() || cached->beforeId != item.id) {
                    if (lensSamples_.size() >= 2) lensSamples_.erase(lensSamples_.begin());
                    lensSamples_.push_back({item.id, {before.begin(), before.end()},
                                            rasterizeSelectionItems(previewClean_, before, selection)});
                    cached = std::prev(lensSamples_.end());
                }
                sample = &cached->pixels;
            }
        }
    }
    const auto layer = engine_->rasterizeBackdropEffect(item, *sample, viewport);
    if (!layer) return false;
    // The surrounding shade uses a path and the raster stays confined to the lens.
    if (item.kind == AnnotationKind::Spotlight) dimOutsideAperture(painter, item, selection);
    const auto& pixels = layer->pixels;
    if (!pixels.empty()) {
        const QImage image(pixels.data(), pixels.width(), pixels.height(), pixels.stride(), QImage::Format_RGBA8888);
        painter.drawImage(QPoint(selection.x + layer->bounds.x, selection.y + layer->bounds.y), image);
    }
    return true;
}

}  // namespace pixelpin::ui
