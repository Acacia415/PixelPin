"""Read-only window snapshots; no UI text, input injection or activation."""
import ctypes
from ctypes import wintypes
from dataclasses import dataclass
from functools import lru_cache

from core.geometry import PixelRect
from core.windows import native_displays, user32


@dataclass(frozen=True)
class WindowCandidate:
    hwnd: int
    rect: PixelRect
    pid: int = 0
    class_name: str = ""

    def to_dict(self):
        return {"hwnd": self.hwnd, "rect": [self.rect.x, self.rect.y, self.rect.width, self.rect.height],
                "pid": self.pid, "class_name": self.class_name}

    @classmethod
    def from_dict(cls, value):
        return cls(int(value["hwnd"]), PixelRect(*map(int, value["rect"])),
                   int(value.get("pid", 0)), str(value.get("class_name", "")))


@lru_cache(maxsize=1)
def _configure():
    if user32 is None:
        raise OSError("Window detection requires Windows")
    user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    user32.GetWindowRect.restype = wintypes.BOOL
    user32.IsWindow.argtypes = [wintypes.HWND]
    user32.IsWindow.restype = wintypes.BOOL
    user32.IsWindowVisible.argtypes = [wintypes.HWND]
    user32.IsWindowVisible.restype = wintypes.BOOL
    user32.IsIconic.argtypes = [wintypes.HWND]
    user32.IsIconic.restype = wintypes.BOOL
    user32.IsHungAppWindow.argtypes = [wintypes.HWND]
    user32.IsHungAppWindow.restype = wintypes.BOOL
    user32.GetWindowLongPtrW.argtypes = [wintypes.HWND, ctypes.c_int]
    user32.GetWindowLongPtrW.restype = ctypes.c_ssize_t
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
    user32.GetWindowThreadProcessId.restype = wintypes.DWORD
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.GetClassNameW.restype = ctypes.c_int
    dwm = ctypes.WinDLL("dwmapi")
    dwm.DwmGetWindowAttribute.argtypes = [wintypes.HWND, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD]
    dwm.DwmGetWindowAttribute.restype = ctypes.c_long
    return dwm


def window_bounds(hwnd):
    dwm = _configure()
    if not user32.IsWindow(hwnd):
        return None
    rect = wintypes.RECT()
    status = dwm.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(rect), ctypes.sizeof(rect))
    if status < 0 or rect.right <= rect.left or rect.bottom <= rect.top:
        if not user32.GetWindowRect(hwnd, ctypes.byref(rect)):
            return None
    if rect.right <= rect.left or rect.bottom <= rect.top:
        return None
    return PixelRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top)


def window_responds(hwnd):
    _configure()
    if not user32.IsWindow(hwnd) or user32.IsHungAppWindow(hwnd):
        return False
    user32.SendMessageTimeoutW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM,
                                         wintypes.LPARAM, wintypes.UINT, wintypes.UINT,
                                         ctypes.POINTER(ctypes.c_size_t)]
    user32.SendMessageTimeoutW.restype = wintypes.LPARAM
    value = ctypes.c_size_t()
    return bool(user32.SendMessageTimeoutW(hwnd, 0, 0, 0, 3, 40, ctypes.byref(value)))


def snapshot_windows(exclude=()):
    dwm = _configure()
    desktop = PixelRect.union(native_displays().values())
    exclude = set(map(int, exclude))
    windows = []
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    @callback_type
    def collect(hwnd, data):
        if len(windows) >= 512:
            return False
        if hwnd in exclude or not user32.IsWindowVisible(hwnd) or user32.IsIconic(hwnd):
            return True
        if user32.GetWindowLongPtrW(hwnd, -20) & 0x20:
            return True
        cloaked = wintypes.DWORD()
        if dwm.DwmGetWindowAttribute(hwnd, 14, ctypes.byref(cloaked), 4) >= 0 and cloaked.value:
            return True
        rect = window_bounds(hwnd)
        if rect is None or rect.intersection(desktop) is None:
            return True
        name = ctypes.create_unicode_buffer(128)
        user32.GetClassNameW(hwnd, name, len(name))
        if name.value in ("Progman", "WorkerW", "tooltips_class32", "SysShadow"):
            return True
        pid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        windows.append(WindowCandidate(int(hwnd), rect.intersection(desktop), pid.value, name.value))
        return True

    user32.EnumDesktopWindows.argtypes = [wintypes.HANDLE, callback_type, wintypes.LPARAM]
    user32.EnumDesktopWindows.restype = wintypes.BOOL
    if not user32.EnumDesktopWindows(None, collect, 0) and len(windows) < 512:
        raise ctypes.WinError(ctypes.get_last_error())
    return windows


def candidate_at(windows, point):
    return next((window for window in windows if window.rect.contains(point)), None)
