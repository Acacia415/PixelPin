#include "annotation_internal.hpp"

#include <QPainter>
#ifdef PIXELPIN_WITH_OPENCV
#include <opencv2/imgproc.hpp>
#endif

namespace pixelpin::core::annotations {
namespace {

// The pattern depends only on positions within the mask, never on covered pixels.
quint32 tileIndex(quint32 x, quint32 y) {
    quint32 v = (x + 1) * 0x9e3779b1u ^ (y + 1) * 0x85ebca77u;
    v = (v ^ (v >> 16)) * 0x7feb352du;
    v = (v ^ (v >> 15)) * 0x846ca68bu;
    return (v ^ (v >> 16)) & 3;
}

void paintIndependentTiles(QPainter& painter, const QPainterPath& path, QRect viewport, const AnnotationStyle& style) {
    const int pitch = std::clamp(style.effectStrength, 2, 28);
    const auto bounds = path.boundingRect().toAlignedRect();
    const auto visible = bounds.intersected(viewport);
    if (visible.isEmpty()) return;
    // Keep the original grid origin even when a crop cuts through the first tile.
    const auto offset = visible.topLeft() - bounds.topLeft();
    const QPoint start(offset.x() / pitch * pitch, offset.y() / pitch * pitch);
    const auto origin = bounds.topLeft() + start;
    const auto tint = style.fillColor;
    const auto tone = [tint](int red, int greenBlue) {
        return qRgb(std::clamp(tint.r + red, 0, 255), std::clamp(tint.g + greenBlue, 0, 255),
                    std::clamp(tint.b + greenBlue, 0, 255));
    };
    const QRgb palette[]{tone(0, 0), tone(8, 9), tone(-5, -6), tone(5, 5)};
    QImage cells((visible.right() - origin.x()) / pitch + 1,
                 (visible.bottom() - origin.y()) / pitch + 1, QImage::Format_RGB32);
    for (int y = 0; y < cells.height(); ++y) {
        auto* row = reinterpret_cast<QRgb*>(cells.scanLine(y));
        for (int x = 0; x < cells.width(); ++x)
            row[x] = palette[tileIndex(start.x() + x * pitch, start.y() + y * pitch)];
    }
    // Binary coverage prevents partially transparent edges from mixing in the source.
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    if (cells.isNull()) {
        painter.fillPath(path, QColor::fromRgb(palette[0]));
        return;
    }
    QBrush brush(cells);
    brush.setTransform(QTransform::fromTranslate(origin.x(), origin.y()).scale(pitch, pitch));
    painter.fillPath(path, brush);
}

QImage areaTexture(const QImage& source, QRect region, int block) {
    // The source may be a view into a larger, padded image. Keep the original pitch.
    const auto* first = source.constScanLine(region.y()) + region.x() * 4;
    const QImage view(first, region.width(), region.height(), source.bytesPerLine(), source.format());
    const auto input = view.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
    const QSize size(std::max(1, qRound(double(region.width()) / block)),
                     std::max(1, qRound(double(region.height()) / block)));
    QImage output(size, input.format());
    if (input.isNull() || output.isNull()) return {};
#ifdef PIXELPIN_WITH_OPENCV
    try {
        const cv::Mat src(input.height(), input.width(), CV_8UC4, const_cast<uchar*>(input.constBits()), input.bytesPerLine());
        cv::Mat dst(output.height(), output.width(), CV_8UC4, output.bits(), output.bytesPerLine());
        cv::resize(src, dst, dst.size(), 0, 0, cv::INTER_AREA);
    } catch (const cv::Exception&) {
        return {};
    }
#else
    // Minimal builds have no OpenCV. Integrate fractional edge pixels by coverage.
    const double dx = double(input.width()) / size.width(), dy = double(input.height()) / size.height();
    for (int y = 0; y < size.height(); ++y) {
        auto* out = output.scanLine(y);
        const double top = y * dy, bottom = std::min(double(input.height()), (y + 1) * dy);
        for (int x = 0; x < size.width(); ++x) {
            const double left = x * dx, right = std::min(double(input.width()), (x + 1) * dx);
            double sum[4]{};
            for (int j = int(top); j < bottom; ++j) {
                const auto* row = input.constScanLine(j);
                const double h = std::min(bottom, j + 1.) - std::max(top, double(j));
                for (int i = int(left); i < right; ++i) {
                    const double w = std::min(right, i + 1.) - std::max(left, double(i));
                    for (int c = 0; c < 4; ++c) sum[c] += row[4 * i + c] * w * h;
                }
            }
            for (int c = 0; c < 4; ++c) *out++ = static_cast<uchar>(qRound(sum[c] / (dx * dy)));
        }
    }
#endif
    return output;
}

void drawPixelGrid(QImage& canvas, const QPainterPath& path, int block, bool scene) {
    const auto visible = path.boundingRect().intersected(QRectF(canvas.rect())).toAlignedRect();
    if (visible.isEmpty()) return;
    const QRect region = scene ? canvas.rect() : visible;
    const auto texture = areaTexture(canvas, region, block);
    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::Antialiasing);
    if (texture.isNull()) {
        painter.fillPath(path, Qt::black);
        return;
    }
    QBrush brush(texture);
    // Keep an exact block pitch. Fitting the texture to the image would stretch the last cells.
    brush.setTransform(QTransform::fromTranslate(region.x(), region.y()).scale(block, block));
    painter.fillPath(path, brush);
}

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
    const int block = std::clamp(strength, 2, 256);
    if (kind == AnnotationKind::GaussianBlur) {
        const auto input = source.convertToFormat(QImage::Format_RGBA8888);
        const auto factor = std::max(2.0, block * 0.75);
        const QSize lower(std::max(1, qRound(input.width() / factor)), std::max(1, qRound(input.height() / factor)));
        const QSize middle(std::max(1, qRound((input.width() + lower.width()) * 0.5)),
                           std::max(1, qRound((input.height() + lower.height()) * 0.5)));
        return input.scaled(lower, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
            .scaled(middle, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
            .scaled(input.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGBA8888);
    }
    auto result = source.convertToFormat(QImage::Format_RGBA8888);
    QPainterPath path;
    path.addRect(QRectF(result.rect()));
    drawPixelGrid(result, path, block, true);
    return result;
}

void drawConfiguredMosaic(QImage& canvas, const AnnotationPrimitive& item, const QPainterPath& path) {
    if (item.kind == AnnotationKind::Mosaic) {
        if (item.style.fillColor.a == 255) {
            QPainter painter(&canvas);
            paintIndependentTiles(painter, path, canvas.rect(), item.style);
            return;
        }
        drawPixelGrid(canvas, path, std::clamp(item.style.effectStrength, 2, 28), item.mosaicUsesScene);
        return;
    }
    const auto filtered = prepareMosaicImage(canvas, item.kind, item.style.effectStrength);
    QPainter painter(&canvas);
    paintMosaic(painter, path, filtered, item.kind == AnnotationKind::GaussianBlur);
}

std::optional<AnnotationLayer> renderMosaicOverlay(
    const AnnotationPrimitive& item, const ImageBuffer& filtered, PixelRect viewport) {
    if (item.style.mosaicShape == MosaicShape::Inferred ||
        (item.kind != AnnotationKind::Mosaic && item.kind != AnnotationKind::GaussianBlur)) return std::nullopt;
    const bool tiles = item.kind == AnnotationKind::Mosaic && item.style.fillColor.a == 255;
    if (!item.visible || (!tiles && filtered.empty())) return AnnotationLayer{};
    const auto path = effectPath(item);
    auto clip = box(viewport);
    if (!tiles) clip = clip.intersected(QRectF(0, 0, filtered.width(), filtered.height()));
    const auto area = path.boundingRect().intersected(clip).toAlignedRect();
    if (area.isEmpty()) return AnnotationLayer{};
    AnnotationLayer layer{{area.x(), area.y(), area.width(), area.height()}, ImageBuffer(area.width(), area.height())};
    QImage target(layer.pixels.data(), area.width(), area.height(), layer.pixels.stride(), QImage::Format_RGBA8888);
    QPainter painter(&target);
    painter.translate(-area.topLeft());
    if (tiles) {
        paintIndependentTiles(painter, path, area, item.style);
    } else {
        const QImage source(filtered.data(), filtered.width(), filtered.height(), filtered.stride(), QImage::Format_RGBA8888);
        paintMosaic(painter, path, source, item.kind == AnnotationKind::GaussianBlur);
    }
    painter.end();
    return layer;
}

}  // namespace pixelpin::core::annotations
