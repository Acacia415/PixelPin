"""Phase 4 clean-room scrolling long screenshot stitching engine & policies (#28)."""
from __future__ import annotations

from collections import deque
import ctypes
from ctypes import wintypes
from dataclasses import dataclass
from enum import IntEnum
import os
from typing import Protocol

import cv2
import numpy as np
from PySide6.QtGui import QImage

from core.geometry import PixelRect


class LongShotInitAction(IntEnum):
    DO_NOT_START_AUTO = 0
    VERTICAL = 1
    HORIZONTAL = 2
    SHOW_START_STOP = 3


VALID_LONG_SHOT_INIT_ACTIONS = frozenset(int(a) for a in LongShotInitAction)

# Strictly ordered per 0x140035f60 lines 1332-1349: 0, 3, 1, 2
LONG_SHOT_INIT_ACTION_CHOICES: tuple[tuple[str, int], ...] = (
    ("不自动开始截图", int(LongShotInitAction.DO_NOT_START_AUTO)),
    ("显示开始/停止按钮", int(LongShotInitAction.SHOW_START_STOP)),
    ("纵向长截图", int(LongShotInitAction.VERTICAL)),
    ("横向长截图", int(LongShotInitAction.HORIZONTAL)),
)


class ScrollDirection(IntEnum):
    VERTICAL = 0
    HORIZONTAL = 1


LONG_SHOT_DIRECTION_CHOICES: tuple[tuple[str, int], ...] = (
    ("纵向", int(ScrollDirection.VERTICAL)),
    ("横向", int(ScrollDirection.HORIZONTAL)),
)


class StitchStatus(IntEnum):
    REWIND_EXPANDED = 0
    FORWARD_EXPANDED = 1
    UNCHANGED_OR_IN_RANGE = 2
    MAX_LENGTH_REACHED = 3
    MATCH_FAILED = 4


SUPER_LONG_THRESHOLD_PX = 29000
DEFAULT_MAX_STITCH_LENGTH_PX = 30000
_SRCCOPY = 0x00CC0020


