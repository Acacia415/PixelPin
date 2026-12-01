"""Phase 5 clean-room regional screen recording, key/mouse overlay, camera PiP & #71 QuickRecording."""
from __future__ import annotations

import ctypes
from dataclasses import dataclass
from enum import IntEnum
import os
from pathlib import Path
from queue import Empty, SimpleQueue
from threading import Event
import time
from typing import Callable, Protocol, Sequence
from uuid import UUID, uuid4

import cv2
import numpy as np
from PIL import Image
from PySide6.QtCore import QCoreApplication, QPointF, QRectF, Qt, QThread, QTimer
from PySide6.QtGui import QColor, QFont, QFontMetrics, QImage, QPainter, QPainterPath, QPen

from core.geometry import PixelRect
from core.save_paths import DEFAULT_RECORDING_TEMPLATE, formatted_output_path, replace_template_suffix
from core.save_service import reserve_output


RECORDING_FORMATS: tuple[str, ...] = ("mp4", "gif", "webp")
RECORDING_FORMAT_CHOICES: tuple[tuple[str, str], ...] = (
    ("MP4 视频", "mp4"),
    ("GIF 动图", "gif"),
    ("WebP 动图", "webp"),
)
RECORDING_FPS_VALUES: tuple[int, ...] = (15, 24, 30, 60)
RECORDING_FPS_CHOICES: tuple[tuple[str, int], ...] = tuple((f"{fps} FPS", fps) for fps in RECORDING_FPS_VALUES)


AUDIO_SAMPLE_RATE = 48000
AUDIO_CHANNELS = 2
_AUDIO_FRAME_BYTES = AUDIO_CHANNELS * 2


class RecordingExportCancelled(Exception):
    """The encoder was stopped before it published an output file."""


def _check_export_cancelled(cancel_event: Event | None) -> None:
    if cancel_event is not None and cancel_event.is_set():
        raise RecordingExportCancelled()


@dataclass(frozen=True)
class AudioPacket:
    """Signed 16-bit stereo PCM with an absolute monotonic start timestamp."""

    start_s: float
    pcm: bytes


class RecordingAudioSource(Protocol):
    def start(self) -> None: ...
    def read(self) -> tuple[AudioPacket, ...]: ...
    def close(self) -> None: ...


@dataclass(frozen=True)
class AudioEndpoint:
    name: str
    loopback: bool
    device_id: str | None = None


class _WaveFormat(ctypes.Structure):
    _pack_ = 1
    _fields_ = [
        ("format_tag", ctypes.c_uint16), ("channels", ctypes.c_uint16),
        ("sample_rate", ctypes.c_uint32), ("byte_rate", ctypes.c_uint32),
        ("block_align", ctypes.c_uint16), ("bits", ctypes.c_uint16),
        ("extra_size", ctypes.c_uint16),
    ]


class _PropertyKey(ctypes.Structure):
    _fields_ = [("fmtid", ctypes.c_ubyte * 16), ("pid", ctypes.c_uint32)]


class _PropertyValue(ctypes.Structure):
    _fields_ = [
        ("kind", ctypes.c_uint16), ("reserved", ctypes.c_uint16 * 3),
        ("value", ctypes.c_void_p), ("extra", ctypes.c_void_p),
    ]


_VOID = ctypes.c_void_p
_DWORD = ctypes.c_uint32
_UINT64 = ctypes.c_uint64


def _guid(value: str):
    return (ctypes.c_ubyte * 16).from_buffer_copy(UUID(value).bytes_le)


def _com_call(interface, index, args, *values, result=ctypes.c_long):
    table = ctypes.cast(interface, ctypes.POINTER(ctypes.POINTER(_VOID))).contents
    method = ctypes.WINFUNCTYPE(result, _VOID, *args)(table[index])
    return method(interface, *values)


def _require_hresult(code: int) -> None:
    if code < 0:
        raise OSError(f"WASAPI 0x{code & 0xffffffff:08X}")


def _release(interface):
    if interface:
        _com_call(interface, 2, (), result=ctypes.c_ulong)


def _device_enumerator(ole32):
    clsid = _guid("bcde0395-e52f-467c-8e3d-c4579291692e")
    iid = _guid("a95664d2-9614-4f35-a746-de8db63617e6")
    result = _VOID()
    call = ole32.CoCreateInstance
    call.argtypes = (_VOID, _VOID, _DWORD, _VOID, ctypes.POINTER(_VOID))
    call.restype = ctypes.c_long
    _require_hresult(call(ctypes.byref(clsid), None, 1, ctypes.byref(iid), ctypes.byref(result)))
    return result


def recording_audio_endpoints(loopback: bool) -> tuple[AudioEndpoint, ...]:
    """Enumerate active Windows render/capture endpoints for explicitly selected recording audio."""
    default = AudioEndpoint("系统默认设备", loopback)
    if os.name != "nt":
        return (default,)
    ole32 = ctypes.WinDLL("ole32")
    initialized = ole32.CoInitializeEx(None, 0)
    services = _VOID()
    devices = _VOID()
    choices = [default]
    try:
        # Qt may have initialized the UI thread as STA already.
        if initialized != -2147417850:
            _require_hresult(initialized)
        services = _device_enumerator(ole32)
        _require_hresult(_com_call(services, 3, (_DWORD, _DWORD, _VOID),
                                   0 if loopback else 1, 1, ctypes.byref(devices)))
        count = _DWORD()
        _require_hresult(_com_call(devices, 3, (_VOID,), ctypes.byref(count)))
        free = ole32.CoTaskMemFree
        free.argtypes = (_VOID,)
        for index in range(count.value):
            device, device_id, properties = _VOID(), _VOID(), _VOID()
            value = _PropertyValue()
            try:
                _require_hresult(_com_call(devices, 4, (_DWORD, _VOID), index, ctypes.byref(device)))
                _require_hresult(_com_call(device, 5, (_VOID,), ctypes.byref(device_id)))
                _require_hresult(_com_call(device, 4, (_DWORD, _VOID), 0, ctypes.byref(properties)))
                key = _PropertyKey(_guid("a45c254e-df1c-4efd-8020-67d146a850e0"), 14)
                _require_hresult(_com_call(properties, 5, (_VOID, _VOID), ctypes.byref(key), ctypes.byref(value)))
                if value.kind == 31 and value.value and device_id:
                    choices.append(AudioEndpoint(ctypes.wstring_at(value.value), loopback,
                                                 ctypes.wstring_at(device_id)))
            except OSError:
                continue
            finally:
                ole32.PropVariantClear(ctypes.byref(value))
                if device_id:
                    free(device_id)
                _release(properties)
                _release(device)
    except OSError:
        pass
    finally:
        _release(devices)
        _release(services)
        if initialized >= 0:
            ole32.CoUninitialize()
    return tuple(choices)


