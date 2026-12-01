"""Independent desktop-entry model, logical geometry and D-drive position storage."""
from __future__ import annotations

from dataclasses import dataclass
import json
from pathlib import Path

from PySide6.QtCore import QDateTime, QPoint, QRect, QSize, QTime


@dataclass(frozen=True)
class DesktopAction:
    key: str
    label: str
    available: bool = True


DESKTOP_ACTIONS = (
    DesktopAction('screenshot', '截图'), DesktopAction('pin', '贴图'),
    DesktopAction('delayScreenshot', '延时截图'), DesktopAction('ocr', '文本识别'),
    DesktopAction('longScreenshot', '长截图', True), DesktopAction('gif', '录制屏幕', True),
    DesktopAction('translate', '翻译'), DesktopAction('documentRecognition', '文档识别', True),
    DesktopAction('tableRecognition', '表格识别', True),
    DesktopAction('formulaRecognition', '公式识别', True),
)
HISTORY_DESKTOP_ACTION = DesktopAction('history_center', '历史记录')
ACTION_BY_KEY = {action.key: action for action in (*DESKTOP_ACTIONS, HISTORY_DESKTOP_ACTION)}
MODE_CHOICES = (('悬浮球模式', 0), ('工具栏模式', 1), ('已禁用', 2))


def action_groups(always, more, hidden):
    """First assignment wins; new/unknown-version actions go to More."""
    used, result = set(), []
    for value in (always, more, hidden):
        group = []
        for key in value.split(','):
            key = key.strip()
            if key in ACTION_BY_KEY and key not in used:
                group.append(key)
                used.add(key)
        result.append(group)
    result[1].extend(action.key for action in DESKTOP_ACTIONS if action.key not in used)
    return tuple(result)


def constrain(point, size, area):
    return QPoint(max(area.left(), min(point.x(), area.right() + 1 - size.width())),
                  max(area.top(), min(point.y(), area.bottom() + 1 - size.height())))


def popup_position(anchor, size, area, gap=10):
    """Expand toward screen interior, centered on the ball, then bound to work area."""
    x = anchor.right() + 1 + gap if anchor.center().x() < area.center().x() else anchor.left() - gap - size.width()
    return constrain(QPoint(x, anchor.center().y() - size.height() // 2), size, area)


def constrain_ball(point, area):
    """Keep the ball center within the work area, including its edges."""
    return QPoint(max(area.left()-52,min(point.x(),area.right()-52)),
                  max(area.top()-52,min(point.y(),area.bottom()-52)))


def edge_dock_target(point, area):
    """48px slot; <=32px threshold; reference tie priority R,L,B,T."""
    slot = QRect(point+QPoint(28,28),QSize(48,48))
    distances = ((area.right()-slot.right(),'right'),(slot.left()-area.left(),'left'),
                 (area.bottom()-slot.bottom(),'bottom'),(slot.top()-area.top(),'top'))
    distance,edge = min(distances,key=lambda pair:pair[0])
    if distance > 32:
        return None
    target = QPoint(point)
    if edge == 'left': target.setX(area.left()-52)
    elif edge == 'right': target.setX(area.right()-52)
    elif edge == 'top': target.setY(area.top()-52)
    else: target.setY(area.bottom()-52)
    return target,edge


def next_day_midnight(now=None):
    value = QDateTime(now or QDateTime.currentDateTime()).addDays(1)
    value.setTime(QTime(0,0))
    return value.toMSecsSinceEpoch()


class DesktopPositionStore:
    def __init__(self, directory=None):
        from utils.settings import data_directory
        from utils.storage_policy import require_storage_path
        raw = Path(directory) if directory is not None else data_directory()
        root = require_storage_path(raw, '桌面工具位置')
        self.path = root / 'desktop_state.json'

    def _read(self):
        try:
            value = json.loads(self.path.read_text(encoding='utf-8'))
            return value if isinstance(value,dict) else {}
        except (OSError,ValueError):
            return {}

    def _write(self,values):
        self.path.parent.mkdir(parents=True,exist_ok=True)
        temporary = self.path.with_suffix('.json.tmp')
        temporary.write_text(json.dumps(values),encoding='utf-8')
        temporary.replace(self.path)

    def hidden_until(self):
        value = self._read().get('hidden_until_ms',0)
        return value if type(value) is int and 0 < value < 2**63 else 0

    def set_hidden_until(self,deadline):
        values = self._read()
        if deadline:
            values['hidden_until_ms'] = int(deadline)
        else:
            values.pop('hidden_until_ms',None)
        self._write(values)

    def load(self, mode):
        try:
            value = self._read().get(str(mode))
            if isinstance(value, list) and len(value) == 2 and all(type(n) is int and abs(n) < 1_000_000 for n in value):
                return QPoint(*value)
        except (OSError, ValueError, TypeError):
            pass
        return None

    def save(self, mode, point):
        values = self._read()
        values[str(mode)] = [point.x(), point.y()]
        self._write(values)


def desktop_environment(screen_name, excluded=(), screen_origin=None):
    """Read-only native state. No UI text, hooks, input injection or activation."""
    import ctypes
    from ctypes import wintypes
    import os
    from core.windows import user32, native_displays
    from core.window_inventory import snapshot_windows
    if user32 is None:
        return False, ''
    displays = native_displays()
    target = displays.get(screen_name.casefold())
    if target is None and screen_origin is not None:
        matches = [rect for rect in displays.values() if (rect.x,rect.y) == screen_origin]
        if len(matches) == 1:
            target = matches[0]
    if target is None:
        return False, ''
    fullscreen = any(w.pid != os.getpid() and w.rect == target and w.class_name not in ('Shell_TrayWnd', 'Shell_SecondaryTrayWnd')
                     for w in snapshot_windows(excluded))
    user32.GetForegroundWindow.restype = wintypes.HWND
    foreground = user32.GetForegroundWindow()
    pid = wintypes.DWORD()
    user32.GetWindowThreadProcessId(foreground, ctypes.byref(pid))
    if pid.value == os.getpid() or not pid.value:
        return fullscreen, ''
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
    kernel.QueryFullProcessImageNameW.restype = wintypes.BOOL
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel.CloseHandle.restype = wintypes.BOOL
    handle = kernel.OpenProcess(0x1000, False, pid.value)
    if not handle:
        return fullscreen, ''
    try:
        text = ctypes.create_unicode_buffer(32768)
        length = wintypes.DWORD(len(text))
        return fullscreen, text.value if kernel.QueryFullProcessImageNameW(handle, 0, text, ctypes.byref(length)) else ''
    finally:
        kernel.CloseHandle(handle)


def process_matches(path, patterns):
    normalized = path.replace('\\', '/').casefold()
    return bool(normalized) and any(item.strip().replace('\\', '/').casefold() in (normalized, normalized.rsplit('/', 1)[-1])
                                    for item in patterns.split(';') if item.strip())
