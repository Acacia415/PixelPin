#include "annotation_internal.hpp"

#include <array>

#include <QPainter>

namespace swooframe::core::annotations {
namespace {

QPainterPath makeAperture(const AnnotationLensStyle& style, const QRectF& rect, double radius) {
    QPainterPath path;
    if (!style.rectangular) path.addEllipse(rect);
    else if (radius > 0) path.addRoundedRect(rect, radius, radius);
    else path.addRect(rect);
    return path;
}

double lensRadius(const AnnotationPrimitive& item) {
    return std::clamp(item.style.lens.cornerRadius, 0.0, std::min(item.bounds.width, item.bounds.height) / 2.0);
}

QRectF sampleRect(const AnnotationPrimitive& item, const QSize& dimensions) {
    if (dimensions.isEmpty() || (item.style.lens.magnification <= 1.001 && !item.style.lens.eraseMarks)) return {};
    const auto target = box(item.bounds);
    const auto zoom = std::clamp(item.style.lens.magnification, 1.0, 4.0);
    const auto w = std::min<double>(dimensions.width(), std::max(1.0, target.width() / zoom));
    const auto h = std::min<double>(dimensions.height(), std::max(1.0, target.height() / zoom));
    return {std::clamp(target.center().x() - w / 2, 0.0, dimensions.width() - w),
            std::clamp(target.center().y() - h / 2, 0.0, dimensions.height() - h), w, h};
}

void paintLens(QPainter& painter, const AnnotationPrimitive& item,
               const QImage& sample, const QRectF& source, const QRectF& dimArea) {
    const auto target = box(item.bounds);
    const auto radius = lensRadius(item);
    const auto aperture = makeAperture(item.style.lens, target, radius);
    painter.setRenderHint(QPainter::Antialiasing);
    if (!dimArea.isEmpty() && item.kind == AnnotationKind::Spotlight) {
        QPainterPath shade;
        shade.setFillRule(Qt::OddEvenFill);
        shade.addRect(dimArea);
        shade.addPath(aperture);
        painter.save();
        painter.setClipRect(dimArea, Qt::IntersectClip);
        painter.fillPath(shade, QColor(0, 0, 0, 128));
        painter.restore();
    }
    if (item.style.lens.shadow) {
        QPainterPath outside;
        outside.setFillRule(Qt::OddEvenFill);
        outside.addRect(target.adjusted(-32, -32, 32, 32));
        outside.addPath(aperture);
        painter.save();
        painter.setClipPath(outside, Qt::IntersectClip);
        for (const auto [spread, alpha] : std::array<std::pair<double, int>, 3>{{{6, 22}, {3.5, 40}, {1.5, 64}}}) {
            const auto shadow = target.adjusted(-spread, 1 - spread, spread, spread + 1.5);
            painter.fillPath(makeAperture(item.style.lens, shadow, radius > 0 ? radius + spread : 0), QColor(0, 0, 0, alpha));
        }
        painter.restore();
    }
    if (!sample.isNull() && source.isValid()) {
        painter.save();
        painter.setClipPath(aperture, Qt::IntersectClip);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
        painter.drawImage(target, sample, source);
        painter.restore();
    }
    if (item.style.strokeWidth > 0) {
        const auto inset = std::min({penWidth(item) / 2, (target.width() - 1) / 2, (target.height() - 1) / 2});
        const auto inner = target.adjusted(inset, inset, -inset, -inset);
        const auto innerRadius = std::min({radius, inner.width() / 2, inner.height() / 2});
        const auto join = item.style.lens.rectangular && radius == 0 ? Qt::MiterJoin : Qt::RoundJoin;
        painter.setPen(QPen(color(item.style.strokeColor), penWidth(item), Qt::SolidLine, Qt::SquareCap, join));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(makeAperture(item.style.lens, inner, innerRadius));
    }
}

}  // namespace

QPainterPath lensAperture(const AnnotationPrimitive& item) {
    if (item.bounds.width < 2 || item.bounds.height < 2) return {};
    return makeAperture(item.style.lens, box(item.bounds), lensRadius(item));
}

void drawConfiguredLens(QImage& canvas, const QImage& clean, const AnnotationPrimitive& item) {
    const auto& source = item.style.lens.eraseMarks ? clean : canvas;
    const auto sourceRect = sampleRect(item, source.size());
    const auto roi = sourceRect.toAlignedRect();
    const auto copy = roi.isValid() ? source.copy(roi) : QImage{};
    QPainter painter(&canvas);
    paintLens(painter, item, copy, sourceRect.translated(-roi.topLeft()), canvas.rect());
}

std::optional<AnnotationLayer> renderLensOverlay(
    const AnnotationPrimitive& item, const ImageBuffer& sample, PixelRect viewport) {
    if (item.style.lens.magnification <= 0 ||
        (item.kind != AnnotationKind::Spotlight && item.kind != AnnotationKind::MagnifierLens)) return std::nullopt;
    if (!item.visible || item.bounds.width < 2 || item.bounds.height < 2) return AnnotationLayer{};
    const auto area = box(item.bounds).adjusted(-8, -8, 8, 8).intersected(box(viewport)).toAlignedRect();
    if (area.isEmpty()) return AnnotationLayer{};
    AnnotationLayer layer{{area.x(), area.y(), area.width(), area.height()}, ImageBuffer(area.width(), area.height())};
    const QImage source(sample.data(), sample.width(), sample.height(), sample.stride(), QImage::Format_RGBA8888);
    QImage target(layer.pixels.data(), area.width(), area.height(), layer.pixels.stride(), QImage::Format_RGBA8888);
    QPainter painter(&target);
    painter.translate(-area.topLeft());
    paintLens(painter, item, source, sampleRect(item, source.size()), {});
    painter.end();
    return layer;
}

}  // namespace swooframe::core::annotations
