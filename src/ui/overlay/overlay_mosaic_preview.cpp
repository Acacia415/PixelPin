#include "overlay_canvas_bridge.hpp"

#include <algorithm>
#include <vector>

#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>

namespace swooframe::ui {

namespace {

QPainterPath buildManualMosaicMaskPath(const contracts::AnnotationPrimitive& item) {
    using namespace contracts;
    if (item.style.mosaicShape == MosaicShape::Ellipse) {
        QPainterPath path;
        if (item.bounds.isValid()) {
            path.addEllipse(QRectF(item.bounds.x, item.bounds.y, item.bounds.width, item.bounds.height));
        }
        return path;
    }
    if (item.style.mosaicShape == MosaicShape::Rectangle) {
        QPainterPath path;
        if (item.bounds.isValid()) {
            path.addRect(QRectF(item.bounds.x, item.bounds.y, item.bounds.width, item.bounds.height));
        }
        return path;
    }
    if (item.style.mosaicShape == MosaicShape::Brush && !item.points.empty()) {
        const auto toPt = [](const PixelPoint& pt) { return QPointF(pt.x + 0.5, pt.y + 0.5); };
        QPainterPath stroke(toPt(item.points.front()));
        if (item.points.size() < 6 || !item.style.smoothBrush) {
            for (const auto& pt : item.points) stroke.lineTo(toPt(pt));
        } else {
            std::vector<QPointF> smoothed;
            smoothed.reserve(item.points.size() + 1);
            for (const auto& pt : item.points) smoothed.push_back(toPt(pt));
            smoothed.push_back(smoothed.back());
            for (int pass = 0; pass < 3; ++pass) {
                for (std::size_t i = 1; i + 1 < smoothed.size(); ++i) {
                    smoothed[i] = (smoothed[i] + smoothed[i + 1]) * 0.5;
                }
                smoothed.pop_back();
            }
            for (std::size_t i = 1; i + 2 < smoothed.size(); ++i) {
                stroke.quadTo(smoothed[i], (smoothed[i] + smoothed[i + 1]) * 0.5);
            }
            stroke.quadTo(smoothed[smoothed.size() - 2], smoothed.back());
        }
        if (stroke.isEmpty()) stroke.lineTo(toPt(item.points.front()) + QPointF(0.01, 0.0));
        QPainterPathStroker stroker;
        stroker.setWidth(std::clamp(item.style.strokeWidth, 1, 999));
        stroker.setCapStyle(Qt::RoundCap);
        stroker.setJoinStyle(Qt::RoundJoin);
        return stroker.createStroke(stroke);
    }
    return {};
}

}  // namespace

bool OverlayCanvasBridge::paintMosaicPreview(
    QPainter& painter, const contracts::PixelRect& selection, const QImage& clean) const {
    using namespace contracts;
    const auto redaction = [](const AnnotationPrimitive& p) {
        return p.visible && (p.kind == AnnotationKind::Mosaic || p.kind == AnnotationKind::GaussianBlur ||
                             p.kind == AnnotationKind::SmartErase);
    };
    const auto visible = visibleAnnotations();
    if (clean.isNull() || (!std::ranges::any_of(visible, redaction) && !(draftPreview_ && redaction(*draftPreview_)))) {
        mosaicPreview_ = {};
        return false;
    }

    // Use the same ordered document as export, including live edits in their original Z positions.
    std::vector<AnnotationPrimitive> edits;
    std::span<const AnnotationPrimitive> items = visible;
    if (draftPreview_ || editingTextId_) {
        edits.reserve(visible.size() + 1);
        for (const auto& item : visible) {
            if (item.id == editingTextId_ && item.kind == AnnotationKind::FeatheredText) continue;
            edits.push_back(draftPreview_ && draftPreview_->id == item.id ? *draftPreview_ : item);
        }
        if (draftPreview_ && !draftPreview_->id) edits.push_back(*draftPreview_);
        items = edits;
    }
    auto& cached = mosaicPreview_;
    const auto origin = documentOrigin(selection);
    // While dragging the top mosaic only its mask moves. Cache the lower stack and the
    // scene-aligned grid independently of that mask, never across different lower layers.
    const bool moving = draftPreview_ && !items.empty() && items.back().id == draftPreview_->id &&
        items.back().kind == AnnotationKind::Mosaic && items.back().style.mosaicShape != MosaicShape::Inferred;
    const bool tiles = moving && hasIndependentTiles(items.back());
    const int strength = moving && !tiles ? items.back().style.effectStrength : 0;
    const auto keyItems = moving ? items.first(items.size() - 1) : items;
    if (cached.sourceKey != clean.cacheKey() || cached.selection != selection || cached.origin != origin ||
        cached.scene != desktopBounds_ || cached.focus != focusedId_ || cached.draftStrength != strength ||
        !std::ranges::equal(cached.items, keyItems)) {
        const auto rgba = clean.convertToFormat(QImage::Format_RGBA8888);
        const auto base = ImageBuffer::fromRaw(rgba.constBits(), rgba.width(), rgba.height(), rgba.bytesPerLine());
        ImageBuffer grid;
        // Independent tiles are painted over the lower layers without requesting a scene sample.
        auto pixels = tiles ? rasterizeSelectionItems(base, keyItems, selection)
                            : rasterizeSelectionItems(base, items, selection, moving ? &grid : nullptr);
        if (pixels.empty()) return false;
        cached = {clean.cacheKey(), selection, desktopBounds_, origin, focusedId_,
                  {keyItems.begin(), keyItems.end()}, std::move(pixels), grid.empty() ? 0 : strength, std::move(grid)};
    }
    const auto& image = cached.pixels;
    QImage view(image.data(), image.width(), image.height(), image.stride(), QImage::Format_RGBA8888);
    painter.save();
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    if (moving && !tiles && !cached.draftGrid.empty()) {
        const auto viewport = selectionInDocument(selection);
        auto mask = *draftPreview_;
        mask.bounds.x -= viewport.x;
        mask.bounds.y -= viewport.y;
        for (auto& point : mask.points) {
            point.x -= viewport.x;
            point.y -= viewport.y;
        }
        const QPainterPath path = buildManualMosaicMaskPath(mask);
        const QRect area = path.boundingRect()
            .intersected(QRectF(0, 0, selection.width, selection.height))
            .toAlignedRect();
        const QImage grid(cached.draftGrid.data(), cached.draftGrid.width(), cached.draftGrid.height(),
                          cached.draftGrid.stride(), QImage::Format_RGBA8888);
        if (!area.isEmpty() && !grid.isNull()) {
            // Match drawPixelGrid's single-pass antialiased fillPath directly onto opaque RGBA8888
            // so curved ellipse/brush edges avoid transparent unpremultiplied double-blend rounding.
            if (painter.transform().isScaling()) {
                QImage composed = view.copy();
                QPainter cp(&composed);
                cp.setRenderHint(QPainter::Antialiasing);
                cp.fillPath(path, QBrush(grid));
                cp.end();
                painter.drawImage(QPoint(selection.x, selection.y), composed);
            } else {
                painter.drawImage(QPoint(selection.x, selection.y), view);
                QImage patch = view.copy(area);
                QPainter pp(&patch);
                pp.setRenderHint(QPainter::Antialiasing);
                pp.translate(-area.topLeft());
                pp.fillPath(path, QBrush(grid));
                pp.end();
                painter.drawImage(QPoint(selection.x + area.x(), selection.y + area.y()), patch);
            }
        } else {
            painter.drawImage(QPoint(selection.x, selection.y), view);
        }
        painter.restore();
        return true;
    }
    painter.drawImage(QPoint(selection.x, selection.y), view);
    if (moving && (tiles || !cached.draftGrid.empty())) {
        const auto viewport = selectionInDocument(selection);
        auto mask = *draftPreview_;
        mask.bounds.x -= viewport.x;
        mask.bounds.y -= viewport.y;
        for (auto& point : mask.points) {
            point.x -= viewport.x;
            point.y -= viewport.y;
        }
        const auto layer = engine_->rasterizeBackdropEffect(mask, cached.draftGrid, {0, 0, selection.width, selection.height});
        if (layer && !layer->pixels.empty()) {
            const auto& p = layer->pixels;
            const QImage overlay(p.data(), p.width(), p.height(), p.stride(), QImage::Format_RGBA8888);
            painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
            painter.drawImage(QPoint(selection.x + layer->bounds.x, selection.y + layer->bounds.y), overlay);
        }
    }
    painter.restore();
    return true;
}

}  // namespace swooframe::ui
