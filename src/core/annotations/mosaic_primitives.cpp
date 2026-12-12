#include "annotation_internal.hpp"

#include <QPainter>

namespace pixelpin::core::annotations {
namespace {

void paintMosaic(QPainter& painter, const QPainterPath& path, const QImage& filtered, bool blur) {
    if (filtered.isNull()) return;
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, blur);
    painter.setClipPath(path, Qt::IntersectClip);
    painter.drawImage(QPoint(0, 0), filtered);
}

}  // namespace

QImage prepareMosaicImage(const QImage& source, AnnotationKind kind, int32_t strength) {
    if (source.isNull()) return {};
    const auto input = source.convertToFormat(QImage::Format_RGBA8888);
    const int block = std::clamp(strength, 2, 256);
    if (kind == AnnotationKind::GaussianBlur) {
        const auto factor = std::max(2.0, block * 0.75);
        const QSize lower(std::max(1, qRound(input.width() / factor)), std::max(1, qRound(input.height() / factor)));
        const QSize middle(std::max(1, qRound((input.width() + lower.width()) * 0.5)),
                           std::max(1, qRound((input.height() + lower.height()) * 0.5)));
        return input.scaled(lower, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
            .scaled(middle, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
            .scaled(input.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGBA8888);
    }
    const QSize lower(std::max(1, (input.width() + block - 1) / block), std::max(1, (input.height() + block - 1) / block));
    return input.scaled(lower, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
        .scaled(input.size(), Qt::IgnoreAspectRatio, Qt::FastTransformation).convertToFormat(QImage::Format_RGBA8888);
}

void drawConfiguredMosaic(QImage& canvas, const QImage& clean, const AnnotationPrimitive& item, const QPainterPath& path) {
    const auto filtered = prepareMosaicImage(clean, item.kind, item.style.effectStrength);
    QPainter painter(&canvas);
    paintMosaic(painter, path, filtered, item.kind == AnnotationKind::GaussianBlur);
}

std::optional<AnnotationLayer> renderMosaicOverlay(
    const AnnotationPrimitive& item, const ImageBuffer& filtered, PixelRect viewport) {
    if (item.style.mosaicShape == MosaicShape::Inferred ||
        (item.kind != AnnotationKind::Mosaic && item.kind != AnnotationKind::GaussianBlur)) return std::nullopt;
    if (!item.visible || filtered.empty()) return AnnotationLayer{};
    const auto path = effectPath(item);
    const auto area = path.boundingRect().intersected(box(viewport))
        .intersected(QRectF(0, 0, filtered.width(), filtered.height())).toAlignedRect();
    if (area.isEmpty()) return AnnotationLayer{};
    AnnotationLayer layer{{area.x(), area.y(), area.width(), area.height()}, ImageBuffer(area.width(), area.height())};
    const QImage source(filtered.data(), filtered.width(), filtered.height(), filtered.stride(), QImage::Format_RGBA8888);
    QImage target(layer.pixels.data(), area.width(), area.height(), layer.pixels.stride(), QImage::Format_RGBA8888);
    QPainter painter(&target);
    painter.translate(-area.topLeft());
    paintMosaic(painter, path, source, item.kind == AnnotationKind::GaussianBlur);
    painter.end();
    return layer;
}

}  // namespace pixelpin::core::annotations