class WasapiRecordingSource:
    """Poll shared-mode IAudioCaptureClient on the owning background thread."""

    def __init__(self, endpoint: AudioEndpoint):
        self.endpoint = endpoint
        self._client = _VOID()
        self._capture = _VOID()
        self._ole32 = None

    def start(self) -> None:
        if os.name != "nt":
            raise OSError("当前系统缺少 WASAPI 录音设备")
        ole32 = ctypes.WinDLL("ole32")
        _require_hresult(ole32.CoInitializeEx(None, 0))
        self._ole32 = ole32
        enumerator, device = _VOID(), _VOID()
        try:
            enumerator = _device_enumerator(ole32)
            if self.endpoint.device_id is None:
                flow = 0 if self.endpoint.loopback else 1
                _require_hresult(_com_call(enumerator, 4, (_DWORD, _DWORD, _VOID),
                                           flow, 1, ctypes.byref(device)))
            else:
                _require_hresult(_com_call(enumerator, 5, (ctypes.c_wchar_p, _VOID),
                                           self.endpoint.device_id, ctypes.byref(device)))
            iid = _guid("1cb9ad4c-dbfa-4c32-b178-c2f568a703b2")
            _require_hresult(_com_call(device, 3, (_VOID, _DWORD, _VOID, _VOID),
                                       ctypes.byref(iid), 23, None, ctypes.byref(self._client)))
            fmt = _WaveFormat(1, AUDIO_CHANNELS, AUDIO_SAMPLE_RATE, AUDIO_SAMPLE_RATE * _AUDIO_FRAME_BYTES,
                              _AUDIO_FRAME_BYTES, 16, 0)
            flags = 0x88000000 | (0x00020000 if self.endpoint.loopback else 0)
            _require_hresult(_com_call(self._client, 3, (_DWORD, _DWORD, ctypes.c_int64,
                                                         ctypes.c_int64, _VOID, _VOID),
                                       0, flags, 1_000_000, 0, ctypes.byref(fmt), None))
            iid = _guid("c8adbd64-e71e-48a0-a4de-185c395cd317")
            _require_hresult(_com_call(self._client, 14, (_VOID, _VOID),
                                       ctypes.byref(iid), ctypes.byref(self._capture)))
            _require_hresult(_com_call(self._client, 10, ()))
        finally:
            _release(device)
            _release(enumerator)

    def read(self) -> tuple[AudioPacket, ...]:
        packets = []
        for _ in range(64):
            pending = _DWORD()
            _require_hresult(_com_call(self._capture, 5, (_VOID,), ctypes.byref(pending)))
            if not pending.value:
                break
            buffer, count, flags, position, qpc = _VOID(), _DWORD(), _DWORD(), _UINT64(), _UINT64()
            _require_hresult(_com_call(self._capture, 3, (_VOID,) * 5, ctypes.byref(buffer),
                                       ctypes.byref(count), ctypes.byref(flags), ctypes.byref(position),
                                       ctypes.byref(qpc)))
            try:
                size = count.value * _AUDIO_FRAME_BYTES
                pcm = bytes(size) if flags.value & 2 or not buffer else ctypes.string_at(buffer, size)
                if flags.value & 4 or not qpc.value:
                    timestamp = time.monotonic() - count.value / AUDIO_SAMPLE_RATE
                else:
                    timestamp = qpc.value / 10_000_000
                packets.append(AudioPacket(timestamp, pcm))
            finally:
                _require_hresult(_com_call(self._capture, 4, (_DWORD,), count.value))
        return tuple(packets)

    def close(self) -> None:
        if self._capture:
            _com_call(self._client, 11, ())
        _release(self._capture)
        _release(self._client)
        self._capture = self._client = _VOID()
        if self._ole32 is not None:
            self._ole32.CoUninitialize()
            self._ole32 = None


class _AudioCapture(QThread):
    def __init__(self, sources: Sequence[RecordingAudioSource]):
        super().__init__()
        self.sources = tuple(sources)
        self.tracks = [[] for _ in sources]
        self.warnings: SimpleQueue[str] = SimpleQueue()
        self._stop_requested = Event()
        self.paused = Event()

    def run(self):
        running = []
        try:
            for source, track in zip(self.sources, self.tracks):
                try:
                    source.start()
                    running.append((source, track))
                except (OSError, RuntimeError) as exc:
                    self.warnings.put(f"无法启用录音设备：{exc}")
            was_paused = False
            while running:
                paused = self.paused.is_set()
                for source, track in tuple(running):
                    try:
                        packets = source.read()
                        if not (paused and was_paused):
                            track.extend(packets)
                    except (OSError, RuntimeError) as exc:
                        self.warnings.put(f"录音设备已中断：{exc}")
                        running.remove((source, track))
                was_paused = paused
                if self._stop_requested.wait(0.012):
                    for source, track in running if not paused else ():
                        try:
                            track.extend(source.read())
                        except (OSError, RuntimeError):
                            pass
                    break
        finally:
            for source in self.sources:
                source.close()

    def finish(self):
        self._stop_requested.set()
        self.wait()


def mix_audio_packets(
    tracks: Sequence[Sequence[AudioPacket]], intervals: Sequence[tuple[float, float]],
    *, cancel_event: Event | None = None,
) -> bytes:
    """Mix stereo tracks only over active intervals, filling device gaps with silence."""
    if not any(tracks):
        return b""
    cuts = []
    frames = 0
    for start, end in intervals:
        count = max(0, round((end - start) * AUDIO_SAMPLE_RATE))
        if count:
            cuts.append((start, end, frames, count))
            frames += count
    mixed = np.zeros((frames, AUDIO_CHANNELS), dtype=np.int32)
    for track in tracks:
        for packet in track:
            _check_export_cancelled(cancel_event)
            count = len(packet.pcm) // _AUDIO_FRAME_BYTES
            if count == 0:
                continue
            values = np.frombuffer(packet.pcm, dtype="<i2", count=count * AUDIO_CHANNELS)
            values = values.reshape(count, AUDIO_CHANNELS)
            for start, end, offset, length in cuts:
                if packet.start_s >= end or packet.start_s + count / AUDIO_SAMPLE_RATE <= start:
                    continue
                index = round((packet.start_s - start) * AUDIO_SAMPLE_RATE)
                first = max(0, index)
                last = min(length, index + count)
                if last > first:
                    mixed[offset + first:offset + last] += values[first - index:last - index]
    np.clip(mixed, -32768, 32767, out=mixed)
    return mixed.astype("<i2").tobytes()


class RecordToolbarDisplayMode(IntEnum):
    """Aligned with `PixMovie.record.recordToolbarDisplayType` (`0x140034740` lines 214-228)."""

    ASK_EACH_TIME = 0
    ALWAYS_SHOW = 1
    ALWAYS_HIDE_IN_CAPTURE = 2


VALID_RECORD_TOOLBAR_MODES = frozenset(int(m) for m in RecordToolbarDisplayMode)
RECORD_TOOLBAR_DISPLAY_CHOICES: tuple[tuple[str, int], ...] = (
    ("每次询问", int(RecordToolbarDisplayMode.ASK_EACH_TIME)),
    ("始终显示", int(RecordToolbarDisplayMode.ALWAYS_SHOW)),
    ("在录制画面中隐藏", int(RecordToolbarDisplayMode.ALWAYS_HIDE_IN_CAPTURE)),
)


