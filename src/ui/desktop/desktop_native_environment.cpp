#include "ui/desktop/desktop_native_environment.hpp"

#include <QWidget>

#ifdef _WIN32
#include <string>
#include <string_view>
#include <windows.h>
#include <dwmapi.h>
#endif

namespace swooframe::ui {

#ifdef _WIN32
namespace {

struct FullscreenSearch {
    RECT monitor;
    RECT desktop;
    bool found = false;
};

BOOL CALLBACK matchFullscreenWindow(HWND window, LPARAM data) {
    auto& search = *reinterpret_cast<FullscreenSearch*>(data);
    if (!IsWindowVisible(window) || IsIconic(window) ||
        (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TRANSPARENT)) return TRUE;
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (!process || process == GetCurrentProcessId()) return TRUE;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
        return TRUE;

    RECT bounds{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))) || IsRectEmpty(&bounds)) {
        if (!GetWindowRect(window, &bounds)) return TRUE;
    }
    RECT clipped{};
    if (!IntersectRect(&clipped, &bounds, &search.desktop) || !EqualRect(&clipped, &search.monitor)) return TRUE;

    wchar_t classBuffer[128]{};
    GetClassNameW(window, classBuffer, 128);
    const std::wstring_view name(classBuffer);
    if (name == L"Shell_TrayWnd" || name == L"Shell_SecondaryTrayWnd" || name == L"Progman" ||
        name == L"WorkerW" || name == L"tooltips_class32" || name == L"SysShadow") return TRUE;
    search.found = true;
    return FALSE;
}

bool hasFullscreenWindow(HWND toolbar) {
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    const auto target = MonitorFromWindow(toolbar, MONITOR_DEFAULTTONEAREST);
    if (!target || !GetMonitorInfoW(target, &monitor)) return false;
    const LONG left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const LONG top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    FullscreenSearch search{monitor.rcMonitor,
        {left, top, left + GetSystemMetrics(SM_CXVIRTUALSCREEN), top + GetSystemMetrics(SM_CYVIRTUALSCREEN)}};
    EnumDesktopWindows(nullptr, matchFullscreenWindow, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

QString foregroundProcessPath() {
    const auto foreground = GetForegroundWindow();
    if (!foreground) return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(foreground, &pid);
    if (!pid || pid == GetCurrentProcessId()) return {};
    const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    std::wstring path(32768, L'\0');
    auto length = static_cast<DWORD>(path.size());
    const auto queried = QueryFullProcessImageNameW(process, 0, path.data(), &length);
    CloseHandle(process);
    return queried ? QString::fromWCharArray(path.data(), length) : QString{};
}

}  // namespace
#endif

DesktopNativeEnvironment queryDesktopEnvironment(QWidget& toolbar, bool checkFullscreen, bool checkProcess) {
#ifdef _WIN32
    return {checkFullscreen && hasFullscreenWindow(reinterpret_cast<HWND>(toolbar.winId())),
            checkProcess ? foregroundProcessPath() : QString{}};
#else
    Q_UNUSED(toolbar);
    Q_UNUSED(checkFullscreen);
    Q_UNUSED(checkProcess);
    return {};
#endif
}

}  // namespace swooframe::ui
