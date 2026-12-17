#pragma once

#include <QByteArray>
#include <QImage>

namespace swooframe::ui {

[[nodiscard]] QByteArray pinImageDigest(const QImage& image);

}  // namespace swooframe::ui
