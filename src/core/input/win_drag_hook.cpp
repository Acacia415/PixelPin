#include "win_drag_hook.hpp"

#ifdef _WIN32

#include <QString>

namespace swooframe::core::input {
namespace {

constexpr ULONG_PTR replayMarker = 0x50584452;

struct ButtonMessage {
    unsigned trigger;
    bool down;
};

ButtonMessage buttonFor(WPARAM message, const MSLLHOOKSTRUCT& data) {
    switch (message) {
    case WM_LBUTTONDOWN: return {0x80, true};
    case WM_LBUTTONUP: return {0x80, false};
    case WM_RBUTTONDOWN: return {0x100, true};
    case WM_RBUTTONUP: return {0x100, false};
    case WM_MBUTTONDOWN: return {0x200, true};
    case WM_MBUTTONUP: return {0x200, false};
    case WM_XBUTTONDOWN:
    case WM_XBUTTONUP: return {HIWORD(data.mouseData) == XBUTTON1 ? 0x1000u : 0x8000u, message == WM_XBUTTONDOWN};
    default: return {};
    }
}

uint64_t modifiers() {
    const auto pressed = [](int key) { return GetAsyncKeyState(key) < 0; };
    uint64_t mask = 0;
    if (pressed(VK_SHIFT)) mask |= shiftModifier;
    if (pressed(VK_CONTROL)) mask |= controlModifier;
    if (pressed(VK_MENU)) mask |= altModifier;
    if (pressed(VK_LWIN) || pressed(VK_RWIN)) mask |= winModifier;
    return mask;
}

void replayClick(unsigned trigger) {
    DWORD down = 0, up = 0, data = 0;
    switch (trigger) {
    case 0x80: down = MOUSEEVENTF_LEFTDOWN; up = MOUSEEVENTF_LEFTUP; break;
    case 0x100: down = MOUSEEVENTF_RIGHTDOWN; up = MOUSEEVENTF_RIGHTUP; break;
    case 0x200: down = MOUSEEVENTF_MIDDLEDOWN; up = MOUSEEVENTF_MIDDLEUP; break;
    default:
        down = MOUSEEVENTF_XDOWN;
        up = MOUSEEVENTF_XUP;
        data = trigger == 0x1000 ? XBUTTON1 : XBUTTON2;
        break;
    }
    INPUT packets[2]{};
    for (auto& packet : packets) {
        packet.type = INPUT_MOUSE;
        packet.mi.mouseData = data;
        packet.mi.dwExtraInfo = replayMarker;
    }
    packets[0].mi.dwFlags = down;
    packets[1].mi.dwFlags = up;
    if (SendInput(2, packets, sizeof(INPUT)) == 1) SendInput(1, packets + 1, sizeof(INPUT));
}

QString normalizeProcess(QString name) {
    name = name.trimmed();
    while (!name.isEmpty() && (name.front() == u'"' || name.front() == u'\'')) name.removeFirst();
    while (!name.isEmpty() && (name.back() == u'"' || name.back() == u'\'')) name.chop(1);
    name.replace(u'\\', u'/');
    name = name.section(u'/', -1).toCaseFolded();
    if (name.endsWith(".exe")) name.chop(4);
    return name;
}

}  // namespace

thread_local WinDragHook* WinDragHook::current_ = nullptr;

WinDragHook::WinDragHook(contracts::IGlobalInputManager::GestureCallback dispatch) : dispatch_(std::move(dispatch)) {}

WinDragHook::~WinDragHook() {
    if (mouseHook_) UnhookWindowsHookEx(mouseHook_);
    if (keyboardHook_) UnhookWindowsHookEx(keyboardHook_);
    if (current_ == this) current_ = nullptr;
}

void WinDragHook::configure(Bindings bindings, std::string_view ignores) {
    bindings_ = std::move(bindings);
    ignoredProcesses_.clear();
    for (const auto& item : QString::fromUtf8(ignores).split(u',')) {
        const auto name = normalizeProcess(item);
        if (!name.isEmpty()) ignoredProcesses_.push_back(name);
    }
    if (ownedButton_) {
        if (auto event = drag_.cancel()) dispatch_(*event);
    }
    updateHooks();
}

void WinDragHook::setEnabled(bool enabled) {
    enabled_ = enabled;
    if (!enabled_ && ownedButton_) {
        if (auto event = drag_.cancel()) dispatch_(*event);
    }
    updateHooks();
}

void WinDragHook::updateHooks() {
    if ((enabled_ && !bindings_.empty()) || ownedButton_) {
        current_ = this;
        if (!mouseHook_) mouseHook_ = SetWindowsHookExW(WH_MOUSE_LL, mouseProc, GetModuleHandleW(nullptr), 0);
    } else if (mouseHook_) {
        UnhookWindowsHookEx(mouseHook_);
        mouseHook_ = nullptr;
    }
}

bool WinDragHook::ignoredForeground() const {
    if (ignoredProcesses_.empty()) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    const bool found = QueryFullProcessImageNameW(process, 0, path.data(), &size);
    CloseHandle(process);
    return found && ignoredProcesses_.contains(normalizeProcess(QString::fromWCharArray(path.data(), size)));
}

bool WinDragHook::mouse(WPARAM message, const MSLLHOOKSTRUCT& data) {
    if (data.dwExtraInfo == replayMarker || (data.flags & LLMHF_INJECTED)) return false;
    const contracts::PixelPoint point{data.pt.x, data.pt.y};
    if (message == WM_MOUSEMOVE) {
        if (ownedButton_) {
            if (auto event = drag_.move(point)) dispatch_(*event);
        }
        return false;
    }
    const auto [trigger, down] = buttonFor(message, data);
    if (!trigger) return false;
    if (ownedButton_) {
        if (ownedButton_ != trigger) return false;
        if (!down) {
            ownedButton_ = 0;
            if (auto event = drag_.release(point)) dispatch_(*event);
            else if (drag_.shouldReplayClick()) replayClick(trigger);
            updateHooks();
        }
        return true;
    }
    if (!down || !enabled_) return false;

    const auto chord = modifiers() | trigger;
    const auto match = std::find_if(bindings_.begin(), bindings_.end(), [chord](const auto& binding) {
        return binding.second == chord;
    });
    if (match == bindings_.end() || ignoredForeground()) return false;
    if (chord & winModifier) {
        if (!keyboardHook_)
            keyboardHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, keyboardProc, GetModuleHandleW(nullptr), 0);
        if (!keyboardHook_) return false;
        suppressWinRelease_ = true;
    }
    ownedButton_ = trigger;
    drag_.press(match->first, chord, point);
    return true;
}

