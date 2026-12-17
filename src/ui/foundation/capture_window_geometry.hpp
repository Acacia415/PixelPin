#pragma once

#include <QRect>

#include "swooframe/contracts/geometry.hpp"

class QWidget;

namespace swooframe::contracts { class ICaptureBackend; }
namespace swooframe::ui {

[[nodiscard]] QRect captureLogicalRect(const contracts::PixelRect& region, const contracts::ICaptureBackend* backend);
void setCaptureExcluded(QWidget* window, bool excluded = true);

}  // namespace swooframe::ui
