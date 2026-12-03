"""Clean-room Global Mouse drag-screenshot state machine, mask policy, and process ignore filter.

Grounded in REA investigation `docs/research/global-mouse-settings.md`:
- `0x140021c80` / `0x140021f80` / `0x140072d00`: Global Mouse drag actions (`kind=2`, `ModifierRequired=true`),
  `displayMaskOnShot` (`0x14062c3c0`, default `False`), and `ignoreProcessList` (`0x14062c3c8`, comma-separated).
- `0x1400215a0`: `ignoreProcessList` splits on `','` (`0x2c`, `SkipEmptyParts`, `CaseInsensitive`).
- `0x140108cd0` / `0x14010a460`: `shotAndEdit` forces `show_mask = True`; all other global mouse actions
  use `displayMaskOnShot`. Disabled when `shortcuts_disabled` or fullscreen game suppression is active.
- `0x140109300`: Synchronizes ignore process list and valid global mouse action codes into the listener.

Performance isolation (2026-11-29):
`WH_MOUSE_LL` runs on a dedicated lightweight Win32 message-pump daemon thread rather than the Qt GUI
thread so UI rendering/capture work never stalls OS hardware cursor movement, and suspends automatically
while interactive capture / long-screenshot / recording sessions are active.
"""
from __future__ import annotations

import ctypes
from ctypes import wintypes
from dataclasses import dataclass
import logging
import math
import os
import threading
from typing import Callable, Iterable
import weakref

from PySide6.QtCore import QObject, Qt, Signal

from core.focus_paste import INPUT_KEYBOARD, KEYEVENTF_KEYUP, KeyboardInputPacket
from core.mouse_actions import (
    GLOBAL_MOUSE_ACTION_SPECS,
    MOD_ALT,
    MOD_CTRL,
    MOD_SHIFT,
    MOD_WIN,
    MouseActionKind,
    encode_drag_event_code,
    validate_mouse_action,
)

DEFAULT_GLOBAL_DRAG_THRESHOLD_PX = 6.0
log = logging.getLogger(__name__)
_WM_QUIT = 0x0012
_WM_KEYDOWN = 0x0100
_WM_KEYUP = 0x0101
_VK_LWIN = 0x5B
_VK_RWIN = 0x5C
_VK_MENU_MASK = 0x8F  # Reserved key used by the transient Win release handler.
_REPLAYED_CLICK_MARKER = 0x50504D43
_MOUSE_CLICK_INPUTS = {
    Qt.MouseButton.LeftButton: (0x0002, 0x0004, 0),
    Qt.MouseButton.RightButton: (0x0008, 0x0010, 0),
    Qt.MouseButton.MiddleButton: (0x0020, 0x0040, 0),
    Qt.MouseButton.BackButton: (0x0080, 0x0100, 1),
    Qt.MouseButton.ForwardButton: (0x0080, 0x0100, 2),
}


def parse_ignore_process_list(raw: str, *, strict: bool = False) -> tuple[str, ...]:
    """Parse comma-separated `ignoreProcessList` (`0x1400215a0` `0x2c` split, case-insensitive dedup)."""
    if not isinstance(raw, str) or any(ord(ch) < 32 for ch in raw):
        if strict:
            raise ValueError("全局鼠标忽略进程列表配置无效")
        return ()
    seen: set[str] = set()
    items: list[str] = []
    for part in raw.split(","):
        cleaned = part.strip().strip('"').strip("'")
        if not cleaned:
            continue
        key = cleaned.replace("\\", "/").casefold()
        if key not in seen:
            seen.add(key)
            items.append(cleaned)
    return tuple(items)


def format_ignore_process_list(processes: Iterable[str]) -> str:
    """Serialize deduplicated process names into comma-separated storage format (`0x1400215a0`)."""
    seen: set[str] = set()
    ordered: list[str] = []
    for item in processes:
        if not isinstance(item, str):
            continue
        cleaned = item.strip().strip('"').strip("'")
        if not cleaned or any(ord(ch) < 32 or ch == "," for ch in cleaned):
            continue
        key = cleaned.replace("\\", "/").casefold()
        if key not in seen:
            seen.add(key)
            ordered.append(cleaned)
    return ",".join(ordered)