def grab_selection_region_win32(selection: PixelRect, max_pixels: int = 0) -> QImage:
    """Thread-safe Win32 GDI region BitBlt capturing ONLY `selection` instead of full 2K/4K screens."""
    if os.name != "nt" or selection.width <= 0 or selection.height <= 0:
        return QImage()
    w = int(selection.width)
    h = int(selection.height)
    if max_pixels > 0 and w * h > max_pixels:
        return QImage()

    class BITMAPINFOHEADER(ctypes.Structure):
        _fields_ = [
            ("biSize", wintypes.DWORD),
            ("biWidth", wintypes.LONG),
            ("biHeight", wintypes.LONG),
            ("biPlanes", wintypes.WORD),
            ("biBitCount", wintypes.WORD),
            ("biCompression", wintypes.DWORD),
            ("biSizeImage", wintypes.DWORD),
            ("biXPelsPerMeter", wintypes.LONG),
            ("biYPelsPerMeter", wintypes.LONG),
            ("biClrUsed", wintypes.DWORD),
            ("biClrImportant", wintypes.DWORD),
        ]

    try:
        user32 = ctypes.WinDLL("user32", use_last_error=True)
        gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
        user32.GetDC.argtypes = [wintypes.HWND]
        user32.GetDC.restype = wintypes.HDC
        user32.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]
        user32.ReleaseDC.restype = ctypes.c_int
        gdi32.CreateCompatibleDC.argtypes = [wintypes.HDC]
        gdi32.CreateCompatibleDC.restype = wintypes.HDC
        gdi32.DeleteDC.argtypes = [wintypes.HDC]
        gdi32.DeleteDC.restype = wintypes.BOOL
        gdi32.CreateDIBSection.argtypes = [
            wintypes.HDC,
            ctypes.POINTER(BITMAPINFOHEADER),
            wintypes.UINT,
            ctypes.POINTER(ctypes.c_void_p),
            wintypes.HANDLE,
            wintypes.DWORD,
        ]
        gdi32.CreateDIBSection.restype = wintypes.HBITMAP
        gdi32.SelectObject.argtypes = [wintypes.HDC, wintypes.HGDIOBJ]
        gdi32.SelectObject.restype = wintypes.HGDIOBJ
        gdi32.BitBlt.argtypes = [
            wintypes.HDC,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_int,
            wintypes.HDC,
            ctypes.c_int,
            ctypes.c_int,
            wintypes.DWORD,
        ]
        gdi32.BitBlt.restype = wintypes.BOOL
        gdi32.DeleteObject.argtypes = [wintypes.HGDIOBJ]
        gdi32.DeleteObject.restype = wintypes.BOOL

        screen_dc = user32.GetDC(None)
        if not screen_dc:
            return QImage()
        mem_dc = None
        dib = None
        old_obj = None
        try:
            mem_dc = gdi32.CreateCompatibleDC(screen_dc)
            if not mem_dc:
                return QImage()
            bmi = BITMAPINFOHEADER()
            bmi.biSize = ctypes.sizeof(BITMAPINFOHEADER)
            bmi.biWidth = w
            bmi.biHeight = -h  # Top-down BGRA scanlines matching Format_RGB32 on little-endian
            bmi.biPlanes = 1
            bmi.biBitCount = 32
            bmi.biCompression = 0  # BI_RGB
            bits = ctypes.c_void_p()
            dib = gdi32.CreateDIBSection(screen_dc, ctypes.byref(bmi), 0, ctypes.byref(bits), None, 0)
            if not dib or not bits.value:
                return QImage()
            old_obj = gdi32.SelectObject(mem_dc, dib)
            ok = gdi32.BitBlt(
                mem_dc,
                0,
                0,
                w,
                h,
                screen_dc,
                int(selection.x),
                int(selection.y),
                _SRCCOPY,
            )
            if not ok:
                return QImage()
            raw_bytes = ctypes.string_at(bits.value, w * h * 4)
            img = QImage(raw_bytes, w, h, w * 4, QImage.Format.Format_RGB32).copy()
            img.setDevicePixelRatio(1.0)
            return img
        finally:
            if mem_dc and old_obj:
                gdi32.SelectObject(mem_dc, old_obj)
            if dib:
                gdi32.DeleteObject(dib)
            if mem_dc:
                gdi32.DeleteDC(mem_dc)
            user32.ReleaseDC(None, screen_dc)
    except Exception:
        return QImage()


def compute_auto_scroll_step(logical_length: int) -> int:
    """5-tier adaptive wheel delta aligned with 0x14008c4e0 lines 368-382."""
    length = int(logical_length)
    if length < 300:
        return 25
    if length < 500:
        return 35
    if length < 700:
        return 45
    if length < 900:
        return 55
    return 65


def is_shift_key_down() -> bool:
    if os.name != "nt":
        return False
    try:
        return bool(ctypes.windll.user32.GetAsyncKeyState(0x10) & 0x8000)
    except Exception:
        return False


class ScrollInjector(Protocol):
    def scroll(self, *, vertical: bool, step: int) -> None: ...


class NoopScrollInjector:
    """Safe virtual scroll injector for offscreen tests."""

    def __init__(self) -> None:
        self.calls: list[tuple[bool, int]] = []

    def scroll(self, *, vertical: bool, step: int) -> None:
        self.calls.append((bool(vertical), int(step)))


class Win32WheelScrollInjector:
    """Windows native wheel scroll injector for real desktop auto-scroll sessions."""

    MOUSEEVENTF_WHEEL = 0x0800
    MOUSEEVENTF_HWHEEL = 0x01000

    def scroll(self, *, vertical: bool, step: int) -> None:
        if os.name != "nt":
            return
        delta = -abs(int(step)) if vertical else abs(int(step))
        flag = self.MOUSEEVENTF_WHEEL if vertical else self.MOUSEEVENTF_HWHEEL
        ctypes.windll.user32.mouse_event(flag, 0, 0, delta, 0)


def qimage_to_rgba_array(image: QImage) -> np.ndarray:
    if image.isNull() or image.width() <= 0 or image.height() <= 0:
        return np.empty((0, 0, 4), dtype=np.uint8)
    converted = image.convertToFormat(QImage.Format.Format_RGBA8888)
    w, h = converted.width(), converted.height()
    bpl = converted.bytesPerLine()
    ptr = converted.constBits()
    raw = np.frombuffer(ptr, dtype=np.uint8).reshape((h, bpl))
    return raw[:, : w * 4].reshape((h, w, 4)).copy()


