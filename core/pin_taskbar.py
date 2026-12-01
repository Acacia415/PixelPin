"""Clean-room taskbar icon and native topmost window helpers for Pin windows.

Grounded in REA investigation `docs/research/pin-taskbar-unpinned-settings.md`:
- `PixPin.exe` `0x14002a280` / `0x140072d00` (`0x14062c331` default `True`)
- `PixPin.exe` `0x1400c0780` (pin topmost state machine & first-unpin prompt)
- `PixSystemUtils.dll` `0x18000d790` (`SetWindowTopmost`)
- `PixSystemUtils.dll` `0x18000d8e0` (`SetWindowShowInTaskbar` via `GWL_EXSTYLE` + `ITaskbarList`)
"""

from __future__ import annotations

import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
from typing import Callable

GWL_EXSTYLE = -20
WS_EX_TOOLWINDOW = 0x00000080
WS_EX_APPWINDOW = 0x00040000

HWND_TOPMOST = -1
HWND_NOTOPMOST = -2
SWP_NOSIZE = 0x0001
SWP_NOMOVE = 0x0002
SWP_NOACTIVATE = 0x0010

CLSCTX_INPROC_SERVER = 0x1

TASKBAR_DONT_ASK_KEY = "Pin.TaskbarIcon.DontAskAgain"
LOCAL_STATE_FILENAME = "local_state.json"

TOPMOST_ON_TIP = "窗口置顶"
TOPMOST_OFF_TIP = "取消窗口置顶"

TASKBAR_PROMPT_TITLE = "任务栏图标显示"
TASKBAR_PROMPT_MESSAGE = (
    "贴图取消置顶时，是否在任务栏显示图标以便找回？（可在【设置】-【贴图】中修改）"
)
TASKBAR_PROMPT_SHOW_TEXT = "显示图标"
TASKBAR_PROMPT_HIDE_TEXT = "不显示"


class _GUID(ctypes.Structure):
    _fields_ = [
        ("Data1", wintypes.DWORD),
        ("Data2", wintypes.WORD),
        ("Data3", wintypes.WORD),
        ("Data4", ctypes.c_ubyte * 8),
    ]


CLSID_TASKBAR_LIST = _GUID(
    0x56FDF344,
    0xFD6D,
    0x11D0,
    (ctypes.c_ubyte * 8)(0x95, 0x8A, 0x00, 0x60, 0x97, 0xC9, 0xA0, 0x90),
)
IID_ITASKBAR_LIST = _GUID(
    0x56FDF342,
    0xFD6D,
    0x11D0,
    (ctypes.c_ubyte * 8)(0x95, 0x8A, 0x00, 0x60, 0x97, 0xC9, 0xA0, 0x90),
)


def compute_taskbar_ex_style(ex_style: int, show_in_taskbar: bool) -> int:
    """Compute updated Win32 `GWL_EXSTYLE` flags matching `0x18000d8e0`."""
    style = int(ex_style) & 0xFFFFFFFF
    if show_in_taskbar:
        return (style & ~WS_EX_TOOLWINDOW) | WS_EX_APPWINDOW
    return (style & ~WS_EX_APPWINDOW) | WS_EX_TOOLWINDOW


def resolve_pin_show_in_taskbar(always_on_top: bool, show_when_unpinned: bool) -> bool:
    """Topmost pins always hide taskbar icons; unpinned pins follow preference."""
    if always_on_top:
        return False
    return bool(show_when_unpinned)


def should_prompt_taskbar_icon_on_unpin(
    always_on_top: bool,
    *,
    dont_ask_again: bool,
    interactive: bool,
) -> bool:
    """Return True when unpinning interactively for the first time (`0x1400c0780`)."""
    return (not always_on_top) and (not dont_ask_again) and bool(interactive)


def topmost_tip_message(always_on_top: bool) -> str:
    """Return localized toast text when user toggles pin topmost interactively."""
    return TOPMOST_ON_TIP if always_on_top else TOPMOST_OFF_TIP


def _local_state_path(data_dir: Path | None = None) -> Path:
    if data_dir is None:
        from utils.settings import data_directory

        data_dir = data_directory()
    return Path(data_dir) / LOCAL_STATE_FILENAME


def load_taskbar_dont_ask_again(data_dir: Path | None = None) -> bool:
    """Read `Pin.TaskbarIcon.DontAskAgain` from local state (`False` if absent/corrupt)."""
    path = _local_state_path(data_dir)
    if not path.exists():
        return False
    try:
        payload = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError, TypeError):
        return False
    if not isinstance(payload, dict):
        return False
    return bool(payload.get(TASKBAR_DONT_ASK_KEY, False))


def save_taskbar_dont_ask_again(dont_ask: bool = True, data_dir: Path | None = None) -> None:
    """Persist `Pin.TaskbarIcon.DontAskAgain` in `local_state.json` without touching `settings.json`."""
    path = _local_state_path(data_dir)
    path.parent.mkdir(parents=True, exist_ok=True)
    payload: dict[str, object] = {}
    if path.exists():
        try:
            loaded = json.loads(path.read_text(encoding="utf-8"))
            if isinstance(loaded, dict):
                payload = loaded
        except (OSError, ValueError, TypeError):
            payload = {}
    payload[TASKBAR_DONT_ASK_KEY] = bool(dont_ask)
    temp_path = path.with_suffix(".json.tmp")
    temp_path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
    temp_path.replace(path)


