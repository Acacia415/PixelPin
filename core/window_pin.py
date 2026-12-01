"""Clean-room Window Pin (`PinWindowWinRoi`) DWM thumbnail & 1px edge-hide guard (#65)."""
from __future__ import annotations

import ctypes
from ctypes import wintypes
from dataclasses import dataclass
from enum import IntEnum
import os
from typing import Protocol, Sequence

from PySide6.QtCore import QObject, QTimer, Signal
from PySide6.QtGui import QColor, QImage

from core.geometry import PixelRect


class SourceWindowState(IntEnum):
    """Aligned with `PinWindowRoiMap::SourceWindowState` (`0x140106d10`)."""

    ACTIVE = 0
    MINIMIZED = 1
    CLOSED = 2


@dataclass(frozen=True)
class DetectedWindowRoi:
    hwnd: int
    title: str
    window_rect: PixelRect
    visible_rect: PixelRect
    selected_screen_rect: PixelRect
    source_roi_rect: PixelRect


def compute_detected_window_roi(
    selection: PixelRect,
    *,
    hwnd: int,
    title: str,
    window_rect: PixelRect,
    visible_rect: PixelRect | None = None,
) -> DetectedWindowRoi | None:
    """Clip `selection` to `visible_rect` and compute `rcSource` relative to `window_rect` (`0x140333190`)."""
    if hwnd == 0:
        return None
    eff_vis = visible_rect if visible_rect is not None else window_rect
    inter = selection.intersection(eff_vis)
    if inter is None or inter.width <= 0 or inter.height <= 0:
        return None
    src_roi = PixelRect(
        inter.x - window_rect.x,
        inter.y - window_rect.y,
        inter.width,
        inter.height,
    )
    return DetectedWindowRoi(
        hwnd=int(hwnd),
        title=str(title or ""),
        window_rect=window_rect,
        visible_rect=eff_vis,
        selected_screen_rect=inter,
        source_roi_rect=src_roi,
    )


def compute_hidden_offscreen_position(
    window_rect: PixelRect,
    monitor_rect: PixelRect,
    virtual_desktop: PixelRect,
) -> tuple[int, int]:
    """Compute outer-edge 1px visible parking coordinates (`0x140333ed0`).

    Keeps exactly 1px inside the outer virtual-screen perimeter so Windows DWM
    continues live thumbnail composition without bleeding onto adjacent monitors.
    """
    vx, vy = virtual_desktop.x, virtual_desktop.y
    v_right, v_bottom = virtual_desktop.right, virtual_desktop.bottom
    win_w, win_h = window_rect.width, window_rect.height

    if monitor_rect.right == v_right:
        return (monitor_rect.right - 1, monitor_rect.y)
    if monitor_rect.x == vx:
        return (monitor_rect.x - win_w + 1, monitor_rect.y)
    if monitor_rect.bottom == v_bottom:
        return (monitor_rect.x, monitor_rect.bottom - 1)
    if monitor_rect.y == vy:
        return (monitor_rect.x, monitor_rect.y - win_h + 1)
    return (v_right - 1, vy)


class WindowPinBackend(Protocol):
    @property
    def uses_native_dwm_compositor(self) -> bool: ...

    def detect_window_at(
        self,
        selection: PixelRect,
        *,
        exclude_hwnds: Sequence[int] = (),
    ) -> DetectedWindowRoi | None: ...

    def register_thumbnail(self, dest_hwnd: int, src_hwnd: int) -> int | None: ...

    def update_thumbnail(
        self,
        thumb_handle: int,
        *,
        dest_rect: PixelRect,
        src_rect: PixelRect,
        visible: bool,
        opacity: int = 255,
    ) -> bool: ...

    def unregister_thumbnail(self, thumb_handle: int) -> None: ...

    def query_source_state(self, src_hwnd: int) -> SourceWindowState: ...

    def hide_source_window(self, src_hwnd: int) -> object | None: ...

    def restore_source_window(self, token: object) -> bool: ...

    def capture_roi_image(self, detected: DetectedWindowRoi) -> QImage: ...


