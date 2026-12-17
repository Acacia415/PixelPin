#include "ui/workflows/image_edit_operations.hpp"
#include "ui/workflows/image_edit_window.hpp"

#include <algorithm>
#include <cmath>

#include <QColorSpace>
#include <QPainter>

namespace swooframe::ui {

bool validEditedImageSize(qint64 width, qint64 height, qint64 maxPixels) {
    return width >= 1 && height >= 1 && width <= 99999 && height <= 99999 && width * height <= maxPixels;
}

QImage preserveEditedImageProperties(const QImage& source, QImage result, bool swapDpiAxes) {
    if (result.isNull()) return result;
    result.setDevicePixelRatio(source.devicePixelRatio());
    if (source.colorSpace().isValid()) result.setColorSpace(source.colorSpace());
    result.setDotsPerMeterX(swapDpiAxes ? source.dotsPerMeterY() : source.dotsPerMeterX());
    result.setDotsPerMeterY(swapDpiAxes ? source.dotsPerMeterX() : source.dotsPerMeterY());
    for (const auto& key : source.textKeys()) result.setText(key, source.text(key));
    return result;
}

QImage applyImageStripDelete(const QImage& source, const QRectF& selectionInImage, StripDeleteMode mode) {
    if (source.isNull()) return {};
    const bool horizontal = mode == StripDeleteMode::Horizontal;
    const qreal dpr = std::max(1.0, source.devicePixelRatio());
    const auto selection = selectionInImage.normalized();
    if (selection.isEmpty()) return {};
    const int extent = horizontal ? source.height() : source.width();
    const qreal from = (horizontal ? selection.top() : selection.left()) * dpr;
    const qreal to = (horizontal ? selection.bottom() : selection.right()) * dpr;
    if (!std::isfinite(from) || !std::isfinite(to)) return {};
    const int first = static_cast<int>(std::clamp(std::floor(from), 0.0, static_cast<double>(extent)));
    const int last = static_cast<int>(std::clamp(std::ceil(to), 0.0, static_cast<double>(extent)));
    if (last <= first || last - first >= extent) return {};

    auto input = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    input.setDevicePixelRatio(1.0);
    QImage output(horizontal ? source.width() : extent - last + first,
                  horizontal ? extent - last + first : source.height(), QImage::Format_ARGB32_Premultiplied);
    if (output.isNull()) return {};
    output.fill(Qt::transparent);
    const auto band = [&](int offset, int length) {
        return horizontal ? QRectF(0, offset, source.width(), length) : QRectF(offset, 0, length, source.height());
    };
    QPainter painter(&output);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    if (first > 0) painter.drawImage(band(0, first), input, band(0, first));
    if (last < extent) painter.drawImage(band(first, extent - last), input, band(last, extent - last));
    painter.end();
    return preserveEditedImageProperties(source, output.convertToFormat(QImage::Format_RGBA8888));
}

QImage applyImageResize(const QImage& source, int width, int height, bool smooth, qint64 maxPixels) {
    if (source.isNull()) return {};
    if (source.size() == QSize(width, height)) return source;
    if (!validEditedImageSize(width, height, maxPixels)) return {};
    auto output = source.scaled(width, height, Qt::IgnoreAspectRatio, smooth ? Qt::SmoothTransformation : Qt::FastTransformation);
    return preserveEditedImageProperties(source, std::move(output));
}

QImage applyImagePadding(const QImage& source, const QMargins& margins, const QColor& color, qint64 maxPixels) {
    if (source.isNull() || !color.isValid() || margins.left() < 0 || margins.top() < 0 || margins.right() < 0 || margins.bottom() < 0)
        return {};
    if (margins.isNull()) return source;
    const qint64 width = qint64(source.width()) + margins.left() + margins.right();
    const qint64 height = qint64(source.height()) + margins.top() + margins.bottom();
    if (!validEditedImageSize(width, height, maxPixels)) return {};
    QImage output(static_cast<int>(width), static_cast<int>(height), QImage::Format_RGBA8888);
    if (output.isNull()) return {};
    output.fill(color);
    auto input = source;
    input.setDevicePixelRatio(1.0);
    QPainter painter(&output);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.drawImage(margins.left(), margins.top(), input);
    painter.end();
    return preserveEditedImageProperties(source, std::move(output));
}

}  // namespace swooframe::ui