void WinDragHook::keyboard(WPARAM message, const KBDLLHOOKSTRUCT& data) {
    if (!suppressWinRelease_ || (data.flags & LLKHF_INJECTED)) return;
    const bool win = data.vkCode == VK_LWIN || data.vkCode == VK_RWIN;
    const bool release = message == WM_KEYUP || message == WM_SYSKEYUP;
    if (win && !release) return;
    if (win) {
        INPUT tap[2]{};
        for (auto& packet : tap) {
            packet.type = INPUT_KEYBOARD;
            packet.ki.wVk = 0xe8;  // Unassigned virtual key marks Win as used without invoking a shortcut.
            packet.ki.dwExtraInfo = replayMarker;
        }
        tap[1].ki.dwFlags = KEYEVENTF_KEYUP;
        if (SendInput(2, tap, sizeof(INPUT)) == 1) SendInput(1, tap + 1, sizeof(INPUT));
    } else if (release) {
        return;
    }
    suppressWinRelease_ = false;
    UnhookWindowsHookEx(keyboardHook_);
    keyboardHook_ = nullptr;
}

LRESULT CALLBACK WinDragHook::mouseProc(int code, WPARAM message, LPARAM data) {
    if (code == HC_ACTION && current_ && current_->mouse(message, *reinterpret_cast<MSLLHOOKSTRUCT*>(data))) return 1;
    return CallNextHookEx(nullptr, code, message, data);
}

LRESULT CALLBACK WinDragHook::keyboardProc(int code, WPARAM message, LPARAM data) {
    if (code == HC_ACTION && current_) current_->keyboard(message, *reinterpret_cast<KBDLLHOOKSTRUCT*>(data));
    return CallNextHookEx(nullptr, code, message, data);
}

}  // namespace swooframe::core::input
#endif
