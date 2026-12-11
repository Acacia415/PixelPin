#pragma once

#include <QByteArray>
#include <QByteArrayView>

#include "pixelpin/contracts/image_buffer.hpp"

namespace pixelpin::core {

QByteArray imageExifPayload(int width, int height);
bool attachExifToQtImage(QByteArray& encoded, contracts::EncodedImageFormat format, QByteArrayView tiff);

}  // namespace pixelpin::core