class CameraPipSize(IntEnum):
    SMALL = 0
    MEDIUM = 1
    LARGE = 2


CAMERA_PIP_DIAMETERS_PX: dict[int, int] = {
    int(CameraPipSize.SMALL): 96,
    int(CameraPipSize.MEDIUM): 144,
    int(CameraPipSize.LARGE): 200,
}
CAMERA_PIP_SIZE_CHOICES: tuple[tuple[str, int], ...] = (
    ("小", int(CameraPipSize.SMALL)),
    ("中", int(CameraPipSize.MEDIUM)),
    ("大", int(CameraPipSize.LARGE)),
)


class CameraPipCorner(IntEnum):
    BOTTOM_RIGHT = 0
    BOTTOM_LEFT = 1
    TOP_RIGHT = 2
    TOP_LEFT = 3


CAMERA_PIP_CORNER_CHOICES: tuple[tuple[str, int], ...] = (
    ("右下角", int(CameraPipCorner.BOTTOM_RIGHT)),
    ("左下角", int(CameraPipCorner.BOTTOM_LEFT)),
    ("右上角", int(CameraPipCorner.TOP_RIGHT)),
    ("左上角", int(CameraPipCorner.TOP_LEFT)),
)


@dataclass(frozen=True)
class MouseRippleEvent:
    """Mouse click ripple in selection-local physical coordinates."""

    local_x: float
    local_y: float
    button: str  # 'left' | 'right' | 'middle'
    timestamp_s: float


@dataclass
class KeyBubbleEntry:
    text: str
    created_at_s: float
    updated_at_s: float
    is_plain_char: bool


class KeyBubbleHistory:
    """Keystroke bubble queue matching `0x140034740` history count, keep time & char merge rules."""

    def __init__(
        self,
        *,
        max_history_count: int = 3,
        keep_time_s: int = 2,
        max_continue_char: int = 15,
    ) -> None:
        self.max_history_count = max(1, min(10, int(max_history_count)))
        self.keep_time_s = max(1, min(10, int(keep_time_s)))
        self.max_continue_char = max(1, min(50, int(max_continue_char)))
        self._entries: list[KeyBubbleEntry] = []

    def clear(self) -> None:
        self._entries.clear()

    def configure(
        self,
        *,
        max_history_count: int | None = None,
        keep_time_s: int | None = None,
        max_continue_char: int | None = None,
    ) -> None:
        if max_history_count is not None:
            self.max_history_count = max(1, min(10, int(max_history_count)))
        if keep_time_s is not None:
            self.keep_time_s = max(1, min(10, int(keep_time_s)))
        if max_continue_char is not None:
            self.max_continue_char = max(1, min(50, int(max_continue_char)))
        if len(self._entries) > self.max_history_count:
            del self._entries[: len(self._entries) - self.max_history_count]

    def push_key(self, label: str, *, is_plain_char: bool = False, now_s: float = 0.0) -> None:
        token = str(label)
        if not token:
            return
        self.prune(now_s)
        if (
            is_plain_char
            and len(token) == 1
            and self._entries
            and self._entries[-1].is_plain_char
            and (now_s - self._entries[-1].updated_at_s) <= float(self.keep_time_s)
            and len(self._entries[-1].text) < self.max_continue_char
        ):
            self._entries[-1].text += token
            self._entries[-1].updated_at_s = float(now_s)
            return

        self._entries.append(
            KeyBubbleEntry(
                text=token,
                created_at_s=float(now_s),
                updated_at_s=float(now_s),
                is_plain_char=bool(is_plain_char and len(token) == 1),
            )
        )
        if len(self._entries) > self.max_history_count:
            del self._entries[: len(self._entries) - self.max_history_count]

    def prune(self, now_s: float) -> None:
        ttl = float(self.keep_time_s)
        self._entries = [e for e in self._entries if (float(now_s) - e.updated_at_s) <= ttl]

    def active_bubbles(self, now_s: float) -> tuple[tuple[str, float], ...]:
        """Return `(text, opacity_0_to_1)` for currently visible bubbles."""
        self.prune(now_s)
        ttl = float(self.keep_time_s)
        result: list[tuple[str, float]] = []
        for entry in self._entries:
            age = max(0.0, float(now_s) - entry.updated_at_s)
            fade_window = min(0.45, ttl * 0.35)
            remaining = max(0.0, ttl - age)
            opacity = 1.0 if remaining >= fade_window else (remaining / max(0.05, fade_window))
            result.append((entry.text, max(0.1, min(1.0, opacity))))
        return tuple(result)


@dataclass(frozen=True)
class InputPollSnapshot:
    cursor_physical: tuple[int, int] | None = None
    pressed_buttons: frozenset[str] = frozenset()
    key_events: tuple[tuple[str, bool], ...] = ()  # (label, is_plain_char)


class InputEventProvider(Protocol):
    def poll(self) -> InputPollSnapshot: ...
    def close(self) -> None: ...


class NoopInputEventProvider:
    """Deterministic virtual input source for offscreen tests (zero OS side effects)."""

    def __init__(self) -> None:
        self._queue: list[InputPollSnapshot] = []
        self._last_cursor: tuple[int, int] | None = None

    def enqueue(self, snapshot: InputPollSnapshot) -> None:
        self._queue.append(snapshot)

    def poll(self) -> InputPollSnapshot:
        if self._queue:
            snap = self._queue.pop(0)
            if snap.cursor_physical is not None:
                self._last_cursor = snap.cursor_physical
            return snap
        return InputPollSnapshot(cursor_physical=self._last_cursor)

    def close(self) -> None:
        self._queue.clear()


class _POINT(ctypes.Structure):
    _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]