def is_process_ignored(process_name_or_path: str, ignore_list_raw: str) -> bool:
    """Return True if `process_name_or_path` matches any comma-separated entry in `ignore_list_raw`."""
    if not process_name_or_path or not ignore_list_raw:
        return False
    norm_proc = process_name_or_path.strip().replace("\\", "/").casefold()
    if not norm_proc:
        return False
    base = norm_proc.rsplit("/", 1)[-1]
    stem = base[:-4] if base.endswith(".exe") else base
    for entry in parse_ignore_process_list(ignore_list_raw):
        norm_entry = entry.replace("\\", "/").casefold()
        entry_base = norm_entry.rsplit("/", 1)[-1]
        if norm_entry == norm_proc or entry_base in (base, stem) or f"{entry_base}.exe" == base:
            return True
    return False


def resolve_global_mouse_show_mask(action_target: str, display_mask_on_shot: bool) -> bool:
    """Resolve `show_mask` per `0x140108cd0` (`shotAndEdit` always shows mask; others obey `displayMaskOnShot`)."""
    if action_target == "edit":
        return True
    return bool(display_mask_on_shot)


def foreground_process_image_path() -> str:
    """Read-only Win32 query for the current foreground window's executable path."""
    if os.name != "nt":
        return ""
    try:
        user32 = ctypes.WinDLL("user32", use_last_error=True)
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        user32.GetForegroundWindow.restype = wintypes.HWND
        hwnd = user32.GetForegroundWindow()
        if not hwnd:
            return ""
        pid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if not pid.value or pid.value == os.getpid():
            return ""
        kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        kernel32.OpenProcess.restype = wintypes.HANDLE
        kernel32.QueryFullProcessImageNameW.argtypes = [
            wintypes.HANDLE,
            wintypes.DWORD,
            wintypes.LPWSTR,
            ctypes.POINTER(wintypes.DWORD),
        ]
        kernel32.QueryFullProcessImageNameW.restype = wintypes.BOOL
        kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
        kernel32.CloseHandle.restype = wintypes.BOOL
        handle = kernel32.OpenProcess(0x1000, False, pid.value)
        if not handle:
            return ""
        try:
            buf = ctypes.create_unicode_buffer(32768)
            size = wintypes.DWORD(len(buf))
            if kernel32.QueryFullProcessImageNameW(handle, 0, buf, ctypes.byref(size)):
                return buf.value
            return ""
        finally:
            kernel32.CloseHandle(handle)
    except OSError:
        return ""


def enumerate_running_process_names() -> list[str]:
    """Read-only Win32 `CreateToolhelp32Snapshot` enumeration of unique `.exe` names currently running."""
    if os.name != "nt":
        return []
    TH32CS_SNAPPROCESS = 0x00000002
    INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value

    class PROCESSENTRY32W(ctypes.Structure):
        _fields_ = [
            ("dwSize", wintypes.DWORD),
            ("cntUsage", wintypes.DWORD),
            ("th32ProcessID", wintypes.DWORD),
            ("th32DefaultHeapID", ctypes.c_size_t),
            ("th32ModuleID", wintypes.DWORD),
            ("cntThreads", wintypes.DWORD),
            ("th32ParentProcessID", wintypes.DWORD),
            ("pcPriClassBase", wintypes.LONG),
            ("dwFlags", wintypes.DWORD),
            ("szExeFile", wintypes.WCHAR * 260),
        ]

    try:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
        kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
        kernel32.Process32FirstW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
        kernel32.Process32FirstW.restype = wintypes.BOOL
        kernel32.Process32NextW.argtypes = [wintypes.HANDLE, ctypes.POINTER(PROCESSENTRY32W)]
        kernel32.Process32NextW.restype = wintypes.BOOL
        kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
        kernel32.CloseHandle.restype = wintypes.BOOL

        snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
        if not snap or snap == INVALID_HANDLE_VALUE:
            return []
        try:
            entry = PROCESSENTRY32W()
            entry.dwSize = ctypes.sizeof(PROCESSENTRY32W)
            found: dict[str, str] = {}
            ok = kernel32.Process32FirstW(snap, ctypes.byref(entry))
            while ok:
                exe_name = str(entry.szExeFile).strip()
                if exe_name and exe_name.lower().endswith(".exe") and entry.th32ProcessID != os.getpid():
                    found.setdefault(exe_name.casefold(), exe_name)
                ok = kernel32.Process32NextW(snap, ctypes.byref(entry))
            return sorted(found.values(), key=str.casefold)
        finally:
            kernel32.CloseHandle(snap)
    except OSError:
        return []


