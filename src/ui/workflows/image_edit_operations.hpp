#pragma once

#include <QImage>

namespace swooframe::ui {

[[nodiscard]] bool validEditedImageSize(qint64 width, qint64 height, qint64 maxPixels);

QImage preserveEditedImageProperties(const QImage& source, QImage result, bool swapDpiAxes = false);

}  // namespace swooframe::ui
