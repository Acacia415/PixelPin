"""Small, typed Win32 boundary; coordinates are native physical screen pixels."""
import ctypes
from ctypes import wintypes
import os

from core.geometry import PixelRect, ScreenMapping

if os.name == "nt":
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    user32.GetPhysicalCursorPos.argtypes = [ctypes.POINTER(wintypes.POINT)]
    user32.GetPhysicalCursorPos.restype = wintypes.BOOL
    user32.GetAsyncKeyState.argtypes = [ctypes.c_int]
    user32.GetAsyncKeyState.restype = ctypes.c_short
    user32.RegisterHotKey.argtypes = [wintypes.HWND, ctypes.c_int, wintypes.UINT, wintypes.UINT]
    user32.RegisterHotKey.restype = wintypes.BOOL
    user32.UnregisterHotKey.argtypes = [wintypes.HWND, ctypes.c_int]
    user32.UnregisterHotKey.restype = wintypes.BOOL
else:
    user32 = None


def enable_per_monitor_dpi():
    if user32 is None:
        return False
    try:
        function = user32.SetProcessDpiAwarenessContext
        function.argtypes = [ctypes.c_void_p]
        function.restype = wintypes.BOOL
        return bool(function(ctypes.c_void_p(-4)))  # PER_MONITOR_AWARE_V2, before QApplication
    except AttributeError:
        return False


def cursor_position():
    point = wintypes.POINT()
    if user32 is None or not user32.GetPhysicalCursorPos(ctypes.byref(point)):
        raise OSError("无法读取物理鼠标坐标")
    return point.x, point.y


def left_button_down():
    return bool(user32 and user32.GetAsyncKeyState(0x01) & 0x8000)


def native_displays():
    if user32 is None:
        raise OSError("本原型需要 Windows 10/11")

    class MonitorInfo(ctypes.Structure):
        _fields_ = [("cbSize", wintypes.DWORD), ("rcMonitor", wintypes.RECT),
                    ("rcWork", wintypes.RECT), ("dwFlags", wintypes.DWORD),
                    ("szDevice", wintypes.WCHAR * 32)]

    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HANDLE, wintypes.HDC,
                                      ctypes.POINTER(wintypes.RECT), wintypes.LPARAM)
    user32.GetMonitorInfoW.argtypes = [wintypes.HANDLE, ctypes.POINTER(MonitorInfo)]
    user32.GetMonitorInfoW.restype = wintypes.BOOL
    user32.EnumDisplayMonitors.argtypes = [wintypes.HDC, ctypes.POINTER(wintypes.RECT),
                                         callback_type, wintypes.LPARAM]
    user32.EnumDisplayMonitors.restype = wintypes.BOOL
    result, errors = {}, []

    @callback_type
    def callback(handle, _dc, _rect, _data):
        info = MonitorInfo()
        info.cbSize = ctypes.sizeof(info)
        if not user32.GetMonitorInfoW(handle, ctypes.byref(info)):
            errors.append(ctypes.get_last_error())
            return False
        rect = info.rcMonitor
        result[info.szDevice.casefold()] = PixelRect(rect.left, rect.top,
                                                    rect.right - rect.left, rect.bottom - rect.top)
        return True

    if not user32.EnumDisplayMonitors(None, None, callback, 0) or errors:
        raise OSError(f"显示器枚举失败：{errors or ctypes.get_last_error()}")
    return result


def screen_mappings(app):
    displays = native_displays()
    mappings = []
    for screen in app.screens():
        geometry = screen.geometry()
        logical = PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height())
        candidates = [(name, rect) for name, rect in displays.items()
                      if name == screen.name().casefold()]
        if not candidates:
            # Recent Qt releases may return an EDID friendly name. Qt's Windows
            # screen origins stay in native desktop coordinates even at mixed DPI.
            candidates = [(name, rect) for name, rect in displays.items()
                          if (rect.x, rect.y) == (logical.x, logical.y)
                          and abs(rect.width - logical.width * screen.devicePixelRatio()) <= 2
                          and abs(rect.height - logical.height * screen.devicePixelRatio()) <= 2]
        if len(candidates) != 1:
            raise OSError(f"无法唯一匹配显示器 {screen.name()}，已停止以避免抓错屏幕")
        name, physical = candidates[0]
        mappings.append(ScreenMapping(name.upper(), physical, logical, screen.devicePixelRatio(), screen.name()))
    if not mappings:
        raise OSError("没有可截图的显示器")
    if len({mapping.name for mapping in mappings}) != len(mappings):
        raise OSError("显示器映射重复，请检查镜像显示配置")
    return sorted(mappings, key=lambda mapping: mapping.name)


def qt_screen_for_mapping(app, mapping):
    matches = [screen for screen in app.screens()
               if (screen.geometry().x(), screen.geometry().y(), screen.geometry().width(), screen.geometry().height())
               == (mapping.logical.x, mapping.logical.y, mapping.logical.width, mapping.logical.height)]
    if len(matches) != 1:
        raise OSError(f"显示器 {mapping.name} 布局已经变化")
    return matches[0]