def _query_async_modifier_mask() -> int:
    if os.name != "nt":
        return 0
    try:
        user32 = ctypes.WinDLL("user32", use_last_error=True)
        mask = 0
        if user32.GetAsyncKeyState(0x10) & 0x8000:  # VK_SHIFT
            mask |= MOD_SHIFT
        if user32.GetAsyncKeyState(0x11) & 0x8000:  # VK_CONTROL
            mask |= MOD_CTRL
        if user32.GetAsyncKeyState(0x12) & 0x8000:  # VK_MENU (Alt)
            mask |= MOD_ALT
        if (user32.GetAsyncKeyState(_VK_LWIN) | user32.GetAsyncKeyState(_VK_RWIN)) & 0x8000:
            mask |= MOD_WIN
        return mask
    except OSError:
        return 0


def is_mouse_button_currently_pressed(button: Qt.MouseButton) -> bool:
    """Read-only check whether `button` is currently physically held down."""
    if os.name != "nt":
        return False
    vk_map = {
        Qt.MouseButton.LeftButton: 0x01,
        Qt.MouseButton.RightButton: 0x02,
        Qt.MouseButton.MiddleButton: 0x04,
        Qt.MouseButton.BackButton: 0x05,
        Qt.MouseButton.ForwardButton: 0x06,
    }
    vk = vk_map.get(button)
    if vk is None:
        return False
    try:
        user32 = ctypes.WinDLL("user32", use_last_error=True)
        if user32.GetSystemMetrics(23):  # SM_SWAPBUTTON
            if vk == 0x01:
                vk = 0x02
            elif vk == 0x02:
                vk = 0x01
        return bool(user32.GetAsyncKeyState(vk) & 0x8000)
    except OSError:
        return False


@dataclass(eq=False)
class GlobalMouseDrag:
    """One native button pair, including release coordinates available before capture starts."""

    target: str
    start: tuple[int, int]
    button: Qt.MouseButton
    started: bool = False
    released_at: tuple[int, int] | None = None


class _MouseHookData(ctypes.Structure):
    _fields_ = [
        ("pt", wintypes.POINT),
        ("mouseData", wintypes.DWORD),
        ("flags", wintypes.DWORD),
        ("time", wintypes.DWORD),
        ("dwExtraInfo", ctypes.c_size_t),
    ]


def _replay_short_click(user32, button: Qt.MouseButton) -> None:
    down, up, mouse_data = _MOUSE_CLICK_INPUTS[button]
    packets = (KeyboardInputPacket * 2)()
    for packet, flags in zip(packets, (down, up)):
        packet.type = 0  # INPUT_MOUSE
        packet.union.mi.mouseData = mouse_data
        packet.union.mi.dwFlags = flags
        packet.union.mi.dwExtraInfo = _REPLAYED_CLICK_MARKER
    size = ctypes.sizeof(KeyboardInputPacket)
    if user32.SendInput(2, packets, size) == 1:
        user32.SendInput(1, ctypes.byref(packets[1]), size)


class _HookSignalBridge(QObject):
    """Cross-thread queued signal bridge from the dedicated Win32 hook pump to Qt main thread."""

    dragStarted = Signal(object)
    buttonReleased = Signal(object)


