"""Detect system input focus and synthesize Ctrl+V after screenshot copy."""
from __future__ import annotations

import ctypes
from ctypes import wintypes
from dataclasses import dataclass
import os
from pathlib import Path
from typing import Callable

from core.windows import user32

PASTE_AFTER_COPY_DELAY_MS = 300

INPUT_KEYBOARD = 1
KEYEVENTF_KEYUP = 0x0002
VK_CONTROL = 0x11
VK_V = 0x56
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000

_EXACT_FOCUS_CLASSES = frozenset(
    {
        "edit",
        "richedit20w",
        "richedit50w",
        "chrome_renderwidgethosthwnd",
        "chrome_widgetwin_1",
    }
)
_WHITELISTED_QT_PROCESSES = frozenset({"weixin.exe", "wechat.exe"})


class GuiThreadInfo(ctypes.Structure):
    _fields_ = [
        ("cbSize", wintypes.DWORD),
        ("flags", wintypes.DWORD),
        ("hwndActive", wintypes.HWND),
        ("hwndFocus", wintypes.HWND),
        ("hwndCapture", wintypes.HWND),
        ("hwndMenuOwner", wintypes.HWND),
        ("hwndMoveSize", wintypes.HWND),
        ("hwndCaret", wintypes.HWND),
        ("rcCaret", wintypes.RECT),
    ]


class MouseInput(ctypes.Structure):
    _fields_ = [
        ("dx", wintypes.LONG),
        ("dy", wintypes.LONG),
        ("mouseData", wintypes.DWORD),
        ("dwFlags", wintypes.DWORD),
        ("time", wintypes.DWORD),
        ("dwExtraInfo", ctypes.c_size_t),
    ]


class KeybdInput(ctypes.Structure):
    _fields_ = [
        ("wVk", wintypes.WORD),
        ("wScan", wintypes.WORD),
        ("dwFlags", wintypes.DWORD),
        ("time", wintypes.DWORD),
        ("dwExtraInfo", ctypes.c_size_t),
    ]


class HardwareInput(ctypes.Structure):
    _fields_ = [
        ("uMsg", wintypes.DWORD),
        ("wParamL", wintypes.WORD),
        ("wParamH", wintypes.WORD),
    ]


class _InputUnion(ctypes.Union):
    _fields_ = [
        ("mi", MouseInput),
        ("ki", KeybdInput),
        ("hi", HardwareInput),
    ]


class KeyboardInputPacket(ctypes.Structure):
    _fields_ = [
        ("type", wintypes.DWORD),
        ("union", _InputUnion),
    ]


@dataclass(frozen=True)
class FocusInspectionSnapshot:
    has_caret: bool
    focus_class_name: str
    top_class_name: str
    process_name: str


def is_supported_focus_window_class(class_name: str) -> bool:
    normalized = (class_name or "").strip().casefold()
    if not normalized:
        return False
    return normalized in _EXACT_FOCUS_CLASSES or normalized.startswith("scintilla")


def is_whitelisted_app_window(process_name: str, top_class_name: str) -> bool:
    proc = (process_name or "").strip().casefold()
    if proc not in _WHITELISTED_QT_PROCESSES:
        return False
    cls = top_class_name or ""
    return cls.startswith("Qt") and cls.endswith("QWindowIcon")


def _window_class_name(win_user32, hwnd) -> str:
    if not hwnd:
        return ""
    buffer = ctypes.create_unicode_buffer(256)
    length = win_user32.GetClassNameW(hwnd, buffer, len(buffer))
    if length <= 0:
        return ""
    return buffer.value


def _process_executable_name(pid: int) -> str:
    if not pid or os.name != "nt":
        return ""
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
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

    handle = kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not handle:
        return ""
    try:
        buffer = ctypes.create_unicode_buffer(260)
        size = wintypes.DWORD(len(buffer))
        if not kernel32.QueryFullProcessImageNameW(handle, 0, buffer, ctypes.byref(size)):
            return ""
        return Path(buffer.value).name
    finally:
        kernel32.CloseHandle(handle)