def rgba_array_to_qimage(arr: np.ndarray, *, dpr: float = 1.0) -> QImage:
    if arr.size == 0 or arr.ndim != 3 or arr.shape[2] != 4:
        return QImage()
    contiguous = np.ascontiguousarray(arr, dtype=np.uint8)
    h, w, _ = contiguous.shape
    img = QImage(
        contiguous.data,
        w,
        h,
        w * 4,
        QImage.Format.Format_RGBA8888,
    ).copy()
    if dpr > 0:
        img.setDevicePixelRatio(float(dpr))
    return img


def _prepare_normalized_gray(rgba: np.ndarray) -> tuple[np.ndarray, float]:
    """Convert normalized vertical RGBA frame to <=512px wide grayscale (0x140274900)."""
    gray = cv2.cvtColor(rgba, cv2.COLOR_RGBA2GRAY)
    h, w = gray.shape[:2]
    if w > 512 and h > 0:
        scale_ratio = 512.0 / float(w)
        new_h = max(8, int(round(h * scale_ratio)))
        resized = cv2.resize(gray, (512, new_h), interpolation=cv2.INTER_AREA)
        return resized, float(h) / float(new_h)
    return gray, 1.0


def _detect_sticky_margins_and_activity(
    prev_gray: np.ndarray,
    curr_gray: np.ndarray,
) -> tuple[bool, int, int, np.ndarray]:
    """Identify static sticky top/bottom bars and build active texture mask."""
    diff = cv2.absdiff(prev_gray, curr_gray)
    changed_mask = diff > 6
    if float(np.mean(changed_mask)) < 0.012:
        return False, 0, 0, np.empty((0, 0), dtype=np.uint8)

    h, w = prev_gray.shape[:2]
    x_pad = max(1, int(w * 0.04)) if w > 16 else 0
    core_changed = changed_mask[:, x_pad : w - x_pad] if x_pad > 0 else changed_mask
    row_changed_ratio = np.mean(core_changed, axis=1)
    active_rows = np.flatnonzero(row_changed_ratio > 0.025)
    if active_rows.size == 0:
        return False, 0, 0, np.empty((0, 0), dtype=np.uint8)

    max_bar = int(h * 0.35)
    sticky_top = min(int(active_rows[0]), max_bar)
    sticky_bottom = min(int(h - 1 - active_rows[-1]), max_bar)
    if h - sticky_top - sticky_bottom < max(12, int(h * 0.25)):
        sticky_top = 0
        sticky_bottom = 0

    gx1 = cv2.Sobel(prev_gray, cv2.CV_16S, 1, 0, ksize=3)
    gy1 = cv2.Sobel(prev_gray, cv2.CV_16S, 0, 1, ksize=3)
    mag = np.minimum(255, np.abs(gx1) + np.abs(gy1)).astype(np.uint8)
    tex_mask = (mag > 12).astype(np.uint8)
    if sticky_top > 0:
        tex_mask[:sticky_top, :] = 0
    if sticky_bottom > 0:
        tex_mask[h - sticky_bottom :, :] = 0
    if x_pad > 0:
        tex_mask[:, :x_pad] = 0
        tex_mask[:, w - x_pad :] = 0
    if int(np.count_nonzero(tex_mask)) < max(16, int(h * w * 0.01)):
        tex_mask = np.ones_like(prev_gray, dtype=np.uint8)
        if sticky_top > 0:
            tex_mask[:sticky_top, :] = 0
        if sticky_bottom > 0:
            tex_mask[h - sticky_bottom :, :] = 0
    return True, sticky_top, sticky_bottom, tex_mask


