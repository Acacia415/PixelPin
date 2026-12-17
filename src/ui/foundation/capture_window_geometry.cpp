#include "ui/foundation/capture_window_geometry.hpp"

#include <QGuiApplication>
#include <QWidget>

#ifdef _WIN32
#include <windows.h>
#endif

#include "swooframe/contracts/i_capture_backend.hpp"

namespace swooframe::ui {

QRect captureLogicalRect(const contracts::PixelRect& region, const contracts::ICaptureBackend* backend) {
    QRect mapped;
    if (backend) {
        for (const auto& display : backend->enumerateDisplays()) {
            const auto overlap = region.intersection(display.physical);
            if (!overlap || !display.logical.isValid()) continue;
            const auto area = display.localRect(*overlap);
            mapped |= QRectF(display.logical.x + area.x, display.logical.y + area.y,
                             area.width, area.height).toAlignedRect();
        }
    }
    return mapped.isValid() ? mapped : QRect(region.x, region.y, region.width, region.height);
}

void setCaptureExcluded(QWidget* window, bool excluded) {
#ifdef _WIN32
    if (QGuiApplication::platformName() == QStringLiteral("windows") &&
        !qEnvironmentVariableIsSet("SWOOFRAME_DISABLE_HOST_SYSTEM_INTEGRATION")) {
        SetWindowDisplayAffinity(reinterpret_cast<HWND>(window->winId()), excluded ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
    }
#else
    Q_UNUSED(window);
    Q_UNUSED(excluded);
#endif
}

}  // namespace swooframe::ui