@dataclass
class SimulatedWindowEntry:
    hwnd: int
    title: str
    window_rect: PixelRect
    visible_rect: PixelRect | None = None
    monitor_rect: PixelRect = PixelRect(0, 0, 1920, 1080)
    state: SourceWindowState = SourceWindowState.ACTIVE
    parked_pos: tuple[int, int] | None = None
    hidden_active: bool = False
    image: QImage | None = None


class InMemoryWindowPinBackend:
    """Zero-side-effect simulated backend for offscreen unit tests."""

    def __init__(
        self,
        windows: Sequence[SimulatedWindowEntry] = (),
        *,
        virtual_desktop: PixelRect = PixelRect(0, 0, 1920, 1080),
    ) -> None:
        self.virtual_desktop = virtual_desktop
        self.windows: dict[int, SimulatedWindowEntry] = {int(w.hwnd): w for w in windows}
        self._next_thumb_id = 100
        self.thumbnails: dict[int, dict[str, object]] = {}
        self.hide_calls: list[int] = []
        self.restore_calls: list[int] = []

    @property
    def uses_native_dwm_compositor(self) -> bool:
        return False

    def add_window(self, entry: SimulatedWindowEntry) -> None:
        self.windows[int(entry.hwnd)] = entry

    def detect_window_at(
        self,
        selection: PixelRect,
        *,
        exclude_hwnds: Sequence[int] = (),
    ) -> DetectedWindowRoi | None:
        excluded = {int(h) for h in exclude_hwnds}
        cx = selection.x + selection.width // 2
        cy = selection.y + selection.height // 2
        for hwnd, entry in self.windows.items():
            if hwnd in excluded or entry.state == SourceWindowState.CLOSED:
                continue
            vis = entry.visible_rect or entry.window_rect
            if vis.contains((cx, cy)) or vis.intersection(selection) is not None:
                return compute_detected_window_roi(
                    selection,
                    hwnd=hwnd,
                    title=entry.title,
                    window_rect=entry.window_rect,
                    visible_rect=vis,
                )
        return None

    def register_thumbnail(self, dest_hwnd: int, src_hwnd: int) -> int | None:
        if int(dest_hwnd) == int(src_hwnd):
            return None
        entry = self.windows.get(int(src_hwnd))
        if entry is None or entry.state == SourceWindowState.CLOSED:
            return None
        tid = self._next_thumb_id
        self._next_thumb_id += 1
        self.thumbnails[tid] = {
            "dest_hwnd": int(dest_hwnd),
            "src_hwnd": int(src_hwnd),
            "dest_rect": None,
            "src_rect": None,
            "visible": True,
            "opacity": 255,
        }
        return tid

    def update_thumbnail(
        self,
        thumb_handle: int,
        *,
        dest_rect: PixelRect,
        src_rect: PixelRect,
        visible: bool,
        opacity: int = 255,
    ) -> bool:
        rec = self.thumbnails.get(int(thumb_handle))
        if rec is None:
            return False
        rec.update(
            dest_rect=dest_rect,
            src_rect=src_rect,
            visible=bool(visible),
            opacity=int(opacity),
        )
        return True

    def unregister_thumbnail(self, thumb_handle: int) -> None:
        self.thumbnails.pop(int(thumb_handle), None)

    def query_source_state(self, src_hwnd: int) -> SourceWindowState:
        entry = self.windows.get(int(src_hwnd))
        if entry is None:
            return SourceWindowState.CLOSED
        return entry.state

    def hide_source_window(self, src_hwnd: int) -> object | None:
        entry = self.windows.get(int(src_hwnd))
        if entry is None or entry.state == SourceWindowState.CLOSED:
            return None
        orig_rect = entry.window_rect
        hx, hy = compute_hidden_offscreen_position(
            entry.window_rect,
            entry.monitor_rect,
            self.virtual_desktop,
        )
        entry.parked_pos = (hx, hy)
        entry.hidden_active = True
        self.hide_calls.append(int(src_hwnd))
        return (int(src_hwnd), orig_rect)

    def restore_source_window(self, token: object) -> bool:
        if not isinstance(token, tuple) or len(token) != 2:
            return False
        hwnd, orig_rect = token
        entry = self.windows.get(int(hwnd))
        self.restore_calls.append(int(hwnd))
        if entry is None:
            return False
        entry.window_rect = orig_rect
        entry.parked_pos = None
        entry.hidden_active = False
        return True

    def capture_roi_image(self, detected: DetectedWindowRoi) -> QImage:
        entry = self.windows.get(int(detected.hwnd))
        if entry is None or entry.state == SourceWindowState.CLOSED:
            return QImage()
        if entry.image is not None and not entry.image.isNull():
            roi = detected.source_roi_rect
            return entry.image.copy(roi.x, roi.y, roi.width, roi.height)
        img = QImage(
            detected.source_roi_rect.width,
            detected.source_roi_rect.height,
            QImage.Format.Format_ARGB32,
        )
        img.fill(QColor("#2563eb"))
        return img


