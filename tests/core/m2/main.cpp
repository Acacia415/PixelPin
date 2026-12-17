#include <gtest/gtest.h>

#include <QGuiApplication>

#ifdef _WIN32
#include <cstdio>
#include <windows.h>

namespace {
LRESULT CALLBACK fixtureProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

int runFixture() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto module = GetModuleHandleW(nullptr);
    WNDCLASSW registration{};
    registration.lpfnWndProc = fixtureProc;
    registration.hInstance = module;
    registration.lpszClassName = L"SwooframeM2ProbeFixture";
    if (!RegisterClassW(&registration)) return 1;
    const auto hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        registration.lpszClassName, L"Swooframe M2 probe fixture", WS_POPUP | WS_CAPTION,
        36, 36, 204, 116, nullptr, nullptr, module, nullptr);
    if (!hwnd) return 2;
    const auto child = CreateWindowExW(0, L"BUTTON", L"Probe button", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        20, 12, 108, 28, hwnd, nullptr, module, nullptr);
    if (!child) return 3;
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd);
    RECT rect{};
    if (!GetWindowRect(child, &rect)) return 4;
    std::printf("%ld %ld\n", (rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
    std::fflush(stdout);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
}  // namespace
#endif

int main(int argc, char* argv[]) {
#ifdef _WIN32
    if (argc == 2 && std::string_view(argv[1]) == "--detector-fixture") return runFixture();
#endif
    testing::InitGoogleTest(&argc, argv);
    const QGuiApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
