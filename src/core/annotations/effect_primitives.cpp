#include "annotation_internal.hpp"

#include <QPainter>
#include <QtMath>

namespace swooframe::core::annotations {
namespace {

std::vector<float> gaussianKernel(qreal sigma) {
    const int radius = qCeil(sigma * 3);
    std::vector<float> weights(static_cast<std::size_t>(radius * 2 + 1));
    double sum = 0;
    for (int i = -radius; i <= radius; ++i) {
        const double value = std::exp(-double(i * i) / (2 * sigma * sigma));
        weights[i + radius] = static_cast<float>(value);
        sum += value;
    }
    for (auto& weight : weights) weight = static_cast<float>(weight / sum);
    return weights;
}

QImage blurPass(const QImage& source, std::span<const float> weights, bool horizontal) {
    QImage result(source.size(), QImage::Format_ARGB32_Premultiplied);
    if (result.isNull()) return {};
    const auto* pixels = reinterpret_cast<const QRgb*>(source.constBits());
    const auto stride = source.bytesPerLine() / qsizetype(sizeof(QRgb));
    const auto radius = static_cast<int>(weights.size() / 2);
    for (int y = 0; y < source.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(result.scanLine(y));
        for (int x = 0; x < source.width(); ++x) {
            float red = 0, green = 0, blue = 0, alpha = 0;
            for (int k = -radius; k <= radius; ++k) {
                const auto offset = horizontal ? y * stride + std::clamp(x + k, 0, source.width() - 1)
                                               : std::clamp(y + k, 0, source.height() - 1) * stride + x;
                const QRgb value = pixels[offset];
                const auto weight = weights[k + radius];
                red += qRed(value) * weight;
                green += qGreen(value) * weight;
                blue += qBlue(value) * weight;
                alpha += qAlpha(value) * weight;
            }
            row[x] = qRgba(qRound(red), qRound(green), qRound(blue), qRound(alpha));
        }
    }
    return result;
}

QImage mosaicTiles(QImage source, int block) {
    source = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (source.isNull()) return {};
    for (int y = 0; y < source.height(); y += block) {
        const auto bottom = std::min(source.height(), y + block);
        for (int x = 0; x < source.width(); x += block) {
            const auto right = std::min(source.width(), x + block);
            int red = 0, green = 0, blue = 0, alpha = 0;
            for (int yy = y; yy < bottom; ++yy) {
                const auto* row = reinterpret_cast<const QRgb*>(source.constScanLine(yy));
                for (int xx = x; xx < right; ++xx) {
                    red += qRed(row[xx]);
                    green += qGreen(row[xx]);
                    blue += qBlue(row[xx]);
                    alpha += qAlpha(row[xx]);
                }
            }
            const auto count = (right - x) * (bottom - y);
            const auto mean = qRgba(red / count, green / count, blue / count, alpha / count);
            for (int yy = y; yy < bottom; ++yy) {
                auto* row = reinterpret_cast<QRgb*>(source.scanLine(yy));
                std::fill(row + x, row + right, mean);
            }
        }
    }
    return source;
}

void drawRedaction(QImage& canvas, const QImage& clean, const AnnotationPrimitive& item, const QPainterPath& path) {
    const auto visible = path.boundingRect().intersected(QRectF(clean.rect())).toAlignedRect();
    if (visible.isEmpty()) return;
    QRect sample;
    QImage pixels;
    if (item.kind == AnnotationKind::Mosaic) {
        const auto block = std::clamp(item.style.effectStrength, 2, 256);
        const auto x = visible.x() / block * block;
        const auto y = visible.y() / block * block;
        sample = QRect(x, y, ((visible.right() / block + 1) * block) - x,
                       ((visible.bottom() / block + 1) * block) - y).intersected(clean.rect());
        pixels = mosaicTiles(clean.copy(sample), block);
    } else {
        const auto sigma = std::clamp(item.style.effectStrength, 1, 64);
        const auto margin = sigma * 3;
        sample = visible.adjusted(-margin, -margin, margin, margin).intersected(clean.rect());
        pixels = gaussianBlur(clean.copy(sample), sigma);
    }
    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::Antialiasing);
    if (pixels.isNull()) {
        painter.fillPath(path, Qt::black);
        return;
    }
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.setClipPath(path);
    painter.drawImage(sample.topLeft(), pixels);
}

void drawLens(QImage& canvas, const AnnotationPrimitive& item, const QPainterPath& aperture) {
    const auto target = box(item.bounds);
    if (target.isEmpty() || !target.intersects(QRectF(canvas.rect()))) return;
    const auto zoom = std::clamp(item.style.effectStrength / 10.0, 1.0, 4.0);
    QImage sample;
    QRectF sampleRect;
    if (zoom > 1.0) {
        const auto size = QSizeF(std::clamp(target.width() / zoom, 1.0, qreal(canvas.width())),
                                 std::clamp(target.height() / zoom, 1.0, qreal(canvas.height())));
        const auto x = std::clamp(target.center().x() - size.width() / 2, 0.0, canvas.width() - size.width());
        const auto y = std::clamp(target.center().y() - size.height() / 2, 0.0, canvas.height() - size.height());
        const QRectF source(QPointF(x, y), size);
        const auto roi = source.toAlignedRect().intersected(canvas.rect());
        sample = canvas.copy(roi);
        sampleRect = source.translated(-roi.topLeft());
    }
    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::Antialiasing);
    if (item.kind == AnnotationKind::Spotlight) {
        QPainterPath shade;
        shade.setFillRule(Qt::OddEvenFill);
        shade.addRect(QRectF(canvas.rect()));
        shade.addPath(aperture);
        const auto tint = color(item.style.fillColor);
        painter.fillPath(shade, tint.alpha() ? tint : QColor(0, 0, 0, 128));
    }
    if (!sample.isNull()) {
        painter.save();
        painter.setClipPath(aperture);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.drawImage(target, sample, sampleRect);
        painter.restore();
    }
    if (item.style.strokeWidth > 0) {
        painter.setClipPath(aperture);
        painter.strokePath(aperture, QPen(color(item.style.strokeColor), penWidth(item) * 2, Qt::SolidLine,
                                           Qt::RoundCap, Qt::RoundJoin));
    }
}

}  // namespace