class _WinMenuReleaseHook:
    """One-shot keyboard observer owned by the native mouse hook thread."""

    def __init__(self, user32, callback_type, module=None) -> None:
        self._user32 = user32
        self._module = module
        self._callback = callback_type(self._on_key)
        self._handle = None
        user32.SendInput.argtypes = [wintypes.UINT, ctypes.POINTER(KeyboardInputPacket), ctypes.c_int]
        user32.SendInput.restype = wintypes.UINT

    def arm(self) -> None:
        if not self._handle:
            self._handle = self._user32.SetWindowsHookExW(13, self._callback, self._module, 0)  # WH_KEYBOARD_LL
            if not self._handle:
                log.warning("Could not install the Win+mouse release hook")

    def close(self) -> None:
        if self._handle:
            self._user32.UnhookWindowsHookEx(self._handle)
            self._handle = None

    def _on_key(self, code: int, message: int, data: int) -> int:
        if code >= 0 and data and self._handle:
            vk = ctypes.cast(data, ctypes.POINTER(wintypes.DWORD)).contents.value
            is_win = vk in (_VK_LWIN, _VK_RWIN)
            if is_win and message == _WM_KEYUP:
                self._send_mask_tap()
            if not is_win or message != _WM_KEYDOWN:
                self.close()
        return self._user32.CallNextHookEx(None, code, message, data)

    def _send_mask_tap(self) -> None:
        packet = KeyboardInputPacket()
        packet.type = INPUT_KEYBOARD
        packet.union.ki.wVk = _VK_MENU_MASK
        pointer = ctypes.byref(packet)
        size = ctypes.sizeof(packet)
        pressed = self._user32.SendInput(1, pointer, size)
        packet.union.ki.dwFlags = KEYEVENTF_KEYUP
        released = self._user32.SendInput(1, pointer, size)
        if pressed != 1 or released != 1:
            log.warning("Windows rejected menu-mask input for the Win+mouse release")


