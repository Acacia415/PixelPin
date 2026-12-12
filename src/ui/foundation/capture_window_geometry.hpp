#pragma once

#include <QRect>

#include "pixelpin/contracts/geometry.hpp"

class QWidget;

namespace pixelpin::contracts { class ICaptureBackend; }
namespace pixelpin::ui {

[[nodiscard]] QRect captureLogicalRect(const contracts::PixelRect& region, const contracts::ICaptureBackend* backend);
void setCaptureExcluded(QWidget* window, bool excluded = true);

}  // namespace pixelpin::ui