class _POINT(ctypes.Structure):
    _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]


class _RECT(ctypes.Structure):
    _fields_ = [
        ("left", ctypes.c_long),
        ("top", ctypes.c_long),
        ("right", ctypes.c_long),
        ("bottom", ctypes.c_long),
    ]


class _MONITORINFO(ctypes.Structure):
    _fields_ = [
        ("cbSize", wintypes.DWORD),
        ("rcMonitor", _RECT),
        ("rcWork", _RECT),
        ("dwFlags", wintypes.DWORD),
    ]


class _WINDOWPLACEMENT(ctypes.Structure):
    _fields_ = [
        ("length", wintypes.UINT),
        ("flags", wintypes.UINT),
        ("showCmd", wintypes.UINT),
        ("ptMinPosition", _POINT),
        ("ptMaxPosition", _POINT),
        ("rcNormalPosition", _RECT),
    ]


class _DWM_THUMBNAIL_PROPERTIES(ctypes.Structure):
    _fields_ = [
        ("dwFlags", wintypes.DWORD),
        ("rcDestination", _RECT),
        ("rcSource", _RECT),
        ("opacity", ctypes.c_ubyte),
        ("fVisible", wintypes.BOOL),
        ("fSourceClientAreaOnly", wintypes.BOOL),
    ]


class _BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wintypes.DWORD),
        ("biWidth", ctypes.c_long),
        ("biHeight", ctypes.c_long),
        ("biPlanes", wintypes.WORD),
        ("biBitCount", wintypes.WORD),
        ("biCompression", wintypes.DWORD),
        ("biSizeImage", wintypes.DWORD),
        ("biXPelsPerMeter", ctypes.c_long),
        ("biYPelsPerMeter", ctypes.c_long),
        ("biClrUsed", wintypes.DWORD),
        ("biClrImportant", wintypes.DWORD),
    ]


@dataclass
class _Win32GuardToken:
    hwnd: int
    orig_style: int
    orig_exstyle: int
    orig_rect: PixelRect
    was_topmost: bool
    placement: _WINDOWPLACEMENT