class _LowLevelMouseHookThread(threading.Thread):
    """Dedicated Win32 message-pump daemon thread isolating WH_MOUSE_LL from Qt UI frame work."""

    def __init__(self, owner: GlobalMouseManager, bridge: _HookSignalBridge) -> None:
        super().__init__(name="PixelPinLowLevelMouseHook", daemon=True)
        self._owner_ref = weakref.ref(owner)
        self._bridge = bridge
        self._ready = threading.Event()
        self._native_tid: int = 0
        self._hook_handle = None
        self._hook_proc_ref = None
        self.owned_drag: GlobalMouseDrag | None = None
        self.installed: bool = False

    @property
    def native_tid(self) -> int:
        return self._native_tid

    def start_and_wait(self, timeout: float = 1.5) -> bool:
        self.start()
        self._ready.wait(timeout=timeout)
        return self.installed

    def stop(self, timeout: float = 1.0) -> None:
        tid = self._native_tid
        if tid and os.name == "nt":
            try:
                user32 = ctypes.WinDLL("user32", use_last_error=True)
                user32.PostThreadMessageW.argtypes = [
                    wintypes.DWORD,
                    wintypes.UINT,
                    wintypes.WPARAM,
                    wintypes.LPARAM,
                ]
                user32.PostThreadMessageW.restype = wintypes.BOOL
                user32.PostThreadMessageW(tid, _WM_QUIT, 0, 0)
            except OSError:
                pass
        if self.is_alive() and threading.current_thread() is not self:
            self.join(timeout=timeout)

    def run(self) -> None:
        if os.name != "nt":
            self._ready.set()
            return

        HOOKPROC = ctypes.WINFUNCTYPE(
            ctypes.c_ssize_t, ctypes.c_int, wintypes.WPARAM, wintypes.LPARAM
        )
        user32 = ctypes.WinDLL("user32", use_last_error=True)
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.GetCurrentThreadId.restype = wintypes.DWORD
        kernel32.GetModuleHandleW.argtypes = [wintypes.LPCWSTR]
        kernel32.GetModuleHandleW.restype = wintypes.HMODULE
        user32.PeekMessageW.argtypes = [
            ctypes.POINTER(wintypes.MSG),
            wintypes.HWND,
            wintypes.UINT,
            wintypes.UINT,
            wintypes.UINT,
        ]
        user32.PeekMessageW.restype = wintypes.BOOL
        user32.GetMessageW.argtypes = [
            ctypes.POINTER(wintypes.MSG),
            wintypes.HWND,
            wintypes.UINT,
            wintypes.UINT,
        ]
        user32.GetMessageW.restype = ctypes.c_int
        user32.TranslateMessage.argtypes = [ctypes.POINTER(wintypes.MSG)]
        user32.DispatchMessageW.argtypes = [ctypes.POINTER(wintypes.MSG)]
        user32.SetWindowsHookExW.argtypes = [
            ctypes.c_int,
            HOOKPROC,
            wintypes.HINSTANCE,
            wintypes.DWORD,
        ]
        user32.SetWindowsHookExW.restype = wintypes.HHOOK
        user32.CallNextHookEx.argtypes = [
            wintypes.HHOOK,
            ctypes.c_int,
            wintypes.WPARAM,
            wintypes.LPARAM,
        ]
        user32.CallNextHookEx.restype = ctypes.c_ssize_t
        user32.UnhookWindowsHookEx.argtypes = [wintypes.HHOOK]
        user32.UnhookWindowsHookEx.restype = wintypes.BOOL
        win_release_hook = _WinMenuReleaseHook(user32, HOOKPROC, kernel32.GetModuleHandleW(None))

        self._native_tid = int(kernel32.GetCurrentThreadId())
        msg = wintypes.MSG()
        # Force message queue creation before signaling readiness so PostThreadMessageW never races.
        user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, 0)

        WM_MOUSEMOVE = 0x0200
        WM_LBUTTONDOWN = 0x0201
        WM_LBUTTONUP = 0x0202
        WM_RBUTTONDOWN = 0x0204
        WM_RBUTTONUP = 0x0205
        WM_MBUTTONDOWN = 0x0207
        WM_MBUTTONUP = 0x0208
        WM_XBUTTONDOWN = 0x020B
        WM_XBUTTONUP = 0x020C
        button_messages = {
            WM_LBUTTONDOWN: (Qt.MouseButton.LeftButton, True),
            WM_LBUTTONUP: (Qt.MouseButton.LeftButton, False),
            WM_RBUTTONDOWN: (Qt.MouseButton.RightButton, True),
            WM_RBUTTONUP: (Qt.MouseButton.RightButton, False),
            WM_MBUTTONDOWN: (Qt.MouseButton.MiddleButton, True),
            WM_MBUTTONUP: (Qt.MouseButton.MiddleButton, False),
            WM_XBUTTONDOWN: (Qt.MouseButton.BackButton, True),
            WM_XBUTTONUP: (Qt.MouseButton.BackButton, False),
        }

        def consume_mouse_event(owner: GlobalMouseManager, message: int, info: _MouseHookData) -> bool:
            if info.dwExtraInfo == _REPLAYED_CLICK_MARKER:
                return False
            drag = self.owned_drag
            point = (int(info.pt.x), int(info.pt.y))
            if message == WM_MOUSEMOVE:
                if drag is not None and not owner._session_suspended and not owner._shortcuts_disabled:
                    dx = point[0] - drag.start[0]
                    dy = point[1] - drag.start[1]
                    if math.hypot(dx, dy) >= owner._drag_threshold_px:
                        drag.started = True
                        self._bridge.dragStarted.emit(drag)
                return False

            button, down = button_messages[message]
            if message in (WM_XBUTTONDOWN, WM_XBUTTONUP) and (info.mouseData >> 16) != 1:
                button = Qt.MouseButton.ForwardButton
            if drag is not None:
                if button != drag.button:
                    return False
                if not down:
                    drag.released_at = point
                    self.owned_drag = None
                    if not drag.started and not owner._session_suspended and not owner._shortcuts_disabled:
                        _replay_short_click(user32, button)
                    self._bridge.buttonReleased.emit(drag)
                return True

            if not down or owner._session_suspended or owner._shortcuts_disabled:
                return False
            mods = _query_async_modifier_mask()
            target = owner._match_drag_target(button, mods) if mods else None
            if target is None or owner._session_suspended or owner._shortcuts_disabled:
                return False
            self.owned_drag = GlobalMouseDrag(target, point, button)
            if mods == MOD_WIN:
                win_release_hook.arm()
            return True

        def low_level_proc(n_code: int, w_param: int, l_param: int) -> int:
            owner = self._owner_ref()
            drag = self.owned_drag
            observe_move = w_param == WM_MOUSEMOVE and drag is not None and not drag.started
            if n_code >= 0 and l_param and owner is not None and (observe_move or w_param in button_messages):
                info = ctypes.cast(l_param, ctypes.POINTER(_MouseHookData)).contents
                if consume_mouse_event(owner, w_param, info):
                    return 1
            return user32.CallNextHookEx(self._hook_handle, n_code, w_param, l_param)

        self._hook_proc_ref = HOOKPROC(low_level_proc)
        handle = user32.SetWindowsHookExW(14, self._hook_proc_ref, None, 0)  # WH_MOUSE_LL = 14
        if not handle:
            self._hook_proc_ref = None
            self._ready.set()
            return

        self._hook_handle = handle
        self.installed = True
        self._ready.set()
        try:
            while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
                user32.TranslateMessage(ctypes.byref(msg))
                user32.DispatchMessageW(ctypes.byref(msg))
        finally:
            try:
                win_release_hook.close()
                user32.UnhookWindowsHookEx(handle)
            except OSError:
                pass
            self._hook_handle = None
            self._hook_proc_ref = None
            self.owned_drag = None
            self.installed = False