def _is_live_windows_gui() -> bool:
    if os.name != "nt":
        return False
    from PySide6.QtWidgets import QApplication

    app = QApplication.instance()
    return app is not None and app.platformName() == "windows"


def _set_win32_topmost_hwnd(hwnd: int, topmost: bool, activate: bool = False) -> bool:
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    user32.SetWindowPos.argtypes = [
        wintypes.HWND,
        wintypes.HWND,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.c_int,
        ctypes.c_int,
        wintypes.UINT,
    ]
    user32.SetWindowPos.restype = wintypes.BOOL
    insert_after = wintypes.HWND(HWND_TOPMOST if topmost else HWND_NOTOPMOST)
    flags = (0 if activate else SWP_NOACTIVATE) | SWP_NOSIZE | SWP_NOMOVE
    return bool(user32.SetWindowPos(wintypes.HWND(hwnd), insert_after, 0, 0, 0, 0, flags))


def _set_win32_show_in_taskbar_hwnd(hwnd: int, show_in_taskbar: bool) -> bool:
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    user32.GetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int]
    user32.GetWindowLongW.restype = wintypes.LONG
    user32.SetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int, wintypes.LONG]
    user32.SetWindowLongW.restype = wintypes.LONG

    current_ex = user32.GetWindowLongW(wintypes.HWND(hwnd), GWL_EXSTYLE)
    target_ex = compute_taskbar_ex_style(current_ex, show_in_taskbar)
    user32.SetWindowLongW(wintypes.HWND(hwnd), GWL_EXSTYLE, ctypes.c_long(target_ex).value)

    ole32 = ctypes.WinDLL("ole32", use_last_error=True)
    ole32.CoCreateInstance.argtypes = [
        ctypes.POINTER(_GUID),
        ctypes.c_void_p,
        wintypes.DWORD,
        ctypes.POINTER(_GUID),
        ctypes.POINTER(ctypes.c_void_p),
    ]
    ole32.CoCreateInstance.restype = ctypes.c_long

    ptr = ctypes.c_void_p()
    hr = ole32.CoCreateInstance(
        ctypes.byref(CLSID_TASKBAR_LIST),
        None,
        CLSCTX_INPROC_SERVER,
        ctypes.byref(IID_ITASKBAR_LIST),
        ctypes.byref(ptr),
    )
    if hr >= 0 and ptr.value:
        vtable_ptr = ctypes.cast(ptr, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
        release_fn = ctypes.WINFUNCTYPE(wintypes.ULONG, ctypes.c_void_p)(vtable_ptr[2])
        hr_init_fn = ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p)(vtable_ptr[3])
        tab_fn_index = 4 if show_in_taskbar else 5
        tab_fn = ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, wintypes.HWND)(
            vtable_ptr[tab_fn_index]
        )
        try:
            if hr_init_fn(ptr) >= 0:
                tab_fn(ptr, wintypes.HWND(hwnd))
        finally:
            release_fn(ptr)
    return True


def apply_window_topmost(
    widget,
    topmost: bool,
    *,
    activate: bool = False,
    native_executor: Callable[[int, bool, bool], bool] | None = None,
) -> bool:
    """Apply topmost Z-order to `widget` without window-recreation flicker on Windows."""
    from PySide6.QtCore import QTimer, Qt

    topmost = bool(topmost)
    if native_executor is not None:
        if not widget.isVisible():
            QTimer.singleShot(
                0,
                lambda: (
                    not getattr(widget, "_closed", False)
                    and native_executor(int(widget.winId()), topmost, activate)
                ),
            )
            return False
        return bool(native_executor(int(widget.winId()), topmost, activate))

    if _is_live_windows_gui():
        if not widget.isVisible():
            QTimer.singleShot(
                0,
                lambda: (
                    not getattr(widget, "_closed", False)
                    and widget.isVisible()
                    and _set_win32_topmost_hwnd(int(widget.winId()), topmost, activate)
                ),
            )
            return False
        return _set_win32_topmost_hwnd(int(widget.winId()), topmost, activate)

    was_visible = widget.isVisible()
    flags = widget.windowFlags()
    if topmost:
        flags |= Qt.WindowType.WindowStaysOnTopHint
    else:
        flags &= ~Qt.WindowType.WindowStaysOnTopHint
    if flags != widget.windowFlags():
        widget.setWindowFlags(flags)
        if was_visible:
            widget.show()
    return True


def apply_window_show_in_taskbar(
    widget,
    show_in_taskbar: bool,
    *,
    native_executor: Callable[[int, bool], bool] | None = None,
) -> bool:
    """Show or hide taskbar button for `widget` in-place (`0x18000d8e0`)."""
    show_in_taskbar = bool(show_in_taskbar)
    if native_executor is not None:
        return bool(native_executor(int(widget.winId()), show_in_taskbar))
    if _is_live_windows_gui():
        return _set_win32_show_in_taskbar_hwnd(int(widget.winId()), show_in_taskbar)
    return True