QImage gaussianBlur(QImage image, qreal sigma) {
    if (image.isNull() || sigma <= 0) return image;
    const auto size = image.size();
    // Reduce large-radius work while retaining a separable Gaussian at the working resolution.
    const auto factor = std::max(1, qCeil(sigma / 3.0));
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (factor > 1) image = image.scaled(std::max(1, size.width() / factor), std::max(1, size.height() / factor),
                                        Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (image.isNull()) return {};
    const auto kernel = gaussianKernel(sigma / factor);
    image = blurPass(image, kernel, true);
    if (image.isNull()) return {};
    image = blurPass(image, kernel, false);
    if (factor > 1) image = image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return image;
}

bool effectKind(AnnotationKind kind) {
    return kind == AnnotationKind::Mosaic || kind == AnnotationKind::GaussianBlur ||
           kind == AnnotationKind::Spotlight || kind == AnnotationKind::MagnifierLens || kind == AnnotationKind::SmartErase;
}

QPainterPath effectPath(const AnnotationPrimitive& item) {
    if (item.style.lens.magnification > 0 &&
        (item.kind == AnnotationKind::Spotlight || item.kind == AnnotationKind::MagnifierLens)) return lensAperture(item);
    if (item.kind != AnnotationKind::Mosaic && item.kind != AnnotationKind::GaussianBlur
        && item.kind != AnnotationKind::SmartErase) return boxPath(item);
    if (!item.mosaicRegions.empty()) {
        QPainterPath mask;
        mask.setFillRule(Qt::WindingFill);
        for (const auto& rect : item.mosaicRegions) if (rect.isValid()) mask.addRect(box(rect));
        return mask;
    }
    if (item.style.mosaicShape == MosaicShape::Ellipse) {
        QPainterPath ellipse;
        if (item.bounds.isValid()) ellipse.addEllipse(box(item.bounds));
        return ellipse;
    }
    if (item.style.mosaicShape == MosaicShape::Rectangle) {
        QPainterPath rectangle;
        if (item.bounds.isValid()) rectangle.addRect(box(item.bounds));
        return rectangle;
    }
    if (!item.points.empty()) return strokeOutline(brushPath(item), penWidth(item));
    return item.style.mosaicShape == MosaicShape::Brush ? QPainterPath{} : boxPath(item);
}

void drawEffect(QImage& canvas, const QImage& clean, const AnnotationPrimitive& item) {
    const auto path = effectPath(item);
    if (path.isEmpty()) return;
    if (item.kind == AnnotationKind::SmartErase) {
        QPainterPath clip = path;
        if (!item.mosaicRegions.empty()) {
            clip = {};
            clip.setFillRule(Qt::WindingFill);
            for (const auto& region : item.mosaicRegions)
                if (region.isValid()) clip.addRect(box(region).adjusted(-1, -1, 1, 1));
        }
        if (!drawSmartErase(canvas, canvas, clip, clip)) {
            auto fallback = item;
            fallback.kind = AnnotationKind::Mosaic;
            drawRedaction(canvas, canvas, fallback, path);
        }
    } else if (item.kind == AnnotationKind::Mosaic || item.kind == AnnotationKind::GaussianBlur) {
        // Sample the layers already drawn, before opening a painter on the destination.
        if (item.style.mosaicShape != MosaicShape::Inferred ||
            (item.kind == AnnotationKind::Mosaic && item.style.independentMosaic)) drawConfiguredMosaic(canvas, item, path);
        else drawRedaction(canvas, canvas, item, path);
    } else if (item.style.lens.magnification > 0) {
        drawConfiguredLens(canvas, clean, item);
    } else {
        drawLens(canvas, item, path);
    }
}

}  // namespace swooframe::core::annotations
