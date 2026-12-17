#pragma once

#include <QString>

class QWidget;

namespace swooframe::ui {

struct DesktopNativeEnvironment {
    bool fullscreen = false;
    QString foregroundProcess;
};

[[nodiscard]] DesktopNativeEnvironment queryDesktopEnvironment(
    QWidget& toolbar, bool checkFullscreen, bool checkProcess);

}  // namespace swooframe::ui