def _read_native_focus_snapshot() -> FocusInspectionSnapshot | None:
    if user32 is None:
        return None
    user32.GetForegroundWindow.argtypes = []
    user32.GetForegroundWindow.restype = wintypes.HWND
    user32.GetWindowThreadProcessId.argtypes = [
        wintypes.HWND,
        ctypes.POINTER(wintypes.DWORD),
    ]
    user32.GetWindowThreadProcessId.restype = wintypes.DWORD
    user32.GetGUIThreadInfo.argtypes = [
        wintypes.DWORD,
        ctypes.POINTER(GuiThreadInfo),
    ]
    user32.GetGUIThreadInfo.restype = wintypes.BOOL
    user32.GetClassNameW.argtypes = [
        wintypes.HWND,
        wintypes.LPWSTR,
        ctypes.c_int,
    ]
    user32.GetClassNameW.restype = ctypes.c_int

    foreground = user32.GetForegroundWindow()
    if not foreground:
        return None
    pid = wintypes.DWORD(0)
    thread_id = user32.GetWindowThreadProcessId(foreground, ctypes.byref(pid))
    if not thread_id:
        return None
    gui = GuiThreadInfo()
    gui.cbSize = ctypes.sizeof(GuiThreadInfo)
    if not user32.GetGUIThreadInfo(thread_id, ctypes.byref(gui)):
        return None
    if gui.hwndCaret:
        return FocusInspectionSnapshot(
            has_caret=True,
            focus_class_name="",
            top_class_name="",
            process_name="",
        )
    focus_target = gui.hwndFocus or foreground
    focus_class = _window_class_name(user32, focus_target)
    if is_supported_focus_window_class(focus_class):
        return FocusInspectionSnapshot(
            has_caret=False,
            focus_class_name=focus_class,
            top_class_name="",
            process_name="",
        )
    top_class = _window_class_name(user32, foreground)
    process_name = _process_executable_name(pid.value)
    return FocusInspectionSnapshot(
        has_caret=False,
        focus_class_name=focus_class,
        top_class_name=top_class,
        process_name=process_name,
    )


def has_system_input_focus(
    *,
    snapshot_reader: Callable[[], FocusInspectionSnapshot | None] | None = None,
) -> bool:
    reader = snapshot_reader or _read_native_focus_snapshot
    snapshot = reader()
    if snapshot is None:
        return False
    if snapshot.has_caret:
        return True
    if is_supported_focus_window_class(snapshot.focus_class_name):
        return True
    return is_whitelisted_app_window(snapshot.process_name, snapshot.top_class_name)


def build_ctrl_v_inputs() -> ctypes.Array[KeyboardInputPacket]:
    packets = (KeyboardInputPacket * 4)()
    sequence = (
        (VK_CONTROL, 0),
        (VK_V, 0),
        (VK_V, KEYEVENTF_KEYUP),
        (VK_CONTROL, KEYEVENTF_KEYUP),
    )
    for index, (vk_code, flags) in enumerate(sequence):
        packets[index].type = INPUT_KEYBOARD
        packets[index].union.ki.wVk = vk_code
        packets[index].union.ki.wScan = 0
        packets[index].union.ki.dwFlags = flags
        packets[index].union.ki.time = 0
        packets[index].union.ki.dwExtraInfo = 0
    return packets


def paste_to_focused_input(
    *,
    send_input_fn: Callable[[int, ctypes.Array[KeyboardInputPacket], int], int] | None = None,
) -> bool:
    packets = build_ctrl_v_inputs()
    packet_size = ctypes.sizeof(KeyboardInputPacket)
    if send_input_fn is not None:
        return int(send_input_fn(len(packets), packets, packet_size)) == len(packets)
    if user32 is None:
        return False
    user32.SendInput.argtypes = [
        wintypes.UINT,
        ctypes.POINTER(KeyboardInputPacket),
        ctypes.c_int,
    ]
    user32.SendInput.restype = wintypes.UINT
    sent = user32.SendInput(len(packets), packets, packet_size)
    return int(sent) == len(packets)


def paste_if_input_focused(
    *,
    focus_checker: Callable[[], bool] = has_system_input_focus,
    paste_sender: Callable[[], bool] = paste_to_focused_input,
) -> bool:
    if not focus_checker():
        return False
    return bool(paste_sender())