class Win32DwmWindowPinBackend:
    """Native Win32 + DWM live window thumbnail backend (`0x140332830` / `0x140332ad0`)."""

    DWM_TNP_RECTDESTINATION = 0x01
    DWM_TNP_RECTSOURCE = 0x02
    DWM_TNP_OPACITY = 0x04
    DWM_TNP_VISIBLE = 0x08
    DWM_TNP_SOURCECLIENTAREAONLY = 0x10
    DWMWA_EXTENDED_FRAME_BOUNDS = 9
    GA_ROOT = 2
    GWL_STYLE = -16
    GWL_EXSTYLE = -20
    WS_MAXIMIZE = 0x01000000
    WS_EX_TOPMOST = 0x00000008
    WS_EX_TOOLWINDOW = 0x00000080
    WS_EX_APPWINDOW = 0x00040000
    SWP_NOACTIVATE = 0x0010
    SWP_FRAMECHANGED = 0x0020
    PW_RENDERFULLCONTENT = 0x00000002

    @property
    def uses_native_dwm_compositor(self) -> bool:
        return os.name == "nt"

    def detect_window_at(
        self,
        selection: PixelRect,
        *,
        exclude_hwnds: Sequence[int] = (),
    ) -> DetectedWindowRoi | None:
        if os.name != "nt":
            return None
        user32 = ctypes.windll.user32
        dwmapi = ctypes.windll.dwmapi
        excluded = {int(h) for h in exclude_hwnds if h}

        cx = selection.x + selection.width // 2
        cy = selection.y + selection.height // 2
        pt = _POINT(cx, cy)
        raw_hwnd = user32.WindowFromPoint(pt)
        if not raw_hwnd:
            return None
        root_hwnd = user32.GetAncestor(wintypes.HWND(raw_hwnd), self.GA_ROOT) or raw_hwnd
        hwnd_int = int(root_hwnd)
        if hwnd_int in excluded or not user32.IsWindow(wintypes.HWND(hwnd_int)):
            return None

        wrect = _RECT()
        if not user32.GetWindowRect(wintypes.HWND(hwnd_int), ctypes.byref(wrect)):
            return None
        if wrect.right <= wrect.left or wrect.bottom <= wrect.top:
            return None
        win_px = PixelRect(wrect.left, wrect.top, wrect.right - wrect.left, wrect.bottom - wrect.top)

        ext = _RECT()
        hr = dwmapi.DwmGetWindowAttribute(
            wintypes.HWND(hwnd_int),
            wintypes.DWORD(self.DWMWA_EXTENDED_FRAME_BOUNDS),
            ctypes.byref(ext),
            wintypes.DWORD(ctypes.sizeof(ext)),
        )
        if hr >= 0 and ext.right > ext.left and ext.bottom > ext.top:
            vis_px = PixelRect(ext.left, ext.top, ext.right - ext.left, ext.bottom - ext.top)
        else:
            vis_px = win_px

        length = user32.GetWindowTextLengthW(wintypes.HWND(hwnd_int))
        title = ""
        if length > 0:
            buf = ctypes.create_unicode_buffer(length + 1)
            user32.GetWindowTextW(wintypes.HWND(hwnd_int), buf, length + 1)
            title = buf.value

        return compute_detected_window_roi(
            selection,
            hwnd=hwnd_int,
            title=title,
            window_rect=win_px,
            visible_rect=vis_px,
        )

    def register_thumbnail(self, dest_hwnd: int, src_hwnd: int) -> int | None:
        if os.name != "nt" or int(dest_hwnd) == int(src_hwnd):
            return None
        dwmapi = ctypes.windll.dwmapi
        thumb = ctypes.c_void_p(0)
        hr = dwmapi.DwmRegisterThumbnail(
            wintypes.HWND(int(dest_hwnd)),
            wintypes.HWND(int(src_hwnd)),
            ctypes.byref(thumb),
        )
        if hr < 0 or not thumb.value:
            return None
        return int(thumb.value)

    def update_thumbnail(
        self,
        thumb_handle: int,
        *,
        dest_rect: PixelRect,
        src_rect: PixelRect,
        visible: bool,
        opacity: int = 255,
    ) -> bool:
        if os.name != "nt" or not thumb_handle:
            return False
        props = _DWM_THUMBNAIL_PROPERTIES()
        props.dwFlags = (
            self.DWM_TNP_RECTDESTINATION
            | self.DWM_TNP_RECTSOURCE
            | self.DWM_TNP_OPACITY
            | self.DWM_TNP_VISIBLE
            | self.DWM_TNP_SOURCECLIENTAREAONLY
        )
        props.rcDestination = _RECT(dest_rect.x, dest_rect.y, dest_rect.right, dest_rect.bottom)
        props.rcSource = _RECT(src_rect.x, src_rect.y, src_rect.right, src_rect.bottom)
        props.opacity = max(0, min(255, int(opacity)))
        props.fVisible = bool(visible)
        props.fSourceClientAreaOnly = False
        hr = ctypes.windll.dwmapi.DwmUpdateThumbnailProperties(
            ctypes.c_void_p(int(thumb_handle)),
            ctypes.byref(props),
        )
        return hr >= 0

    def unregister_thumbnail(self, thumb_handle: int) -> None:
        if os.name != "nt" or not thumb_handle:
            return
        ctypes.windll.dwmapi.DwmUnregisterThumbnail(ctypes.c_void_p(int(thumb_handle)))

    def query_source_state(self, src_hwnd: int) -> SourceWindowState:
        if os.name != "nt":
            return SourceWindowState.CLOSED
        user32 = ctypes.windll.user32
        h = wintypes.HWND(int(src_hwnd))
        if not user32.IsWindow(h):
            return SourceWindowState.CLOSED
        if user32.IsIconic(h):
            return SourceWindowState.MINIMIZED
        return SourceWindowState.ACTIVE

    def hide_source_window(self, src_hwnd: int) -> object | None:
        if os.name != "nt":
            return None
        user32 = ctypes.windll.user32
        h = wintypes.HWND(int(src_hwnd))
        if not user32.IsWindow(h):
            return None

        get_long = getattr(user32, "GetWindowLongPtrW", user32.GetWindowLongW)
        set_long = getattr(user32, "SetWindowLongPtrW", user32.SetWindowLongW)
        orig_style = int(get_long(h, self.GWL_STYLE))
        orig_exstyle = int(get_long(h, self.GWL_EXSTYLE))
        was_topmost = bool(orig_exstyle & self.WS_EX_TOPMOST)

        rc = _RECT()
        if not user32.GetWindowRect(h, ctypes.byref(rc)):
            return None
        orig_rect = PixelRect(rc.left, rc.top, max(1, rc.right - rc.left), max(1, rc.bottom - rc.top))

        wp = _WINDOWPLACEMENT()
        wp.length = ctypes.sizeof(_WINDOWPLACEMENT)
        if not user32.GetWindowPlacement(h, ctypes.byref(wp)):
            return None

        if orig_style & self.WS_MAXIMIZE:
            set_long(h, self.GWL_STYLE, ctypes.c_ssize_t(orig_style & ~self.WS_MAXIMIZE))
        hidden_exstyle = (orig_exstyle | self.WS_EX_TOOLWINDOW) & ~self.WS_EX_APPWINDOW
        set_long(h, self.GWL_EXSTYLE, ctypes.c_ssize_t(hidden_exstyle))

        vx = int(user32.GetSystemMetrics(0x4C))
        vy = int(user32.GetSystemMetrics(0x4D))
        vw = max(1, int(user32.GetSystemMetrics(0x4E)))
        vh = max(1, int(user32.GetSystemMetrics(0x4F)))
        virt = PixelRect(vx, vy, vw, vh)

        hmon = user32.MonitorFromWindow(h, 2)
        mi = _MONITORINFO()
        mi.cbSize = ctypes.sizeof(_MONITORINFO)
        if hmon and user32.GetMonitorInfoW(hmon, ctypes.byref(mi)):
            m_rc = mi.rcMonitor
            mon = PixelRect(
                m_rc.left,
                m_rc.top,
                max(1, m_rc.right - m_rc.left),
                max(1, m_rc.bottom - m_rc.top),
            )
        else:
            mon = virt

        hx, hy = compute_hidden_offscreen_position(orig_rect, mon, virt)
        ok = user32.SetWindowPos(
            h,
            wintypes.HWND(1),  # HWND_BOTTOM
            hx,
            hy,
            orig_rect.width,
            orig_rect.height,
            self.SWP_NOACTIVATE | self.SWP_FRAMECHANGED,
        )
        token = _Win32GuardToken(
            hwnd=int(src_hwnd),
            orig_style=orig_style,
            orig_exstyle=orig_exstyle,
            orig_rect=orig_rect,
            was_topmost=was_topmost,
            placement=wp,
        )
        if not ok:
            self.restore_source_window(token)
            return None
        return token

    def restore_source_window(self, token: object) -> bool:
        if os.name != "nt" or not isinstance(token, _Win32GuardToken):
            return False
        user32 = ctypes.windll.user32
        h = wintypes.HWND(int(token.hwnd))
        if not user32.IsWindow(h):
            return False
        set_long = getattr(user32, "SetWindowLongPtrW", user32.SetWindowLongW)
        set_long(h, self.GWL_STYLE, ctypes.c_ssize_t(token.orig_style))
        set_long(h, self.GWL_EXSTYLE, ctypes.c_ssize_t(token.orig_exstyle))
        z_order = -1 if token.was_topmost else -2
        r = token.orig_rect
        user32.SetWindowPos(
            h,
            wintypes.HWND(z_order),
            r.x,
            r.y,
            r.width,
            r.height,
            self.SWP_NOACTIVATE | self.SWP_FRAMECHANGED,
        )
        user32.SetWindowPlacement(h, ctypes.byref(token.placement))
        return True

    def capture_roi_image(self, detected: DetectedWindowRoi) -> QImage:
        if os.name != "nt":
            return QImage()
        user32 = ctypes.windll.user32
        gdi32 = ctypes.windll.gdi32
        h = wintypes.HWND(int(detected.hwnd))
        if not user32.IsWindow(h):
            return QImage()
        rc = _RECT()
        if not user32.GetWindowRect(h, ctypes.byref(rc)):
            return QImage()
        w = max(1, rc.right - rc.left)
        h_px = max(1, rc.bottom - rc.top)

        screen_dc = user32.GetDC(0)
        mem_dc = gdi32.CreateCompatibleDC(screen_dc)
        bmp = gdi32.CreateCompatibleBitmap(screen_dc, w, h_px)
        old_obj = gdi32.SelectObject(mem_dc, bmp)
        try:
            ok = user32.PrintWindow(h, mem_dc, self.PW_RENDERFULLCONTENT)
            if not ok:
                ok = user32.PrintWindow(h, mem_dc, 0)
            if not ok:
                return QImage()
            bmi = _BITMAPINFOHEADER()
            bmi.biSize = ctypes.sizeof(_BITMAPINFOHEADER)
            bmi.biWidth = w
            bmi.biHeight = -h_px
            bmi.biPlanes = 1
            bmi.biBitCount = 32
            bmi.biCompression = 0  # BI_RGB
            buf = ctypes.create_string_buffer(w * h_px * 4)
            lines = gdi32.GetDIBits(screen_dc, bmp, 0, h_px, buf, ctypes.byref(bmi), 0)
            if not lines:
                return QImage()
            full_img = QImage(buf.raw, w, h_px, w * 4, QImage.Format.Format_ARGB32).copy()
            roi = detected.source_roi_rect
            clipped = roi.intersection(PixelRect(0, 0, w, h_px))
            if clipped is None:
                return QImage()
            return full_img.copy(clipped.x, clipped.y, clipped.width, clipped.height)
        finally:
            gdi32.SelectObject(mem_dc, old_obj)
            gdi32.DeleteObject(bmp)
            gdi32.DeleteDC(mem_dc)
            user32.ReleaseDC(0, screen_dc)


