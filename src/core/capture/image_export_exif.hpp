#pragma once

#include <QByteArray>
#include <QByteArrayView>

#include "swooframe/contracts/image_buffer.hpp"

namespace swooframe::core {

QByteArray imageExifPayload(int width, int height);
bool attachExifToQtImage(QByteArray& encoded, contracts::EncodedImageFormat format, QByteArrayView tiff);

}  // namespace swooframe::core