def _fixed_cross_edges(prev: np.ndarray, curr: np.ndarray) -> tuple[int, int]:
    """Find reliably stationary material at the two cross-axis edges of a moving viewport."""
    diff = cv2.absdiff(prev, curr)
    height, width = diff.shape
    if height < 16 or width < 48:
        return 0, 0
    inset = width // 4
    activity = diff > 8
    center = activity[:, inset:width - inset]
    rows = np.mean(center, axis=1) >= 0.25
    if np.count_nonzero(rows) < 12:
        return 0, 0
    scores = np.mean(activity[rows], axis=0)
    texture = np.std(prev[rows], axis=0)
    if np.mean(scores[inset:width - inset]) < 0.35:
        return 0, 0

    def edge(values: np.ndarray, detail: np.ndarray) -> int:
        limit = width // 3
        moving = np.flatnonzero(values[:limit] >= 0.14)
        length = int(moving[0]) if moving.size else 0
        if (length >= 3 and np.mean(detail[:length]) > 1
                and np.mean(values[length:length + 8]) >= 0.35):
            return length

        # A scrollbar thumb moves within its track. Keep it separate from the solid rail test.
        narrow = min(18, max(4, width // 12))
        for length in range(narrow, 3, -1):
            if (np.mean(values[:length]) < 0.26
                    and np.max(values[:length]) >= 0.03
                    and values[length - 1] < 0.3
                    and np.mean(values[length:length + 6]) > 0.52):
                return length
        return 0

    return edge(scores, texture), edge(scores[::-1], texture[::-1])


def _mismatch_ratio_at_offset(
    prev_gray: np.ndarray,
    curr_gray: np.ndarray,
    mask: np.ndarray,
    offset: int,
    *,
    sticky_top: int = 0,
    sticky_bottom: int = 0,
) -> float:
    """Compute fraction of masked pixels where |I1 - I2| > 10 (matchImageFast 0x1402777f0)."""
    h = prev_gray.shape[0]
    y1_start = max(sticky_top, sticky_top + offset)
    y1_end = min(h - sticky_bottom, h - sticky_bottom + offset)
    if y1_end - y1_start < max(8, int(h * 0.15)):
        return 1.0
    y2_start = y1_start - offset
    y2_end = y1_end - offset

    sub1 = prev_gray[y1_start:y1_end]
    sub2 = curr_gray[y2_start:y2_end]
    sub_mask = (mask[y1_start:y1_end] > 0) | (mask[y2_start:y2_end] > 0)
    active_count = int(np.count_nonzero(sub_mask))
    if active_count < 16:
        diff_all = np.abs(sub1.astype(np.int16) - sub2.astype(np.int16))
        return float(np.mean(diff_all > 10))

    diff = np.abs(sub1.astype(np.int16) - sub2.astype(np.int16))
    mismatched = int(np.count_nonzero((diff > 10) & sub_mask))
    return float(mismatched) / float(active_count)


def detect_frame_displacement(
    prev_gray: np.ndarray,
    curr_gray: np.ndarray,
) -> tuple[int | None, int, int, float]:
    """Coarse-to-fine overlap displacement search (0x140278450)."""
    if prev_gray.shape != curr_gray.shape or prev_gray.size == 0:
        return None, 0, 0, 1.0

    changed, sticky_top, sticky_bottom, tex_mask = _detect_sticky_margins_and_activity(
        prev_gray,
        curr_gray,
    )
    if not changed:
        return 0, sticky_top, sticky_bottom, 0.0

    h, w = prev_gray.shape[:2]
    max_disp = int(h * 0.65)
    if max_disp < 2:
        return 0, sticky_top, sticky_bottom, 0.0

    coarse_w = min(w, 64)
    if coarse_w < w:
        c_prev = cv2.resize(prev_gray, (coarse_w, h), interpolation=cv2.INTER_AREA)
        c_curr = cv2.resize(curr_gray, (coarse_w, h), interpolation=cv2.INTER_AREA)
        c_mask = cv2.resize(tex_mask, (coarse_w, h), interpolation=cv2.INTER_NEAREST)
    else:
        c_prev, c_curr, c_mask = prev_gray, curr_gray, tex_mask

    step = 2 if h >= 80 else 1
    candidates: list[tuple[float, int]] = []
    for d in range(-max_disp, max_disp + 1, step):
        if d == 0:
            continue
        score = _mismatch_ratio_at_offset(
            c_prev,
            c_curr,
            c_mask,
            d,
            sticky_top=sticky_top,
            sticky_bottom=sticky_bottom,
        )
        candidates.append((score, d))

    if not candidates:
        return 0, sticky_top, sticky_bottom, 0.0

    candidates.sort(key=lambda item: (item[0], abs(item[1])))
    refined_offsets: set[int] = set()
    for _, base_d in candidates[:5]:
        for delta in range(-step - 1, step + 2):
            cand = base_d + delta
            if cand != 0 and -max_disp <= cand <= max_disp:
                refined_offsets.add(cand)

    best_score = 1.0
    best_d = 0
    for d in sorted(refined_offsets, key=abs):
        score = _mismatch_ratio_at_offset(
            prev_gray,
            curr_gray,
            tex_mask,
            d,
            sticky_top=sticky_top,
            sticky_bottom=sticky_bottom,
        )
        if score < best_score - 1e-6:
            best_score = score
            best_d = d

    zero_score = _mismatch_ratio_at_offset(
        prev_gray,
        curr_gray,
        tex_mask,
        0,
        sticky_top=sticky_top,
        sticky_bottom=sticky_bottom,
    )
    if zero_score <= best_score and zero_score < 0.03:
        return 0, sticky_top, sticky_bottom, zero_score

    if best_score >= 0.30 or best_d == 0:
        return None, sticky_top, sticky_bottom, best_score
    return best_d, sticky_top, sticky_bottom, best_score


@dataclass(frozen=True)
class StitchStepOutcome:
    status: StitchStatus
    displacement_px: int
    total_length_px: int
    viewport_offset_px: int


@dataclass
class _StitchUndo:
    gray: np.ndarray
    changed_pixels: np.ndarray | None
    slice_of_new_canvas: slice
    restore_before_slice: bool
    viewport_offset: int
    frame_len: int
    dpr: float
    last_expand_dir: int
    crops: tuple[int, int]
    cross_trim: tuple[int, int]
    candidate_trim: tuple[int, int]

    @property
    def bytes(self) -> int:
        return self.gray.nbytes + (0 if self.changed_pixels is None else self.changed_pixels.nbytes)


class LongScreenshotStitcher:
    """Stateful scrolling stitcher supporting vertical/horizontal, sticky-bar removal, rewind & crop."""

    def __init__(
        self,
        *,
        direction: ScrollDirection = ScrollDirection.VERTICAL,
        max_length: int = DEFAULT_MAX_STITCH_LENGTH_PX,
        auto_crop_on_reverse: bool = False,
    ) -> None:
        self.direction = ScrollDirection(int(direction))
        self.max_length = max(200, int(max_length))
        self.auto_crop_on_reverse = bool(auto_crop_on_reverse)
        self._canvas: np.ndarray | None = None
        self._canvas_revision: int = 0
        self._prev_gray: np.ndarray | None = None
        self._scale_to_phys: float = 1.0
        self._frame_len: int = 0
        self._dpr: float = 1.0
        self.viewport_offset: int = 0
        self._last_expand_dir: int = 0
        self.crop_start_px: int = 0
        self.crop_end_px: int = 0
        self.cross_trim: tuple[int, int] = (0, 0)
        self._candidate_trim: tuple[int, int] = (0, 0)
        self._undo: deque[_StitchUndo] = deque()
        self._undo_bytes = 0

    def reset(self, *, direction: ScrollDirection | None = None) -> None:
        if direction is not None:
            self.direction = ScrollDirection(int(direction))
        self._canvas = None
        self._canvas_revision += 1
        self._prev_gray = None
        self._frame_len = 0
        self.viewport_offset = 0
        self._last_expand_dir = 0
        self.crop_start_px = 0
        self.crop_end_px = 0
        self.cross_trim = self._candidate_trim = (0, 0)
        self._undo.clear()
        self._undo_bytes = 0

    @property
    def can_undo(self) -> bool:
        return bool(self._undo)

    def _remember(
        self, *,
        previous_pixels: np.ndarray | None = None,
        keep_slice: slice = slice(None),
        restore_before_slice: bool = False,
    ) -> None:
        step = _StitchUndo(
            self._prev_gray, previous_pixels, keep_slice, restore_before_slice,
            self.viewport_offset, self._frame_len, self._dpr, self._last_expand_dir,
            (self.crop_start_px, self.crop_end_px), self.cross_trim, self._candidate_trim,
        )
        self._undo.append(step)
        self._undo_bytes += step.bytes
        while len(self._undo) > 20 or (len(self._undo) > 1 and self._undo_bytes > 64 * 1024**2):
            self._undo_bytes -= self._undo.popleft().bytes

    def undo_last_frame(self) -> bool:
        """Restore the previous accepted viewport, canvas seam, and crop geometry."""
        if not self._undo:
            return False
        step = self._undo.pop()
        self._undo_bytes -= step.bytes
        if step.changed_pixels is not None:
            kept = self._canvas[step.slice_of_new_canvas]
            segments = (step.changed_pixels, kept) if step.restore_before_slice else (kept, step.changed_pixels)
            self._canvas = np.concatenate(segments, axis=0)
        self._prev_gray = step.gray
        self.viewport_offset = step.viewport_offset
        self._frame_len = step.frame_len
        self._dpr = step.dpr
        self._last_expand_dir = step.last_expand_dir
        self.crop_start_px, self.crop_end_px = step.crops
        self.cross_trim = step.cross_trim
        self._candidate_trim = step.candidate_trim
        self._canvas_revision += 1
        return True

    def _update_cross_trim(self, detected: tuple[int, int], scale: float) -> None:
        candidate = tuple(round(edge * scale) for edge in detected)
        accepted = tuple(
            min(prior, latest) if latest and prior and abs(prior - latest) <= max(2, round(scale * 2)) else used
            for latest, prior, used in zip(candidate, self._candidate_trim, self.cross_trim)
        )
        self._candidate_trim = candidate
        if accepted != self.cross_trim:
            self.cross_trim = accepted
            self._canvas_revision += 1

    def _trim_cross_axis(self, canvas: np.ndarray) -> np.ndarray:
        left, right = self.cross_trim
        return canvas[:, left:canvas.shape[1] - right]

    def _normalize_frame(self, image: QImage) -> np.ndarray:
        rgba = qimage_to_rgba_array(image)
        if rgba.size == 0:
            return rgba
        if self.direction == ScrollDirection.HORIZONTAL:
            return np.swapaxes(rgba, 0, 1).copy()
        return rgba

    @property
    def canvas_revision(self) -> int:
        return self._canvas_revision

    @property
    def has_image(self) -> bool:
        return self._canvas is not None and self._canvas.size > 0

    @property
    def total_length(self) -> int:
        return 0 if self._canvas is None else int(self._canvas.shape[0])

    @property
    def cross_length(self) -> int:
        return 0 if self._canvas is None else int(self._canvas.shape[1] - sum(self.cross_trim))

    def stitched_dimensions(self) -> tuple[int, int]:
        if self._canvas is None:
            return (0, 0)
        eff_len = max(1, self.total_length - self.crop_start_px - self.crop_end_px)
        if self.direction == ScrollDirection.VERTICAL:
            return (self.cross_length, eff_len)
        return (eff_len, self.cross_length)

    def viewport_fraction(self) -> tuple[float, float]:
        total = self.total_length
        if total <= 0 or self._frame_len <= 0:
            return (0.0, 1.0)
        start = max(0.0, min(1.0, float(self.viewport_offset) / float(total)))
        end = max(start, min(1.0, float(self.viewport_offset + self._frame_len) / float(total)))
        return (start, end)

    def try_add_image(self, frame: QImage) -> StitchStepOutcome:
        norm = self._normalize_frame(frame)
        if norm.size == 0:
            return StitchStepOutcome(
                StitchStatus.MATCH_FAILED,
                0,
                self.total_length,
                self.viewport_offset,
            )

        dpr = float(frame.devicePixelRatio()) or 1.0

        curr_gray, scale_to_phys = _prepare_normalized_gray(norm)
        frame_len = int(norm.shape[0])

        if self._canvas is None or self._prev_gray is None or norm.shape[1] != self._canvas.shape[1]:
            self.reset()
            self._dpr = dpr
            self._canvas = norm.copy()
            self._canvas_revision += 1
            self._prev_gray = curr_gray
            self._scale_to_phys = scale_to_phys
            self._frame_len = frame_len
            self.viewport_offset = 0
            self._last_expand_dir = 0
            return StitchStepOutcome(
                StitchStatus.UNCHANGED_OR_IN_RANGE,
                0,
                self.total_length,
                0,
            )

        if curr_gray.shape != self._prev_gray.shape:
            return StitchStepOutcome(
                StitchStatus.MATCH_FAILED,
                0,
                self.total_length,
                self.viewport_offset,
            )

        edges = _fixed_cross_edges(self._prev_gray, curr_gray)
        left, right = edges
        body = slice(left, curr_gray.shape[1] - right)
        disp_scaled, sticky_top_s, _sticky_bot_s, _score = detect_frame_displacement(
            self._prev_gray[:, body],
            curr_gray[:, body],
        )
        if disp_scaled is None and (left or right):
            disp_scaled, sticky_top_s, _sticky_bot_s, _score = detect_frame_displacement(
                self._prev_gray, curr_gray
            )
            edges = (0, 0)
        if disp_scaled is None:
            return StitchStepOutcome(
                StitchStatus.MATCH_FAILED,
                0,
                self.total_length,
                self.viewport_offset,
            )

        disp_px = int(round(float(disp_scaled) * scale_to_phys))
        sticky_top_px = int(round(float(sticky_top_s) * scale_to_phys))
        if disp_px == 0:
            return StitchStepOutcome(
                StitchStatus.UNCHANGED_OR_IN_RANGE,
                0,
                self.total_length,
                self.viewport_offset,
            )

        if abs(disp_px) > int(frame_len * (2.0 / 3.0)):
            return StitchStepOutcome(
                StitchStatus.MATCH_FAILED,
                0,
                self.total_length,
                self.viewport_offset,
            )

        total_len = self.total_length
        new_offset = self.viewport_offset + disp_px
        new_end = new_offset + frame_len

        # Case A: Rewind or scroll within already stitched bounds.
        if 0 <= new_offset and new_end <= total_len:
            trim = (
                self.auto_crop_on_reverse and self._last_expand_dir == 1
                and disp_px < 0 and new_end < total_len
            )
            if trim:
                half = frame_len // 2
                write_pos = new_offset + half
                self._remember(previous_pixels=self._canvas[write_pos:].copy(),
                               keep_slice=slice(None, write_pos))
                cropped = self._canvas[:new_end].copy()
                cropped[write_pos:new_end] = norm[half:]
                self._canvas = cropped
                self._canvas_revision += 1
                self._clamp_crop_bounds()
            else:
                self._remember()
            self._prev_gray = curr_gray
            self._frame_len = frame_len
            self._dpr = dpr
            self.viewport_offset = new_offset
            self._update_cross_trim(edges, scale_to_phys)
            return StitchStepOutcome(
                StitchStatus.UNCHANGED_OR_IN_RANGE,
                disp_px,
                self.total_length,
                self.viewport_offset,
            )

        # Case B: Forward expansion (down / right) with Half-Frame Contact seam (0x1402746d0)
        if new_end > total_len:
            if new_end > self.max_length:
                return StitchStepOutcome(
                    StitchStatus.MAX_LENGTH_REACHED,
                    disp_px,
                    total_len,
                    self.viewport_offset,
                )
            overlap = max(0, total_len - new_offset)
            seam_in_frame = min(frame_len // 2, max(sticky_top_px, overlap // 2))
            seam_in_frame = max(0, min(frame_len - 1, seam_in_frame))
            write_pos = new_offset + seam_in_frame

            new_canvas = np.empty((new_end, norm.shape[1], 4), dtype=np.uint8)
            keep_old = min(total_len, write_pos)
            self._remember(previous_pixels=self._canvas[keep_old:].copy(),
                           keep_slice=slice(None, keep_old))
            if keep_old > 0:
                new_canvas[:keep_old] = self._canvas[:keep_old]
            new_canvas[write_pos:new_end] = norm[seam_in_frame:]

            self._canvas = new_canvas
            self._canvas_revision += 1
            self._prev_gray = curr_gray
            self._frame_len = frame_len
            self.viewport_offset = new_offset
            self._last_expand_dir = 1
            self._dpr = dpr
            self._update_cross_trim(edges, scale_to_phys)
            return StitchStepOutcome(
                StitchStatus.FORWARD_EXPANDED,
                disp_px,
                self.total_length,
                self.viewport_offset,
            )

        # Case C: Backward expansion above top / left
        prepend = -new_offset
        if total_len + prepend > self.max_length:
            return StitchStepOutcome(
                StitchStatus.MAX_LENGTH_REACHED,
                disp_px,
                total_len,
                self.viewport_offset,
            )
        overlap = max(0, frame_len - prepend)
        seam_in_frame = max(prepend, frame_len - max(1, overlap // 2))
        seam_in_frame = min(frame_len, seam_in_frame)

        new_canvas = np.empty((total_len + prepend, norm.shape[1], 4), dtype=np.uint8)
        new_canvas[:seam_in_frame] = norm[:seam_in_frame]
        old_tail_start = seam_in_frame - prepend
        self._remember(previous_pixels=self._canvas[:old_tail_start].copy(),
                       keep_slice=slice(seam_in_frame, None), restore_before_slice=True)
        new_canvas[seam_in_frame:] = self._canvas[old_tail_start:]

        self._canvas = new_canvas
        self._canvas_revision += 1
        self._prev_gray = curr_gray
        self._frame_len = frame_len
        self.viewport_offset = 0
        self._last_expand_dir = -1
        self._dpr = dpr
        self._update_cross_trim(edges, scale_to_phys)
        return StitchStepOutcome(
            StitchStatus.REWIND_EXPANDED,
            disp_px,
            self.total_length,
            self.viewport_offset,
        )

    def _clamp_crop_bounds(self) -> None:
        total = self.total_length
        if total <= 1:
            self.crop_start_px = 0
            self.crop_end_px = 0
            return
        self.crop_start_px = max(0, min(self.crop_start_px, total - 1))
        self.crop_end_px = max(0, min(self.crop_end_px, total - 1 - self.crop_start_px))

    def set_crop_offsets(self, start_px: int, end_px: int) -> None:
        self.crop_start_px = max(0, int(start_px))
        self.crop_end_px = max(0, int(end_px))
        self._clamp_crop_bounds()

    def export_preview_thumbnail(self, max_width: int = 164, max_height: int = 304) -> QImage:
        """Fast downsampled thumbnail for the 180x320 preview widget without full-canvas QImage copies."""
        if self._canvas is None or self._canvas.size == 0:
            return QImage()
        trimmed = self._trim_cross_axis(self._canvas)
        out_rgba = np.swapaxes(trimmed, 0, 1) if self.direction == ScrollDirection.HORIZONTAL else trimmed
        h, w = out_rgba.shape[:2]
        if h <= 0 or w <= 0:
            return QImage()
        scale = min(1.0, float(max_width) / float(w), float(max_height) / float(h))
        if scale < 1.0:
            tw = max(1, int(round(w * scale)))
            th = max(1, int(round(h * scale)))
            contiguous = np.ascontiguousarray(out_rgba, dtype=np.uint8)
            resized = cv2.resize(contiguous, (tw, th), interpolation=cv2.INTER_AREA)
            return rgba_array_to_qimage(resized, dpr=1.0)
        return rgba_array_to_qimage(out_rgba, dpr=1.0)

    def export_image(self, *, apply_crop: bool = True) -> QImage:
        if self._canvas is None or self._canvas.size == 0:
            return QImage()
        self._clamp_crop_bounds()
        if apply_crop and (self.crop_start_px > 0 or self.crop_end_px > 0):
            end_idx = self.total_length - self.crop_end_px
            sliced = self._canvas[self.crop_start_px : max(self.crop_start_px + 1, end_idx)]
        else:
            sliced = self._canvas
        sliced = self._trim_cross_axis(sliced)
        out_rgba = (
            np.swapaxes(sliced, 0, 1)
            if self.direction == ScrollDirection.HORIZONTAL
            else sliced
        )
        return rgba_array_to_qimage(out_rgba, dpr=self._dpr)
