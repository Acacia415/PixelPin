#pragma once

#include <QStringView>

#include "swooframe/contracts/i_global_input.hpp"

namespace swooframe::app {

// AutoCAD paints its crosshair into the drawing. Let it repaint without
// focus before freezing the desktop, then hand focus to the normal overlay.
class AutoCadCaptureFocus final {
public:
    explicit AutoCadCaptureFocus(const contracts::MouseGestureEvent* gesture);
    ~AutoCadCaptureFocus();
    AutoCadCaptureFocus(const AutoCadCaptureFocus&) = delete;
    AutoCadCaptureFocus& operator=(const AutoCadCaptureFocus&) = delete;

    static bool matches(const contracts::MouseGestureEvent* gesture, QStringView executable,
                        QStringView surfaceClass, QStringView containerClass);

private:
    void* drawingFrame_ = nullptr;
    void* focusWindow_ = nullptr;
};

}  // namespace swooframe::app
