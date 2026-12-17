#include "autocad_capture_focus.hpp"

#include <QGuiApplication>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

namespace swooframe::app {
namespace {

bool isWinDrag(const contracts::MouseGestureEvent* gesture) {
    constexpr uint64_t winModifier = 0x10000000;
    return gesture && gesture->phase == contracts::MouseGesturePhase::Started &&
           (gesture->chordMask & winModifier) != 0;
}

#ifdef _WIN32
QString className(HWND window) {
    wchar_t name[256];
    const int length = GetClassNameW(window, name, 256);
    return length > 0 ? QString::fromWCharArray(name, length) : QString{};
}

QString processName(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t path[1024];
    DWORD length = 1024;
    const bool found = QueryFullProcessImageNameW(process, 0, path, &length);
    CloseHandle(process);
    return found ? QString::fromWCharArray(path, length).section(u'\\', -1) : QString{};
}
#endif

}  // namespace

bool AutoCadCaptureFocus::matches(const contracts::MouseGestureEvent* gesture, QStringView executable,
                                  QStringView surfaceClass, QStringView containerClass) {
    return isWinDrag(gesture) && surfaceClass.startsWith(u"Afx:") && containerClass == u"MDIClient" &&
           (executable.compare(u"acad.exe", Qt::CaseInsensitive) == 0 ||
            executable.compare(u"acadlt.exe", Qt::CaseInsensitive) == 0);
}

AutoCadCaptureFocus::AutoCadCaptureFocus(const contracts::MouseGestureEvent* gesture) {
#ifdef _WIN32
    if (!isWinDrag(gesture) || QGuiApplication::platformName() != QStringLiteral("windows") ||
        qEnvironmentVariableIsSet("SWOOFRAME_DISABLE_HOST_SYSTEM_INTEGRATION")) return;
    const auto start = gesture->startPoint;
    HWND frame = GetForegroundWindow();
    HWND surface = WindowFromPhysicalPoint({start.x, start.y});
    if (!frame || !surface || GetAncestor(surface, GA_ROOT) != frame || IsHungAppWindow(frame)) return;
    const HWND mdi = GetAncestor(GetAncestor(surface, GA_PARENT), GA_PARENT);
    if (!mdi || mdi == GetDesktopWindow()) return;
    DWORD pid = 0, surfacePid = 0;
    const DWORD thread = GetWindowThreadProcessId(frame, &pid);
    GetWindowThreadProcessId(surface, &surfacePid);
    if (!thread || pid != surfacePid || pid == GetCurrentProcessId() ||
        !matches(gesture, processName(pid), className(surface), className(mdi))) return;

    // A zero-alpha tool window can take focus without contributing pixels
    // to either GDI or DXGI. Never warp, clip or capture the real pointer.
    HWND window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT,
                                  L"STATIC", L"", WS_POPUP, start.x, start.y, 1, 1,
                                  nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) return;
    focusWindow_ = window;
    drawingFrame_ = frame;
    if (!SetLayeredWindowAttributes(window, 0, 0, LWA_ALPHA) || GetForegroundWindow() != frame) return;
    ShowWindow(window, SW_SHOWNOACTIVATE);
    // A hotkey-less drag can leave the foreground queue owned by CAD.
    // Only share it for activation, never during rendering or capture.
    const DWORD current = GetCurrentThreadId();
    if (!SetForegroundWindow(window) && GetForegroundWindow() == frame &&
        AttachThreadInput(current, thread, TRUE)) {
        if (GetForegroundWindow() == frame) SetForegroundWindow(window);
        AttachThreadInput(current, thread, FALSE);
    }
    if (GetForegroundWindow() == window) {
        DwmFlush();
        DwmFlush();
    }
#else
    Q_UNUSED(gesture);
#endif
}

AutoCadCaptureFocus::~AutoCadCaptureFocus() {
#ifdef _WIN32
    const auto window = static_cast<HWND>(focusWindow_);
    if (!window) return;
    // On success the overlay already owns focus. On failure restore CAD
    // only if no other application or dialog has taken over.
    if (GetForegroundWindow() == window && IsWindow(static_cast<HWND>(drawingFrame_)))
        SetForegroundWindow(static_cast<HWND>(drawingFrame_));
    DestroyWindow(window);
#endif
}

}  // namespace swooframe::app