class GlobalMouseManager(QObject):
    """State machine & non-blocking Win32 observer for Global Mouse screenshot actions."""

    triggered = Signal(str, object, object)  # (action_target, start_pos, qt_button)
    native_drag_started = Signal(object)
    native_drag_released = Signal(object)

    def __init__(
        self,
        parent: QObject | None = None,
        *,
        enable_native_hook: bool = False,
        drag_threshold_px: float = DEFAULT_GLOBAL_DRAG_THRESHOLD_PX,
        foreground_process_provider: Callable[[], str] | None = None,
        fullscreen_game_provider: Callable[[], bool] | None = None,
    ) -> None:
        super().__init__(parent)
        self._enable_native_hook = bool(enable_native_hook)
        self._drag_threshold_px = max(1.0, float(drag_threshold_px))
        self._foreground_process_provider = foreground_process_provider or foreground_process_image_path
        self._fullscreen_game_provider = fullscreen_game_provider
        self._shortcuts_disabled: bool = False
        self._disable_fullscreen_game: bool = False
        self._session_suspended: bool = False
        self._ignore_processes_raw: str = ""
        self._action_bindings: dict[int, str] = {}
        self._pending_drag: tuple[str, tuple[int, int], Qt.MouseButton] | None = None
        self._hook_thread: _LowLevelMouseHookThread | None = None
        self._bridge = _HookSignalBridge(self)
        self._bridge.dragStarted.connect(self.native_drag_started, Qt.ConnectionType.QueuedConnection)
        self._bridge.buttonReleased.connect(self._on_native_button_released, Qt.ConnectionType.QueuedConnection)

    @property
    def active_bindings(self) -> dict[int, str]:
        return dict(self._action_bindings)

    @property
    def ignore_processes_raw(self) -> str:
        return self._ignore_processes_raw

    @property
    def is_hook_installed(self) -> bool:
        return (
            self._hook_thread is not None
            and self._hook_thread.installed
            and self._hook_thread.is_alive()
        )

    @property
    def hook_thread_id(self) -> int:
        return 0 if self._hook_thread is None else self._hook_thread.native_tid

    @property
    def is_session_suspended(self) -> bool:
        return self._session_suspended

    def set_session_suspended(self, suspended: bool) -> None:
        """Suspend global drag detection while an interactive capture/long-shot/record session runs."""
        new_val = bool(suspended)
        if self._session_suspended == new_val:
            return
        self._session_suspended = new_val
        if new_val:
            self.reset_state()

    def reset_state(self) -> None:
        """Reset pending drag state (`PixGloabalMouse::resetStateToWaitModifier`)."""
        self._pending_drag = None

    def configure(self, settings) -> None:
        """Synchronize bindings, `shortcuts_disabled`, game suppression & `ignoreProcessList` (`0x140109300`)."""
        self._shortcuts_disabled = bool(getattr(settings, "shortcuts_disabled", False))
        self._disable_fullscreen_game = bool(
            getattr(settings, "shortcuts_disable_fullscreen_game", False)
        )
        self._ignore_processes_raw = str(getattr(settings, "global_mouse_ignore_processes", ""))

        bindings: dict[int, str] = {}
        if not self._shortcuts_disabled:
            for field_key, _label, target, _default in GLOBAL_MOUSE_ACTION_SPECS:
                code = int(getattr(settings, field_key, 0))
                if (code & 0xFFFF) == 0:
                    continue
                try:
                    validate_mouse_action(code, MouseActionKind.DRAG, modifier_required=True)
                except ValueError:
                    continue
                bindings.setdefault(code, target)
        self._action_bindings = bindings
        if self._shortcuts_disabled or not self._action_bindings:
            self.reset_state()
        self._sync_native_hook()

    def _on_native_button_released(self, drag: GlobalMouseDrag) -> None:
        if drag.started:
            self.native_drag_released.emit(drag)
        self._sync_native_hook()

    def handle_mouse_press(
        self,
        button: Qt.MouseButton,
        modifiers: Qt.KeyboardModifier | int,
        pos: tuple[int, int],
    ) -> bool:
        """Feed a press event into the Global Mouse state machine (`True` if armed for drag)."""
        target = self._match_drag_target(button, modifiers)
        if target is None:
            self.reset_state()
            return False
        self._pending_drag = (target, (int(pos[0]), int(pos[1])), button)
        return True

    def _match_drag_target(self, button: Qt.MouseButton, modifiers: Qt.KeyboardModifier | int) -> str | None:
        if self._shortcuts_disabled or self._session_suspended or not self._action_bindings:
            return None
        code = encode_drag_event_code(button, modifiers)
        if isinstance(modifiers, int) and (modifiers & (MOD_SHIFT | MOD_CTRL | MOD_ALT | MOD_WIN)):
            trigger_only = encode_drag_event_code(button, 0)
            code = (modifiers & (MOD_SHIFT | MOD_CTRL | MOD_ALT | MOD_WIN)) | trigger_only
        target = self._action_bindings.get(code)
        if target is None:
            return None
        if self._disable_fullscreen_game and self._fullscreen_game_provider is not None:
            if self._fullscreen_game_provider():
                return None
        if self._ignore_processes_raw and is_process_ignored(self._foreground_process_provider(), self._ignore_processes_raw):
            return None
        return target

    def handle_mouse_move(self, pos: tuple[int, int]) -> bool:
        """Trigger screenshot once drag distance reaches threshold (`True` when triggered)."""
        if self._pending_drag is None:
            return False
        if self._shortcuts_disabled or self._session_suspended:
            self.reset_state()
            return False
        target, start_pos, button = self._pending_drag
        dx = float(int(pos[0]) - start_pos[0])
        dy = float(int(pos[1]) - start_pos[1])
        if math.hypot(dx, dy) < self._drag_threshold_px:
            return False
        self._pending_drag = None
        self.triggered.emit(target, start_pos, button)
        return True

    def handle_mouse_release(self, button: Qt.MouseButton, _pos: tuple[int, int] = (0, 0)) -> None:
        if self._pending_drag is not None and self._pending_drag[2] == button:
            self._pending_drag = None

    def _sync_native_hook(self) -> None:
        should_install = (
            self._enable_native_hook
            and os.name == "nt"
            and not self._shortcuts_disabled
            and bool(self._action_bindings)
        )
        if should_install and not self.is_hook_installed:
            self._install_win32_hook()
        elif not should_install and self._hook_thread is not None and self._hook_thread.owned_drag is None:
            self._uninstall_win32_hook()

    def _install_win32_hook(self) -> None:
        if os.name != "nt" or self.is_hook_installed:
            return
        self._uninstall_win32_hook()
        thread = _LowLevelMouseHookThread(self, self._bridge)
        if thread.start_and_wait():
            self._hook_thread = thread
        else:
            thread.stop()
            self._hook_thread = None

    def _uninstall_win32_hook(self) -> None:
        thread = self._hook_thread
        self._hook_thread = None
        if thread is not None:
            thread.stop()

    def shutdown(self) -> None:
        self.reset_state()
        self._uninstall_win32_hook()
