#pragma once

#include <QImage>

class QMimeData;

namespace pixelpin::ui {

[[nodiscard]] bool canAcceptPinMime(const QMimeData& mime, int mask);
[[nodiscard]] QImage resolvePinMime(const QMimeData* mime, int mask, const QImage& fallbackImage = {});

}  // namespace pixelpin::ui