class WindowRoiSession(QObject):
    """Live window ROI pin controller managing DWM thumbnail, 250ms polling & visibility guard."""

    stateChanged = Signal(int)  # SourceWindowState

    def __init__(
        self,
        detected: DetectedWindowRoi,
        backend: WindowPinBackend,
        *,
        hide_original: bool = False,
        parent: QObject | None = None,
    ) -> None:
        super().__init__(parent)
        self.detected = detected
        self.backend = backend
        self.hide_original = bool(hide_original)
        self._thumb_handle: int | None = None
        self._guard_token: object | None = None
        self._dest_rect: PixelRect | None = None
        self._state = SourceWindowState.ACTIVE
        self._stopped = False

        self._poll_timer = QTimer(self)
        self._poll_timer.setInterval(250)  # Aligned with 0x140332830 0xfa (250ms)
        self._poll_timer.timeout.connect(self.poll_status)

    @property
    def state(self) -> SourceWindowState:
        return self._state

    @property
    def source_title(self) -> str:
        return self.detected.title or "未命名窗口"

    @property
    def uses_native_dwm_compositor(self) -> bool:
        return bool(self.backend.uses_native_dwm_compositor and self._thumb_handle is not None)

    @property
    def is_original_hidden(self) -> bool:
        return self._guard_token is not None

    def start(self, dest_hwnd: int, initial_dest_rect: PixelRect) -> bool:
        if self._stopped:
            return False
        if self.hide_original and self._guard_token is None:
            token = self.backend.hide_source_window(self.detected.hwnd)
            if token is None:
                return False
            self._guard_token = token

        thumb = self.backend.register_thumbnail(int(dest_hwnd), self.detected.hwnd)
        if thumb is None:
            if self._guard_token is not None:
                self.backend.restore_source_window(self._guard_token)
                self._guard_token = None
            return False

        self._thumb_handle = thumb
        self._dest_rect = initial_dest_rect
        self.poll_status()
        self._sync_thumbnail_properties()
        self._poll_timer.start()
        return True

    def update_destination(self, dest_rect: PixelRect) -> None:
        if self._stopped:
            return
        self._dest_rect = dest_rect
        self._sync_thumbnail_properties()

    def _sync_thumbnail_properties(self) -> None:
        if self._thumb_handle is None or self._dest_rect is None:
            return
        self.backend.update_thumbnail(
            self._thumb_handle,
            dest_rect=self._dest_rect,
            src_rect=self.detected.source_roi_rect,
            visible=(self._state == SourceWindowState.ACTIVE),
            opacity=255,
        )

    def poll_status(self) -> SourceWindowState:
        if self._stopped:
            return self._state
        new_state = self.backend.query_source_state(self.detected.hwnd)
        if new_state != self._state:
            self._state = new_state
            self._sync_thumbnail_properties()
            self.stateChanged.emit(int(new_state))
            if new_state == SourceWindowState.CLOSED:
                self._poll_timer.stop()
                if self._thumb_handle is not None:
                    self.backend.unregister_thumbnail(self._thumb_handle)
                    self._thumb_handle = None
                self._guard_token = None
        return self._state

    def capture_current_image(self, fallback: QImage | None = None) -> QImage:
        grabbed = self.backend.capture_roi_image(self.detected)
        if not grabbed.isNull():
            return grabbed
        return fallback if fallback is not None else QImage()

    def stop(self) -> None:
        if self._stopped:
            return
        self._stopped = True
        self._poll_timer.stop()
        if self._thumb_handle is not None:
            self.backend.unregister_thumbnail(self._thumb_handle)
            self._thumb_handle = None
        if self._guard_token is not None:
            token = self._guard_token
            self._guard_token = None
            self.backend.restore_source_window(token)