class Win32AsyncInputPoller:
    """Lightweight hook-free Win32 state poller for live desktop screen recording."""

    _MOUSE_VKS = ((0x01, "left"), (0x02, "right"), (0x04, "middle"))
    _SPECIAL_VKS = (
        (0x0D, "Enter"),
        (0x1B, "Esc"),
        (0x08, "Backspace"),
        (0x09, "Tab"),
        (0x20, "Space"),
        (0x2E, "Delete"),
        (0x25, "←"),
        (0x26, "↑"),
        (0x27, "→"),
        (0x28, "↓"),
    )

    def __init__(self) -> None:
        self._prev_down: set[int] = set()

    def poll(self) -> InputPollSnapshot:
        if os.name != "nt":
            return InputPollSnapshot()
        user32 = ctypes.windll.user32
        pt = _POINT()
        cursor: tuple[int, int] | None = None
        if user32.GetCursorPos(ctypes.byref(pt)):
            cursor = (int(pt.x), int(pt.y))

        pressed_btns: set[str] = set()
        for vk, name in self._MOUSE_VKS:
            if user32.GetAsyncKeyState(vk) & 0x8000:
                pressed_btns.add(name)

        ctrl = bool(user32.GetAsyncKeyState(0x11) & 0x8000)
        shift = bool(user32.GetAsyncKeyState(0x10) & 0x8000)
        alt = bool(user32.GetAsyncKeyState(0x12) & 0x8000)

        current_down: set[int] = set()
        events: list[tuple[str, bool]] = []

        # Alphanumeric keys 0-9, A-Z
        for vk in list(range(0x30, 0x3A)) + list(range(0x41, 0x5B)):
            if user32.GetAsyncKeyState(vk) & 0x8000:
                current_down.add(vk)
                if vk not in self._prev_down:
                    ch = chr(vk)
                    if not ctrl and not alt:
                        char_out = ch if shift else ch.lower()
                        events.append((char_out, True))
                    else:
                        mods = []
                        if ctrl:
                            mods.append("Ctrl")
                        if alt:
                            mods.append("Alt")
                        if shift:
                            mods.append("Shift")
                        mods.append(ch)
                        events.append(("+".join(mods), False))

        for vk, label in self._SPECIAL_VKS:
            if user32.GetAsyncKeyState(vk) & 0x8000:
                current_down.add(vk)
                if vk not in self._prev_down:
                    mods = []
                    if ctrl:
                        mods.append("Ctrl")
                    if alt:
                        mods.append("Alt")
                    if shift:
                        mods.append("Shift")
                    mods.append(label)
                    events.append(("+".join(mods), False))

        self._prev_down = current_down
        return InputPollSnapshot(
            cursor_physical=cursor,
            pressed_buttons=frozenset(pressed_btns),
            key_events=tuple(events),
        )

    def close(self) -> None:
        self._prev_down.clear()


class CameraFrameProvider(Protocol):
    def start(self) -> bool: ...
    def grab_frame(self) -> QImage | None: ...
    def stop(self) -> None: ...


class NullCameraProvider:
    """Safe no-hardware camera fallback for offscreen tests."""

    def start(self) -> bool:
        return False

    def grab_frame(self) -> QImage | None:
        return None

    def stop(self) -> None:
        pass


class SyntheticCameraProvider:
    """Deterministic camera frame generator for offline tests."""

    def __init__(self, frame: QImage | None = None) -> None:
        if frame is None:
            img = QImage(160, 160, QImage.Format.Format_RGBA8888)
            img.fill(QColor("#1e3a8a"))
            p = QPainter(img)
            p.setRenderHint(QPainter.RenderHint.Antialiasing)
            p.setBrush(QColor("#60a5fa"))
            p.setPen(Qt.PenStyle.NoPen)
            p.drawEllipse(QRectF(40, 36, 80, 80))
            p.end()
            self._frame = img
        else:
            self._frame = frame
        self._active = False

    def start(self) -> bool:
        self._active = True
        return True

    def grab_frame(self) -> QImage | None:
        return self._frame if self._active else None

    def stop(self) -> None:
        self._active = False


class OpenCvCameraProvider:
    """Local webcam reader via `cv2.VideoCapture` (`0x140118be0` clean-room equivalent)."""

    def __init__(self, device_index: int = 0) -> None:
        self.device_index = int(device_index)
        self._cap: cv2.VideoCapture | None = None

    def start(self) -> bool:
        self.stop()
        try:
            cap = (
                cv2.VideoCapture(self.device_index, cv2.CAP_DSHOW)
                if os.name == "nt"
                else cv2.VideoCapture(self.device_index)
            )
            if not cap.isOpened():
                cap.release()
                return False
            self._cap = cap
            return True
        except Exception:
            return False

    def grab_frame(self) -> QImage | None:
        if self._cap is None:
            return None
        try:
            ok, bgr = self._cap.read()
            if not ok or bgr is None or bgr.size == 0:
                return None
            rgb = cv2.cvtColor(bgr, cv2.COLOR_BGR2RGBA)
            h, w, _ = rgb.shape
            return QImage(rgb.data, w, h, w * 4, QImage.Format.Format_RGBA8888).copy()
        except Exception:
            return None

    def stop(self) -> None:
        if self._cap is not None:
            try:
                self._cap.release()
            except Exception:
                pass
            self._cap = None


_RIPPLE_COLORS: dict[str, QColor] = {
    "left": QColor("#3388ff"),
    "right": QColor("#f59e0b"),
    "middle": QColor("#10b981"),
}


def compute_camera_pip_rect(
    canvas_w: int,
    canvas_h: int,
    *,
    size_level: int = int(CameraPipSize.MEDIUM),
    corner: int = int(CameraPipCorner.BOTTOM_RIGHT),
    margin: int = 14,
) -> QRectF:
    max_allowed = max(36, int(min(canvas_w, canvas_h) * 0.42))
    diameter = min(max_allowed, CAMERA_PIP_DIAMETERS_PX.get(int(size_level), 144))
    c = int(corner)
    x = float(margin) if c in (int(CameraPipCorner.BOTTOM_LEFT), int(CameraPipCorner.TOP_LEFT)) else float(max(0, canvas_w - diameter - margin))
    y = float(margin) if c in (int(CameraPipCorner.TOP_LEFT), int(CameraPipCorner.TOP_RIGHT)) else float(max(0, canvas_h - diameter - margin))
    return QRectF(x, y, float(diameter), float(diameter))


