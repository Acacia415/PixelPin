#include "annotation_internal.hpp"

#include <QPainter>
#ifdef PIXELPIN_WITH_OPENCV
#include <opencv2/imgproc.hpp>
#endif

namespace pixelpin::core::annotations {
namespace {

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
