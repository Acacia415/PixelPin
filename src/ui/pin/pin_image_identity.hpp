#pragma once

#include <QByteArray>
#include <QImage>

namespace pixelpin::ui {

[[nodiscard]] QByteArray pinImageDigest(const QImage& image);

}  // namespace pixelpin::ui