def paint_camera_pip(
    painter: QPainter, rect: QRectF, image: QImage, *,
    mirrored: bool = False, border: str = "accent",
) -> None:
    painter.save()
    outline = QPainterPath()
    outline.addEllipse(rect)
    painter.setClipPath(outline)
    width, height = image.width(), image.height()
    side = min(width, height)
    square = image.copy((width - side) // 2, (height - side) // 2, side, side)
    if mirrored:
        square = square.flipped(Qt.Orientation.Horizontal)
    painter.drawImage(rect, square)
    painter.restore()
    if border != "none":
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.setPen(QPen(QColor(255, 255, 255, 235), 2.5))
        painter.drawEllipse(rect)
    if border == "accent":
        painter.setPen(QPen(QColor("#3388ff"), 1.2))
        painter.drawEllipse(rect.adjusted(-1.5, -1.5, 1.5, 1.5))


def render_recording_overlays(
    base_frame: QImage,
    *,
    now_s: float,
    cursor_local: tuple[float, float] | None = None,
    ripples: Sequence[MouseRippleEvent] = (),
    bubbles: Sequence[tuple[str, float]] = (),
    show_key_mouse: bool = True,
    simplify_mouse_animation: bool = False,
    camera_frame: QImage | None = None,
    camera_size_level: int = int(CameraPipSize.MEDIUM),
    camera_corner: int = int(CameraPipCorner.BOTTOM_RIGHT),
    ripple_duration_s: float = 0.42,
    camera_mirrored: bool = False,
    camera_border: str = "accent",
) -> QImage:
    """Composite mouse cursor/ripples, keystroke bubbles, and circular camera PiP onto a frame."""
    if base_frame.isNull():
        return QImage()
    canvas = base_frame.convertToFormat(QImage.Format.Format_RGBA8888).copy()
    w, h = canvas.width(), canvas.height()
    painter = QPainter(canvas)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)

    if show_key_mouse:
        for ev in ripples:
            age = float(now_s) - ev.timestamp_s
            if age < 0.0 or age > ripple_duration_s:
                continue
            progress = age / max(0.05, ripple_duration_s)
            base_col = _RIPPLE_COLORS.get(ev.button, _RIPPLE_COLORS["left"])
            if simplify_mouse_animation:
                radius = 14.0
                alpha = int(round(210 * (1.0 - progress * 0.5)))
            else:
                radius = 8.0 + 22.0 * progress
                alpha = int(round(220 * (1.0 - progress)))
            col = QColor(base_col)
            col.setAlpha(max(0, min(255, alpha)))
            pen = QPen(col, 2.6)
            painter.setPen(pen)
            fill = QColor(base_col)
            fill.setAlpha(max(0, min(90, alpha // 3)))
            painter.setBrush(fill)
            painter.drawEllipse(QPointF(ev.local_x, ev.local_y), radius, radius)

        if cursor_local is not None:
            cx, cy = cursor_local
            if 0.0 <= cx <= float(w) and 0.0 <= cy <= float(h):
                halo = QColor(255, 235, 59, 95)
                painter.setPen(Qt.PenStyle.NoPen)
                painter.setBrush(halo)
                painter.drawEllipse(QPointF(cx, cy), 10.0, 10.0)
                painter.setPen(QPen(QColor("#1f2937"), 1.5))
                painter.setBrush(QColor("#ffffff"))
                painter.drawEllipse(QPointF(cx, cy), 4.0, 4.0)

        if bubbles:
            font = QFont("Microsoft YaHei UI", 11, QFont.Weight.DemiBold)
            painter.setFont(font)
            fm = QFontMetrics(font)
            pad_x, pad_y, gap = 10, 5, 6
            box_sizes = [
                (
                    min(max(32, fm.horizontalAdvance(txt) + pad_x * 2), max(48, w - 20)),
                    fm.height() + pad_y * 2,
                    txt,
                    op,
                )
                for txt, op in bubbles
            ]
            total_w = sum(bw for bw, _, _, _ in box_sizes) + gap * max(0, len(box_sizes) - 1)
            cur_x = max(8.0, (float(w) - float(total_w)) / 2.0)
            row_h = box_sizes[0][1]
            y_top = max(6.0, float(h - row_h - 14))
            for bw, bh, txt, op in box_sizes:
                if cur_x + bw > w - 4 and cur_x > 10.0:
                    break
                painter.save()
                painter.setOpacity(op)
                rect = QRectF(cur_x, y_top, float(bw), float(bh))
                painter.setPen(QPen(QColor(255, 255, 255, 70), 1.0))
                painter.setBrush(QColor(24, 26, 31, 215))
                painter.drawRoundedRect(rect, 6.0, 6.0)
                painter.setPen(QColor("#ffffff"))
                elided = fm.elidedText(txt, Qt.TextElideMode.ElideLeft, max(16, int(bw - pad_x * 2)))
                painter.drawText(rect, Qt.AlignmentFlag.AlignCenter, elided)
                painter.restore()
                cur_x += bw + gap

    if camera_frame is not None and not camera_frame.isNull():
        pip_rect = compute_camera_pip_rect(
            w,
            h,
            size_level=camera_size_level,
            corner=camera_corner,
        )
        paint_camera_pip(painter, pip_rect, camera_frame, mirrored=camera_mirrored, border=camera_border)

    painter.end()
    return canvas


def _qimage_to_rgb_array(image: QImage) -> np.ndarray:
    conv = image.convertToFormat(QImage.Format.Format_RGBA8888)
    w, h = conv.width(), conv.height()
    bpl = conv.bytesPerLine()
    raw = np.frombuffer(conv.constBits(), dtype=np.uint8).reshape((h, bpl))
    rgba = raw[:, : w * 4].reshape((h, w, 4))
    return rgba[:, :, :3].copy()


def _gif_palette(frames: Sequence[Image.Image], cancel_event: Event | None) -> Image.Image:
    sample_count = min(len(frames), 24)
    sample = Image.new("RGB", (112 * 6, 72 * ((sample_count + 5) // 6)))
    for slot in range(sample_count):
        _check_export_cancelled(cancel_event)
        idx = round(slot * (len(frames) - 1) / max(1, sample_count - 1))
        thumb = frames[idx].resize((112, 72), Image.Resampling.BOX)
        sample.paste(thumb, ((slot % 6) * 112, (slot // 6) * 72))
    return sample.quantize(colors=256, method=Image.Quantize.MEDIANCUT)


def _encode_mp4_with_audio(
    frames: Sequence[QImage], durations_ms: Sequence[int], target: Path, fps: int, pcm: bytes,
    *, frame_encoded: Callable[[int], None], cancel_event: Event | None,
) -> None:
    """Feed custom PCM and aligned frame timestamps to Qt's bundled MP4 encoder."""
    from PySide6.QtCore import QByteArray, QEventLoop, QSize, QUrl
    from PySide6.QtMultimedia import (
        QAudioBuffer, QAudioBufferInput, QAudioFormat, QMediaCaptureSession,
        QMediaFormat, QMediaRecorder, QVideoFrame, QVideoFrameFormat, QVideoFrameInput,
    )
    from shiboken6 import delete

    if QCoreApplication.instance() is None:
        raise RuntimeError("录屏音轨编码需要 Qt 应用实例")
    first = frames[0]
    raw_size = first.size()
    width, height = raw_size.width(), raw_size.height()
    video_size = QSize(width + width % 2, height + height % 2)
    audio_fmt = QAudioFormat()
    audio_fmt.setSampleRate(AUDIO_SAMPLE_RATE)
    audio_fmt.setChannelCount(AUDIO_CHANNELS)
    audio_fmt.setSampleFormat(QAudioFormat.SampleFormat.Int16)
    container = QMediaFormat(QMediaFormat.FileFormat.MPEG4)
    container.setVideoCodec(QMediaFormat.VideoCodec.MPEG4)
    container.setAudioCodec(QMediaFormat.AudioCodec.AAC)

    session = QMediaCaptureSession()
    sound = QAudioBufferInput(audio_fmt)
    video_fmt = QVideoFrameFormat(video_size, QVideoFrameFormat.PixelFormat.Format_RGBA8888)
    video = QVideoFrameInput(video_fmt)
    recorder = QMediaRecorder()
    session.setAudioBufferInput(sound)
    session.setVideoFrameInput(video)
    session.setRecorder(recorder)
    recorder.setMediaFormat(container)
    recorder.setOutputLocation(QUrl.fromLocalFile(str(target)))
    recorder.setVideoFrameRate(fps)
    recorder.setVideoResolution(video_size)
    recorder.setQuality(QMediaRecorder.Quality.HighQuality)
    recorder.setAudioSampleRate(AUDIO_SAMPLE_RATE)
    recorder.setAudioChannelCount(AUDIO_CHANNELS)
    recorder.setAutoStop(True)

    default_duration = max(1, round(1000 / fps))
    timestamps = [0]
    for idx in range(len(frames)):
        duration = durations_ms[idx] if idx < len(durations_ms) else default_duration
        timestamps.append(timestamps[-1] + max(1, int(duration)) * 1000)
    total_audio_frames = round(timestamps[-1] * AUDIO_SAMPLE_RATE / 1_000_000)
    next_audio = 0
    next_video = 0
    video_done = audio_done = False
    errors = []
    loop = QEventLoop()
    timeout = QTimer()
    timeout.setSingleShot(True)
    cancel_timer = QTimer()
    cancel_timer.setInterval(25)

    def stop_if_cancelled():
        if cancel_event is not None and cancel_event.is_set():
            loop.quit()
            return True
        return False

    def feed_audio():
        nonlocal next_audio, audio_done
        if audio_done or errors or stop_if_cancelled():
            return
        while next_audio < total_audio_frames:
            if stop_if_cancelled():
                return
            count = min(4800, total_audio_frames - next_audio)
            start = next_audio * _AUDIO_FRAME_BYTES
            byte_count = count * _AUDIO_FRAME_BYTES
            chunk = pcm[start:start + byte_count].ljust(byte_count, b"\0")
            position_us = round(next_audio * 1_000_000 / AUDIO_SAMPLE_RATE)
            if not sound.sendAudioBuffer(QAudioBuffer(QByteArray(chunk), audio_fmt, position_us)):
                return
            next_audio += count
        audio_done = sound.sendAudioBuffer(QAudioBuffer())

    def feed_video():
        nonlocal next_video, video_done
        if video_done or errors or stop_if_cancelled():
            return
        while next_video < len(frames):
            if stop_if_cancelled():
                return
            image = frames[next_video].convertToFormat(QImage.Format.Format_RGBA8888)
            image.setDevicePixelRatio(1)
            if image.size() != raw_size:
                image = image.scaled(raw_size)
            if video_size != raw_size:
                padded = QImage(video_size, QImage.Format.Format_RGBA8888)
                padded.fill(Qt.GlobalColor.black)
                painter = QPainter(padded)
                painter.drawImage(0, 0, image)
                painter.end()
                image = padded
            frame = QVideoFrame(image)
            frame.setStartTime(timestamps[next_video])
            frame.setEndTime(timestamps[next_video + 1])
            if not video.sendVideoFrame(frame):
                return
            next_video += 1
            frame_encoded(next_video)
        video_done = video.sendVideoFrame(QVideoFrame())

    def fail(_code, message):
        errors.append(message)
        loop.quit()

    def state_changed(state):
        if state == QMediaRecorder.RecorderState.StoppedState:
            loop.quit()

    def timed_out():
        errors.append("录屏音轨编码超时")
        loop.quit()

    sound.readyToSendAudioBuffer.connect(feed_audio, Qt.ConnectionType.QueuedConnection)
    video.readyToSendVideoFrame.connect(feed_video, Qt.ConnectionType.QueuedConnection)
    recorder.recorderStateChanged.connect(state_changed)
    recorder.errorOccurred.connect(fail)
    timeout.timeout.connect(timed_out)
    cancel_timer.timeout.connect(stop_if_cancelled)
    try:
        _check_export_cancelled(cancel_event)
        recorder.record()
        if not errors:
            feed_audio()
            feed_video()
            _check_export_cancelled(cancel_event)
            if not errors and recorder.recorderState() != QMediaRecorder.RecorderState.StoppedState:
                timeout.start(8000 + 120 * len(frames))
                if cancel_event is not None:
                    cancel_timer.start()
                loop.exec()
        _check_export_cancelled(cancel_event)
        if errors or not (audio_done and video_done):
            raise RuntimeError(errors[0] if errors else "音视频编码器未完成")
    finally:
        cancel_timer.stop()
        timeout.stop()
        recorder.stop()
        delete(session)
        delete(recorder)
        delete(sound)
        delete(video)


def encode_frames_to_file(
    frames: Sequence[QImage],
    durations_ms: Sequence[int],
    output_path: Path,
    *,
    fmt: str | None = None,
    fps: int = 24,
    pcm: bytes = b"",
    progress_callback: Callable[[int, int], None] | None = None,
    cancel_event: Event | None = None,
) -> Path:
    """Atomically encode frames into MP4, animated GIF, or animated WebP on D: drive."""
    if not frames:
        raise ValueError("没有可导出的录制帧")
    from utils.storage_policy import require_storage_path
    target = require_storage_path(output_path, "录屏导出路径")
    ext = (fmt or target.suffix.lstrip(".") or "mp4").strip().lower()
    if ext not in RECORDING_FORMATS:
        raise ValueError(f"不支持的录屏格式：{ext}")
    if target.suffix.lower() != f".{ext}":
        target = target.with_suffix(f".{ext}")

    total = len(frames) * (2 if ext == "gif" else 1) + 1

    def report(done: int) -> None:
        if progress_callback is not None:
            progress_callback(done, total)

    _check_export_cancelled(cancel_event)
    target.parent.mkdir(parents=True, exist_ok=True)
    tmp_path = target.with_name(f".{target.stem}.{uuid4().hex}.rec_tmp.{ext}")

    try:
        report(0)
        _check_export_cancelled(cancel_event)
        if ext == "mp4" and pcm:
            _encode_mp4_with_audio(
                frames, durations_ms, tmp_path, max(1, int(fps)), pcm,
                frame_encoded=report, cancel_event=cancel_event,
            )
        elif ext == "mp4":
            rgb0 = _qimage_to_rgb_array(frames[0])
            h0, w0, _ = rgb0.shape
            even_w = w0 + (w0 % 2)
            even_h = h0 + (h0 % 2)
            eff_fps = float(max(1, min(120, int(fps))))

            writer: cv2.VideoWriter | None = None
            for fourcc_name in ("mp4v", "avc1"):
                cand = cv2.VideoWriter(
                    str(tmp_path),
                    cv2.VideoWriter_fourcc(*fourcc_name),
                    eff_fps,
                    (even_w, even_h),
                )
                if cand.isOpened():
                    writer = cand
                    break
                cand.release()
            if writer is None:
                raise RuntimeError("无法初始化 MP4 视频编码器")
            try:
                for index, img in enumerate(frames, 1):
                    _check_export_cancelled(cancel_event)
                    rgb = _qimage_to_rgb_array(img)
                    if rgb.shape[1] != w0 or rgb.shape[0] != h0:
                        rgb = cv2.resize(rgb, (w0, h0), interpolation=cv2.INTER_AREA)
                    if even_w != w0 or even_h != h0:
                        rgb = cv2.copyMakeBorder(
                            rgb,
                            0,
                            even_h - h0,
                            0,
                            even_w - w0,
                            cv2.BORDER_REPLICATE,
                        )
                    bgr = cv2.cvtColor(rgb, cv2.COLOR_RGB2BGR)
                    writer.write(bgr)
                    report(index)
            finally:
                writer.release()
        else:
            pil_frames: list[Image.Image] = []
            for index, img in enumerate(frames, 1):
                _check_export_cancelled(cancel_event)
                rgb = _qimage_to_rgb_array(img)
                pil_img = Image.fromarray(rgb, mode="RGB")
                pil_frames.append(pil_img)
                report(index)

            default_dur = max(16, int(round(1000.0 / max(1, int(fps)))))
            durs = [
                max(16, int(durations_ms[i])) if i < len(durations_ms) else default_dur
                for i in range(len(pil_frames))
            ]
            save_kwargs: dict[str, object] = {
                "save_all": True,
                "append_images": pil_frames[1:],
                "duration": durs if len(pil_frames) > 1 else durs[0],
                "loop": 0,
            }
            if ext == "gif":
                palette = _gif_palette(pil_frames, cancel_event)
                for index, frame in enumerate(pil_frames):
                    _check_export_cancelled(cancel_event)
                    pil_frames[index] = frame.quantize(palette=palette, dither=Image.Dither.NONE)
                    report(len(pil_frames) + index + 1)
                save_kwargs["append_images"] = pil_frames[1:]
                save_kwargs["optimize"] = False
                save_kwargs["palette"] = bytes(palette.getpalette())
            else:
                save_kwargs["quality"] = 88
            _check_export_cancelled(cancel_event)
            pil_frames[0].save(tmp_path, format=ext.upper(), **save_kwargs)

        _check_export_cancelled(cancel_event)
        if not tmp_path.is_file() or tmp_path.stat().st_size == 0:
            raise RuntimeError("编码输出文件为空")
        tmp_path.replace(target)
        report(total)
        return target
    except Exception:
        if tmp_path.exists():
            try:
                tmp_path.unlink()
            except OSError:
                pass
        raise


def resolve_quick_recording_output_path(
    settings,
    root: str | Path,
    *,
    fmt_override: str | None = None,
    variables: dict[str, str] | None = None,
    reserve: bool = True,
) -> Path:
    """Resolve `#71 QuickRecording` output path with conflict handling (`0x140127a00` + `0x140129880`)."""
    base_folder = Path(settings.capture_directory) if settings.capture_directory else Path(root) / "captures"
    raw_template = str(getattr(settings, "save_quick_recording_template", "") or "")
    chosen_fmt = (fmt_override or getattr(settings, "record_format", "mp4") or "mp4").strip().lower()
    if chosen_fmt not in RECORDING_FORMATS:
        chosen_fmt = "mp4"

    target = formatted_output_path(
        raw_template,
        base_folder,
        default_template=DEFAULT_RECORDING_TEMPLATE,
        default_ext=chosen_fmt,
        variables=variables,
    )
    if fmt_override:
        target = Path(
            replace_template_suffix(
                str(target),
                f".{chosen_fmt}",
                allowed_suffixes=(".mp4", ".gif", ".webp"),
            )
        ).resolve()
    if not reserve:
        return target
    conflict = int(getattr(settings, "save_quick_recording_conflict", 1))
    reserved, _created = reserve_output(target, conflict)
    return reserved


class ScreenRecordingEngine:
    """Stateful regional screen recording session managing frames, timeline, input & PiP overlays."""

    def __init__(
        self,
        selection: PixelRect,
        *,
        fps: int = 24,
        fmt: str = "mp4",
        show_key_mouse: bool = True,
        smooth_mouse_track: bool = True,
        simplify_mouse_animation: bool = False,
        keyboard_max_history: int = 3,
        keyboard_keep_time: int = 2,
        keyboard_max_continue_char: int = 15,
        camera_enabled: bool = False,
        camera_size_level: int = int(CameraPipSize.MEDIUM),
        camera_corner: int = int(CameraPipCorner.BOTTOM_RIGHT),
        max_frames: int = 3600,
        audio_sources: Sequence[RecordingAudioSource] = (),
        audio_warning: Callable[[str], None] | None = None,
        clock: Callable[[], float] = time.monotonic,
    ) -> None:
        self.selection = selection
        self.fps = int(fps) if int(fps) in RECORDING_FPS_VALUES else 24
        self.fmt = str(fmt).lower() if str(fmt).lower() in RECORDING_FORMATS else "mp4"
        self.show_key_mouse = bool(show_key_mouse)
        self.smooth_mouse_track = bool(smooth_mouse_track)
        self.simplify_mouse_animation = bool(simplify_mouse_animation)
        self.camera_enabled = bool(camera_enabled)
        self.camera_size_level = int(camera_size_level)
        self.camera_corner = int(camera_corner)
        self.max_frames = max(10, int(max_frames))
        self.camera_mirrored = False
        self.camera_border = "accent"
        self.audio_sources = tuple(audio_sources)
        self.audio_warning = audio_warning
        self.clock = clock
        self._capture: _AudioCapture | None = None
        self._audio_tracks: Sequence[Sequence[AudioPacket]] = ()
        self._intervals: list[tuple[float, float]] = []
        self._segment_start = 0.0
        self._ended_elapsed = 0.0
        self._explicit_frame_times = False
        self._estimated_bytes = 0.0
        self.last_export_warning = ""

        self.bubbles = KeyBubbleHistory(
            max_history_count=keyboard_max_history,
            keep_time_s=keyboard_keep_time,
            max_continue_char=keyboard_max_continue_char,
        )
        self._ripples: list[MouseRippleEvent] = []
        self._prev_buttons: frozenset[str] = frozenset()
        self._smoothed_cursor: tuple[float, float] | None = None

        self._frames: list[QImage] = []
        self._timestamps_s: list[float] = []
        self._recording = False
        self._paused = False
        self._start_mono: float = 0.0
        self._pause_started_mono: float = 0.0
        self._paused_accum_s: float = 0.0

    @property
    def is_recording(self) -> bool:
        return self._recording

    @property
    def is_paused(self) -> bool:
        return self._paused

    @property
    def frame_count(self) -> int:
        return len(self._frames)

    @property
    def elapsed_seconds(self) -> float:
        if not self._recording:
            return self._ended_elapsed
        now = self._pause_started_mono if self._paused else self.clock()
        return max(0.0, now - self._start_mono - self._paused_accum_s)

    @property
    def estimated_bytes(self) -> int:
        return round(self._estimated_bytes)

    def start(self, *, now_mono: float | None = None) -> None:
        self.reset()
        start = self.clock() if now_mono is None else float(now_mono)
        self._start_mono = self._segment_start = start
        self._pause_started_mono = 0.0
        self._paused_accum_s = 0.0
        self._recording = True
        if self.fmt == "mp4" and self.audio_sources:
            self._capture = _AudioCapture(self.audio_sources)
            self._capture.start()

    def pause(self, *, now_mono: float | None = None) -> None:
        if not self._recording or self._paused:
            return
        now = self.clock() if now_mono is None else float(now_mono)
        self._paused = True
        self._pause_started_mono = now
        self._intervals.append((self._segment_start, now))
        if self._capture is not None:
            self._capture.paused.set()

    def resume(self, *, now_mono: float | None = None) -> None:
        if not self._recording or not self._paused:
            return
        now = self.clock() if now_mono is None else float(now_mono)
        self._paused_accum_s += max(0.0, now - self._pause_started_mono)
        self._segment_start = now
        self._paused = False
        if self._capture is not None:
            self._capture.paused.clear()

    def stop(self, *, now_mono: float | None = None) -> None:
        if not self._recording:
            return
        now = self.clock() if now_mono is None else float(now_mono)
        if self._paused:
            now = self._pause_started_mono
        else:
            self._intervals.append((self._segment_start, now))
        self._ended_elapsed = max(0.0, now - self._start_mono - self._paused_accum_s)
        if self._explicit_frame_times and now_mono is None and self._timestamps_s:
            self._ended_elapsed = self._timestamps_s[-1]
        self._recording = self._paused = False
        if self._capture is not None:
            self._capture.finish()
            self._audio_tracks = self._capture.tracks
            self.poll_audio_warnings()
            self._capture = None

    def reset(self) -> None:
        self.stop()
        self._frames.clear()
        self._timestamps_s.clear()
        self._ripples.clear()
        self.bubbles.clear()
        self._prev_buttons = frozenset()
        self._smoothed_cursor = None
        self._audio_tracks = ()
        self._intervals.clear()
        self._ended_elapsed = 0.0
        self._estimated_bytes = 0.0
        self._explicit_frame_times = False
        self.last_export_warning = ""

    def poll_audio_warnings(self):
        if self._capture is None or self.audio_warning is None:
            return
        while True:
            try:
                message = self._capture.warnings.get_nowait()
            except Empty:
                break
            self.audio_warning(message)

    def audio_pcm(self, *, max_seconds: float | None = None, cancel_event: Event | None = None) -> bytes:
        intervals = self._intervals
        if max_seconds is not None:
            bounded = []
            remaining = max_seconds
            for start, end in intervals:
                end = min(end, start + remaining)
                if end > start:
                    bounded.append((start, end))
                    remaining -= end - start
                if remaining <= 0:
                    break
            intervals = bounded
        return mix_audio_packets(self._audio_tracks, intervals, cancel_event=cancel_event)

    def record_step(
        self,
        raw_frame: QImage,
        input_snapshot: InputPollSnapshot | None = None,
        camera_frame: QImage | None = None,
        *,
        timestamp_s: float | None = None,
    ) -> bool:
        if not self._recording or self._paused or raw_frame.isNull():
            return False
        if len(self._frames) >= self.max_frames:
            self.stop()
            return False

        self._explicit_frame_times |= timestamp_s is not None
        t_s = self.elapsed_seconds if timestamp_s is None else max(0.0, float(timestamp_s))
        snap = input_snapshot or InputPollSnapshot()

        cursor_local: tuple[float, float] | None = None
        if snap.cursor_physical is not None:
            lx = float(snap.cursor_physical[0] - self.selection.x)
            ly = float(snap.cursor_physical[1] - self.selection.y)
            if self.smooth_mouse_track and self._smoothed_cursor is not None:
                px, py = self._smoothed_cursor
                lx = px * 0.35 + lx * 0.65
                ly = py * 0.35 + ly * 0.65
            self._smoothed_cursor = (lx, ly)
            cursor_local = (lx, ly)

        new_buttons = snap.pressed_buttons - self._prev_buttons
        self._prev_buttons = snap.pressed_buttons
        if cursor_local is not None:
            cx, cy = cursor_local
            if 0.0 <= cx <= float(self.selection.width) and 0.0 <= cy <= float(self.selection.height):
                for btn in sorted(new_buttons):
                    self._ripples.append(MouseRippleEvent(cx, cy, btn, t_s))
        self._ripples = [r for r in self._ripples if (t_s - r.timestamp_s) <= 0.6]

        for label, is_plain in snap.key_events:
            self.bubbles.push_key(label, is_plain_char=is_plain, now_s=t_s)

        composited = render_recording_overlays(
            raw_frame,
            now_s=t_s,
            cursor_local=cursor_local,
            ripples=self._ripples,
            bubbles=self.bubbles.active_bubbles(t_s),
            show_key_mouse=self.show_key_mouse,
            simplify_mouse_animation=self.simplify_mouse_animation,
            camera_frame=camera_frame if self.camera_enabled else None,
            camera_size_level=self.camera_size_level,
            camera_corner=self.camera_corner,
            camera_mirrored=self.camera_mirrored,
            camera_border=self.camera_border,
        )
        # Estimate the compressed output from the captured pixels.
        bytes_per_pixel = {"mp4": 0.04, "gif": 0.28, "webp": 0.12}[self.fmt]
        self._estimated_bytes += composited.width() * composited.height() * bytes_per_pixel
        self._frames.append(composited)
        self._timestamps_s.append(t_s)
        return True

    def frame_durations_ms(self) -> list[int]:
        default_ms = max(16, int(round(1000.0 / max(1, self.fps))))
        n = len(self._timestamps_s)
        if n <= 1:
            return [default_ms] * n
        out: list[int] = []
        for i in range(n - 1):
            dt_ms = int(round((self._timestamps_s[i + 1] - self._timestamps_s[i]) * 1000.0))
            out.append(max(16, dt_ms if dt_ms > 0 else default_ms))
        tail = round((self.elapsed_seconds - self._timestamps_s[-1]) * 1000)
        out.append(max(default_ms, tail))
        return out

    def export_to_file(
        self, output_path: Path, *,
        fmt: str | None = None,
        progress_callback: Callable[[int, int], None] | None = None,
        cancel_event: Event | None = None,
    ) -> Path:
        target_format = fmt or self.fmt
        durations = self.frame_durations_ms()
        self.last_export_warning = ""
        reported = -1

        def report(done: int, total: int) -> None:
            nonlocal reported
            if progress_callback is not None and done > reported:
                reported = done
                progress_callback(done, total)

        _check_export_cancelled(cancel_event)
        if target_format == "mp4":
            pcm = self.audio_pcm(max_seconds=sum(durations) / 1000, cancel_event=cancel_event)
            if pcm:
                try:
                    return encode_frames_to_file(
                        self._frames, durations, output_path, fmt=target_format, fps=self.fps, pcm=pcm,
                        progress_callback=report, cancel_event=cancel_event,
                    )
                except (ImportError, RuntimeError) as exc:
                    _check_export_cancelled(cancel_event)
                    self.last_export_warning = f"录音编码不可用，已保留画面：{exc}"
        return encode_frames_to_file(
            self._frames, durations, output_path, fmt=target_format, fps=self.fps,
            progress_callback=report, cancel_event=cancel_event,
        )
