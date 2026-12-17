#include "detector_internal.hpp"

#ifdef _WIN32
#include <dwmapi.h>

#include "../windows/physical_dpi_context.hpp"
#endif

namespace swooframe::core::detector {

#ifdef _WIN32
namespace {

bool visibleWindow(HWND window) {
    if (!IsWindowVisible(window) || IsIconic(window) ||
        (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TRANSPARENT)) return false;
    DWORD cloaked = 0;
    return FAILED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) || cloaked == 0;
}

PixelRect windowBounds(HWND window) {
    RECT rect{};
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect)))) {
        const auto bounds = toPixelRect(rect);
        if (bounds.isValid()) return bounds;
    }
    return GetWindowRect(window, &rect) ? toPixelRect(rect) : PixelRect{};
}

BOOL CALLBACK collectWindow(HWND hwnd, LPARAM context) {
    if (!visibleWindow(hwnd) || hwnd == GetShellWindow() || hwnd == GetDesktopWindow()) return TRUE;
    DWORD processId = 0;
    if (!GetWindowThreadProcessId(hwnd, &processId) || processId == GetCurrentProcessId()) return TRUE;
    wchar_t className[256]{};
    const auto classLength = GetClassNameW(hwnd, className, static_cast<int>(std::size(className)));
    if (std::wstring_view(className, classLength) == L"WorkerW") return TRUE;
    const auto bounds = windowBounds(hwnd);
    if (!bounds.isValid()) return TRUE;
    wchar_t title[512]{};
    const auto titleLength = GetWindowTextW(hwnd, title, static_cast<int>(std::size(title)));
    auto& windows = *reinterpret_cast<std::vector<Window>*>(context);
    windows.push_back({{bounds, utf8(title, titleLength), utf8(className, classLength),
                      "Window", reinterpret_cast<uintptr_t>(hwnd), 0}, processId});
    return TRUE;
}

}  // namespace

std::string utf8(const wchar_t* text, int length) {
    if (!text || length <= 0) return {};
    const auto count = WideCharToMultiByte(CP_UTF8, 0, text, length, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(count), '\0');
    if (count) WideCharToMultiByte(CP_UTF8, 0, text, length, out.data(), count, nullptr, nullptr);
    return out;
}
#endif

std::vector<Window> listWindows() {
    std::vector<Window> windows;
#ifdef _WIN32
    const PhysicalDpiContext dpiContext;
    EnumWindows(collectWindow, reinterpret_cast<LPARAM>(&windows));
#endif
    return windows;
}

bool windowExists(const Window& window) {
#ifdef _WIN32
    DWORD pid = 0;
    const auto hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(window.hit.nativeWindowId));
    return GetWindowThreadProcessId(hwnd, &pid) && pid == window.processId &&
           IsWindowVisible(hwnd) && !IsIconic(hwnd);
#else
    return false;
#endif
}

}  // namespace swooframe::core::detector
