#include "ui/pin/pin_window_chrome.hpp"
#include "ui/pin/pin_window.hpp"

#include <QApplication>
#include <QDialog>

#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>
#endif

namespace pixelpin::ui {

void applyPinTopmost(QWidget& window, bool topmost) {
#ifdef _WIN32
    if (QApplication::platformName() == QStringLiteral("windows") && window.internalWinId()) {
        const auto hwnd = reinterpret_cast<HWND>(window.internalWinId());
        const bool current = (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (current != topmost) {
            SetWindowPos(hwnd, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
        }
        return;
    }
#endif
    if (window.windowFlags().testFlag(Qt::WindowStaysOnTopHint) == topmost) return;
    const bool wasVisible = window.isVisible();
    window.setWindowFlag(Qt::WindowStaysOnTopHint, topmost);
    if (wasVisible) window.show();
}

void PinWindow::syncWindowChrome() {
    if (closed_) return;
    applyPinTopmost(*this, viewport_.topmost);
#ifdef _WIN32
    if (QApplication::platformName() != QStringLiteral("windows") || !internalWinId()) return;
    const auto native = reinterpret_cast<HWND>(internalWinId());
    const LONG_PTR current = GetWindowLongPtrW(native, GWL_EXSTYLE);
    const bool showInTaskbar = !viewport_.topmost && settings_.pin_show_taskbar_when_unpinned;
    const LONG_PTR desired = showInTaskbar ? ((current & ~LONG_PTR(WS_EX_TOOLWINDOW)) | WS_EX_APPWINDOW)
                                          : ((current & ~LONG_PTR(WS_EX_APPWINDOW)) | WS_EX_TOOLWINDOW);
    if (desired == current) return;
    SetWindowLongPtrW(native, GWL_EXSTYLE, desired);
    if (!isVisible()) return;

    static constexpr CLSID clsidTaskbarList{0x56FDF344, 0xFD6D, 0x11D0, {0x95, 0x8A, 0x00, 0x60, 0x97, 0xC9, 0xA0, 0x90}};
    static constexpr IID iidTaskbarList{0x56FDF342, 0xFD6D, 0x11D0, {0x95, 0x8A, 0x00, 0x60, 0x97, 0xC9, 0xA0, 0x90}};
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ITaskbarList* taskbar = nullptr;
    if (SUCCEEDED(CoCreateInstance(clsidTaskbarList, nullptr, CLSCTX_INPROC_SERVER, iidTaskbarList,
                                  reinterpret_cast<void**>(&taskbar))) && taskbar) {
        if (SUCCEEDED(taskbar->HrInit())) {
            if (showInTaskbar) taskbar->AddTab(native);
            else taskbar->DeleteTab(native);
        }
        taskbar->Release();
    }
    if (SUCCEEDED(apartment)) CoUninitialize();
#endif
}

void PinWindow::setAlwaysOnTop(bool topmost, bool interactive) {
    const bool changed = viewport_.topmost != topmost;
    viewport_.topmost = topmost;
    syncWindowChrome();
    if (!changed) return;
    if (topmost) {
        if (auto* prompt = findChild<QDialog*>(QStringLiteral("pinTaskbarPromptDialog"))) prompt->reject();
    } else if (interactive) {
        promptTaskbarIcon();
    }
    syncAuxiliaryBars();
    if (interactive) toast_->showToast(topmost ? QStringLiteral("窗口置顶") : QStringLiteral("取消窗口置顶"));
    emit stateChanged();
}

}  // namespace pixelpin::ui
