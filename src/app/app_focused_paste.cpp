#include "app_controller.hpp"

#include <QApplication>
#include <QFileInfo>
#include <QTimer>

#ifdef _WIN32
#include <windows.h>
#endif

#include "ui/overlay/capture_session.hpp"
#include "ui/workflows/longshot_preview_hud.hpp"

namespace pixelpin::app {

#ifdef _WIN32
namespace {

QString windowClass(HWND window) {
    wchar_t name[256]{};
    const int length = GetClassNameW(window, name, 256);
    return length > 0 ? QString::fromWCharArray(name, length) : QString{};
}

bool isInputFocus(const GUITHREADINFO& gui, HWND foreground, DWORD pid) {
    if (gui.hwndCaret) return true;
    const QString focus = windowClass(gui.hwndFocus ? gui.hwndFocus : foreground).trimmed().toCaseFolded();
    if (focus == QStringLiteral("edit") || focus == QStringLiteral("richedit20w") ||
        focus == QStringLiteral("richedit50w") || focus == QStringLiteral("chrome_renderwidgethosthwnd") ||
        focus == QStringLiteral("chrome_widgetwin_1") || focus.startsWith(QStringLiteral("scintilla"))) return true;
    const QString top = windowClass(foreground);
    if (!top.startsWith(QStringLiteral("Qt")) || !top.endsWith(QStringLiteral("QWindowIcon"))) return false;
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    std::vector<wchar_t> path(32768);
    DWORD length = static_cast<DWORD>(path.size());
    const bool found = QueryFullProcessImageNameW(process, 0, path.data(), &length);
    CloseHandle(process);
    if (!found) return false;
    const QString executable = QFileInfo(QString::fromWCharArray(path.data(), length)).fileName().toCaseFolded();
    return executable == QStringLiteral("wechat.exe") || executable == QStringLiteral("weixin.exe");
}

void pasteToWindowsInput() {
    const HWND foreground = GetForegroundWindow();
    if (!foreground) return;
    DWORD pid = 0;
    const DWORD thread = GetWindowThreadProcessId(foreground, &pid);
    GUITHREADINFO gui{sizeof(GUITHREADINFO)};
    if (!thread || !GetGUIThreadInfo(thread, &gui) || !isInputFocus(gui, foreground, pid) ||
        GetForegroundWindow() != foreground) return;

    INPUT packets[4]{};
    for (auto& packet : packets) packet.type = INPUT_KEYBOARD;
    packets[0].ki.wVk = VK_CONTROL;
    packets[1].ki.wVk = 'V';
    packets[2].ki.wVk = 'V';
    packets[3].ki.wVk = VK_CONTROL;
    packets[2].ki.dwFlags = KEYEVENTF_KEYUP;
    packets[3].ki.dwFlags = KEYEVENTF_KEYUP;
    const UINT sent = SendInput(4, packets, sizeof(INPUT));
    if (sent > 0 && sent < 4) SendInput(2, packets + 2, sizeof(INPUT));
}

}  // namespace
#endif

void AppController::schedulePasteAfterCopy() {
#ifdef _WIN32
    if (QApplication::platformName() != QStringLiteral("windows")) return;
    const auto generation = clipboardGeneration_;
    QTimer::singleShot(300, this, [this, generation]() {
        if (generation != clipboardGeneration_ || !clipboardContentStillCurrent() || QApplication::closingDown() ||
            (activeCapture_ && activeCapture_->isActive()) ||
            (activeLongShot_ && activeLongShot_->isVisible()) || !currentSettings().capture_paste_after_copy) return;
        pasteToWindowsInput();
    });
#endif
}

}  // namespace pixelpin::app
