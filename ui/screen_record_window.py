"""Interactive Phase 5 Regional Screen Recording control window & circular camera PiP preview."""
from __future__ import annotations

import ctypes
from dataclasses import dataclass
import logging
import math
from pathlib import Path
from threading import Event
import time
from typing import Callable

from PySide6.QtCore import QObject, QRect, QRectF, QSignalBlocker, QThread, QTimer, Qt, Signal, Slot
from PySide6.QtGui import (
    QActionGroup, QCloseEvent, QColor, QFont, QImage, QKeyEvent, QKeySequence, QPainter, QPen,
    QShortcut,
)
from PySide6.QtWidgets import (
    QApplication,
    QComboBox,
    QHBoxLayout,
    QLabel,
    QMenu,
    QProgressBar,
    QToolButton,
    QWidget,
)

from core.geometry import PixelRect
from core.native_save_dialog import pick_recording_save_path, validate_save_selection
from core.save_service import reserve_output
from core.screen_recorder import (
    CAMERA_PIP_SIZE_CHOICES,
    RECORDING_FORMAT_CHOICES,
    RECORDING_FORMATS,
    RECORDING_FPS_CHOICES,
    AudioEndpoint,
    CameraFrameProvider,
    CameraPipCorner,
    CameraPipSize,
    InputEventProvider,
    NoopInputEventProvider,
    NullCameraProvider,
    OpenCvCameraProvider,
    RecordingAudioSource,
    RecordingExportCancelled,
    RecordToolbarDisplayMode,
    ScreenRecordingEngine,
    WasapiRecordingSource,
    Win32AsyncInputPoller,
    compute_camera_pip_rect,
    paint_camera_pip,
    recording_audio_endpoints,
    resolve_quick_recording_output_path,
)
from ui.capture_toolbar import capture_icon_button, set_capture_button_icon
from ui.glass import apply_native_backdrop, paint_glass
from utils.settings import Settings, data_directory


log = logging.getLogger(__name__)

def _windows_escape_down() -> bool:
    return bool(ctypes.windll.user32.GetAsyncKeyState(0x1B) & 0x8000)


@dataclass(frozen=True)
class _EncodeResult:
    path: Path | None = None
    size: int = 0
    error: str = ""


class _EncodeWorker(QObject):
    progressed = Signal(int, int)
    finished = Signal()

    def __init__(self, encoder, target: Path, fmt: str, conflict: int | None, cancel_event: Event):
        super().__init__()
        self.encoder = encoder
        self.target = target
        self.fmt = fmt
        self.conflict = conflict
        self.cancel_event = cancel_event
        self.result = _EncodeResult()

    @Slot()
    def run(self):
        target = self.target
        reservation = None
        try:
            if self.cancel_event.is_set():
                return
            if self.conflict is not None:
                target, reserved = reserve_output(target, self.conflict)
                if reserved:
                    info = target.stat()
                    reservation = (info.st_dev, info.st_ino)
            saved = self.encoder(
                target, fmt=self.fmt, progress_callback=self.progressed.emit,
                cancel_event=self.cancel_event,
            )
            self.result = _EncodeResult(saved, saved.stat().st_size)
        except RecordingExportCancelled:
            pass
        except Exception as exc:
            self.result = _EncodeResult(error=str(exc) or type(exc).__name__)
        finally:
            if reservation is not None and self.result.path is None:
                try:
                    info = target.stat()
                    if not info.st_size and (info.st_dev, info.st_ino) == reservation:
                        target.unlink()
                except OSError:
                    pass
            self.finished.emit()


_ACTIVE_ENCODERS = set()


class _EncodeJob(QObject):
    progressed = Signal(int, int, int)
    completed = Signal(int, object, str)

    def __init__(self, request_id, mode, encoder, target, fmt, conflict):
        super().__init__()
        self.request_id = request_id
        self.mode = mode
        self.cancel_event = Event()
        self._percent = -1
        self._thread = QThread(self)
        self.worker = _EncodeWorker(encoder, target, fmt, conflict, self.cancel_event)
        self.worker.moveToThread(self._thread)
        self._thread.started.connect(self.worker.run, Qt.ConnectionType.QueuedConnection)
        self.worker.progressed.connect(self._progress)
        self.worker.finished.connect(self._thread.quit, Qt.ConnectionType.DirectConnection)
        self._thread.finished.connect(self.worker.deleteLater)
        self._thread.finished.connect(self._finished, Qt.ConnectionType.QueuedConnection)
        QApplication.instance().aboutToQuit.connect(self.stop_and_wait)

    def start(self):
        _ACTIVE_ENCODERS.add(self)
        self._thread.start()

    def wait(self) -> None:
        self._thread.wait()

    @Slot(int, int)
    def _progress(self, done: int, total: int):
        if not self.cancel_event.is_set() and total > 0:
            percent = min(100, max(0, 100 * done // total))
            if percent > self._percent:
                self._percent = percent
                self.progressed.emit(self.request_id, done, total)

    @Slot()
    def _finished(self):
        # On Windows the thread can still be running native teardown when it emits finished.
        self.wait()
        app = QApplication.instance()
        if app is not None:
            app.aboutToQuit.disconnect(self.stop_and_wait)
        _ACTIVE_ENCODERS.discard(self)
        self.completed.emit(self.request_id, self.worker.result, self.mode)
        self.deleteLater()

    @Slot()
    def stop_and_wait(self):
        self.cancel_event.set()
        self.wait()


class RecordBorderOverlay(QWidget):
    """Click-through selection frame indicator outside the recorded region."""

    def __init__(self, target_logical_rect: QRect, accent_color: str = "#ff3388ff") -> None:
        super().__init__(None)
        self.setWindowFlags(
            Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.Tool
            | Qt.WindowType.WindowStaysOnTopHint
            | Qt.WindowType.WindowTransparentForInput
        )
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
        self.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, True)
        self._idle_color = QColor(accent_color)
        self._color = QColor(accent_color)
        self.countdown = 0
        pad = 4
        self.setGeometry(target_logical_rect.adjusted(-pad, -pad, pad, pad))
        self._outer_frame = QRectF(
            pad - 2.0,
            pad - 2.0,
            target_logical_rect.width() + 4.0,
            target_logical_rect.height() + 4.0,
        )

    def set_recording_state(self, *, recording: bool, paused: bool) -> None:
        if recording and paused:
            self._color = QColor("#f59e0b")
        elif recording:
            self._color = QColor("#ef4444")
        else:
            self._color = self._idle_color
        self.update()

    def paintEvent(self, _event) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setPen(QPen(self._color, 2.0, Qt.PenStyle.DashLine))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawRect(self._outer_frame)
        if self.countdown:
            center = self._outer_frame.center()
            badge = QRectF(center.x() - 28, center.y() - 28, 56, 56)
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor("#f7faff"))
            p.drawEllipse(badge)
            p.setPen(QColor("#2165b8"))
            p.setFont(QFont(self.font().family(), 22, QFont.Weight.DemiBold))
            p.drawText(badge, Qt.AlignmentFlag.AlignCenter, str(self.countdown))
        p.end()

    def set_countdown(self, remaining: int) -> None:
        self.countdown = remaining
        self.update()


class CameraOverlayWidget(QWidget):
    """Circular PiP preview widget aligned with `CameraOverlayWidget` (`0x140118be0`)."""

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setWindowFlags(
            Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.Tool
            | Qt.WindowType.WindowStaysOnTopHint
            | Qt.WindowType.WindowTransparentForInput
        )
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
        self.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, True)
        self._frame = QImage()
        self.mirrored = False
        self.border = "accent"
        self.resize(144, 144)

    def update_camera_frame(self, frame: QImage | None) -> None:
        self._frame = QImage() if frame is None else frame
        self.update()

    def paintEvent(self, _event) -> None:
        if self._frame.isNull():
            return
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        rect = QRectF(self.rect()).adjusted(2.0, 2.0, -2.0, -2.0)
        paint_camera_pip(p, rect, self._frame, mirrored=self.mirrored, border=self.border)
        p.end()


class ScreenRecordWindow(QWidget):
    """Floating screen recording action bar aligned with `ScreenRecordWindow` (`0x14012c4c0` / `0x140129880`)."""

    exported = Signal(object, str)  # (Path, mode: 'quick' | 'manual')
    cancelled = Signal()
    error = Signal(str)
    settingsChanged = Signal(object)

    def __init__(
        self,
        selection: PixelRect,
        settings: Settings,
        frame_grabber: Callable[[PixelRect], QImage],
        *,
        dpr: float = 1.0,
        input_provider: InputEventProvider | None = None,
        camera_provider: CameraFrameProvider | None = None,
        variables: dict[str, str] | None = None,
        audio_source_factory: Callable[[AudioEndpoint], RecordingAudioSource] | None = None,
        save_path_picker: Callable[..., Path | str | None] | None = None,
        encoder: Callable[..., Path] | None = None,
        escape_pressed: Callable[[], bool] | None = None,
        clock: Callable[[], float] = time.monotonic,
    ) -> None:
        super().__init__(None)
        self.setWindowFlags(
            Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.Tool
            | Qt.WindowType.WindowStaysOnTopHint
        )
        self.selection = selection
        self.settings = settings
        self._grabber = frame_grabber
        self._dpr = max(1.0, float(dpr))
        self._variables = dict(variables or {})
        self._closed = False
        self._ended_by_export = False
        self._last_saved_dir: str = ""
        self._clock = clock
        self.countdown_seconds = 0
        self._countdown_deadline: float | None = None
        self._saved_bytes: int | None = None
        self._exporting = False
        self._save_dialog_open = False
        self._encode_job: _EncodeJob | None = None
        self._encode_request = 0
        self._escape_held = False
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)

        app = QApplication.instance()
        is_offscreen = app is not None and app.platformName() == "offscreen"
        self._offscreen = is_offscreen
        self._save_path_picker = save_path_picker if is_offscreen else save_path_picker or pick_recording_save_path
        self._encoder = encoder
        self._wait_for_direct_export = is_offscreen and save_path_picker is None and encoder is None
        self._read_escape = escape_pressed
        self._windows_escape_poll = not is_offscreen and escape_pressed is None and hasattr(ctypes, "windll")
        if self._windows_escape_poll:
            self._read_escape = _windows_escape_down
        self._audio_source_factory = audio_source_factory if is_offscreen else audio_source_factory or WasapiRecordingSource
        self._audio_devices = {
            True: AudioEndpoint("系统默认设备", True),
            False: AudioEndpoint("系统默认设备", False),
        }
        self.input_provider: InputEventProvider = (
            input_provider
            if input_provider is not None
            else (NoopInputEventProvider() if is_offscreen else Win32AsyncInputPoller())
        )
        self.camera_provider: CameraFrameProvider = (
            camera_provider
            if camera_provider is not None
            else (NullCameraProvider() if is_offscreen else OpenCvCameraProvider())
        )

        self._logical_selection = QRect(
            int(round(selection.x / self._dpr)),
            int(round(selection.y / self._dpr)),
            max(1, int(round(selection.width / self._dpr))),
            max(1, int(round(selection.height / self._dpr))),
        )
        self.border_overlay = RecordBorderOverlay(self._logical_selection, settings.theme_color)
        self.camera_overlay = CameraOverlayWidget()

        self.engine = ScreenRecordingEngine(
            selection,
            fps=settings.record_fps,
            fmt=settings.record_format,
            show_key_mouse=settings.record_show_key_mouse,
            smooth_mouse_track=settings.record_smooth_mouse_track,
            simplify_mouse_animation=settings.record_simplify_mouse_animation,
            keyboard_max_history=settings.record_keyboard_max_history,
            keyboard_keep_time=settings.record_keyboard_keep_time,
            keyboard_max_continue_char=settings.record_keyboard_max_continue_char,
            camera_enabled=False,
            camera_size_level=int(CameraPipSize.MEDIUM),
            camera_corner=int(CameraPipCorner.BOTTOM_RIGHT),
            audio_warning=self.error.emit,
            clock=clock,
        )

        self._build_ui()

        self._timer = QTimer(self)
        self._sync_timer_interval()
        self._timer.timeout.connect(self.capture_tick)
        self._countdown_timer = QTimer(self)
        self._countdown_timer.setInterval(80)
        self._countdown_timer.timeout.connect(self._tick_countdown)
        self._escape_timer = QTimer(self)
        self._escape_timer.setInterval(25)
        self._escape_timer.timeout.connect(self._poll_escape)
        self._escape_shortcut = QShortcut(QKeySequence(Qt.Key.Key_Escape), self)
        self._escape_shortcut.setContext(Qt.ShortcutContext.WindowShortcut)
        self._escape_shortcut.setAutoRepeat(False)
        self._escape_shortcut.activated.connect(self._shortcut_escape)
        self._sync_record_options()

    def paintEvent(self, event):
        painter = QPainter(self)
        paint_glass(painter, self.rect(), self.settings.glass_effect, 9, card=True, dark=False)
        painter.end()

    def _sync_timer_interval(self) -> None:
        interval_ms = max(16, int(round(1000.0 / max(1, self.engine.fps))))
        self._timer.setInterval(interval_ms)

    def _build_ui(self) -> None:
        self.setStyleSheet(
            "QWidget { color:#202020; font-size:12px; }"
            "QMenu { background:#ffffff; border:1px solid #d4d8dd; }"
            "QPushButton { padding:4px 8px; border:1px solid #d4d8dd; border-radius:4px; background:#f8f9fa; }"
            "QPushButton:checked { background:#e6f0ff; border-color:#3388ff; color:#1d4ed8; }"
        )
        row = QHBoxLayout(self)
        row.setContentsMargins(8, 6, 8, 6)
        row.setSpacing(6)

        self.time_label = QLabel("00:00.0", self)
        self.time_label.setObjectName("PixRecordTimeLabel")
        row.addWidget(self.time_label)
        self.size_label = QLabel("0 B", self)
        self.size_label.setToolTip("录制中显示估算体积，保存后显示文件大小")
        row.addWidget(self.size_label)

        self.fps_combo = QComboBox(self)
        self.fps_combo.setObjectName("PixRecordFpsCombo")
        for label, val in RECORDING_FPS_CHOICES:
            self.fps_combo.addItem(label, val)
        self.fps_combo.setCurrentIndex(max(0, self.fps_combo.findData(self.engine.fps)))
        row.addWidget(self.fps_combo)

        self.format_combo = QComboBox(self)
        self.format_combo.setObjectName("RecordModeCombo")
        for label, code in RECORDING_FORMAT_CHOICES:
            self.format_combo.addItem(label, code)
        self.format_combo.setCurrentIndex(max(0, self.format_combo.findData(self.engine.fmt)))
        row.addWidget(self.format_combo)

        self.record_btn = capture_icon_button("record_start", "开始录制", self)
        self.record_btn.setObjectName("PixRecordButton")
        row.addWidget(self.record_btn)

        self.pause_btn = capture_icon_button("pause", "暂停", self)
        self.pause_btn.setObjectName("PixRecordPauseButton")
        self.pause_btn.setEnabled(False)
        row.addWidget(self.pause_btn)

        self.key_mouse_btn = capture_icon_button("keyboard", "键鼠显示", self)
        self.key_mouse_btn.setObjectName("KeyboardMouseCtrlButton")
        self.key_mouse_btn.setCheckable(True)
        self.key_mouse_btn.setChecked(self.engine.show_key_mouse)
        row.addWidget(self.key_mouse_btn)

        self.system_audio_btn = capture_icon_button("speaker", "系统声音", self)
        self.microphone_btn = capture_icon_button("mic", "麦克风", self)
        for button in (self.system_audio_btn, self.microphone_btn):
            button.setCheckable(True)
            row.addWidget(button)

        self.camera_btn = capture_icon_button("record", "摄像头", self)
        self.camera_btn.setObjectName("CameraCtrlButton")
        self.camera_btn.setCheckable(True)
        row.addWidget(self.camera_btn)

        self.camera_size_combo = QComboBox(self)
        for label, code in CAMERA_PIP_SIZE_CHOICES:
            self.camera_size_combo.addItem(label, code)
        self.camera_size_combo.setCurrentIndex(
            max(0, self.camera_size_combo.findData(self.engine.camera_size_level))
        )
        row.addWidget(self.camera_size_combo)

        self.options_button = QToolButton(self)
        set_capture_button_icon(self.options_button, "more", "录制选项")
        self.options_button.setPopupMode(QToolButton.ToolButtonPopupMode.InstantPopup)
        options = QMenu(self.options_button)
        self.options_button.setMenu(options)
        countdown = options.addMenu("开录倒计时")
        countdown_group = QActionGroup(countdown)
        for seconds in (0, 3, 5, 10):
            caption = f"{seconds} 秒" if seconds else "立即开始"
            action = countdown.addAction(caption)
            action.setCheckable(True)
            action.setChecked(seconds == self.countdown_seconds)
            countdown_group.addAction(action)
            action.triggered.connect(
                lambda _checked=False, value=seconds: setattr(self, "countdown_seconds", value)
            )
        mirror = options.addAction("水平镜像摄像头")
        mirror.setCheckable(True)
        mirror.toggled.connect(self.set_camera_mirrored)
        borders = options.addMenu("摄像头边框")
        border_group = QActionGroup(borders)
        for key, caption in (("accent", "双色描边"), ("white", "白色描边"), ("none", "无边框")):
            action = borders.addAction(caption)
            action.setCheckable(True)
            action.setChecked(key == self.engine.camera_border)
            border_group.addAction(action)
            action.triggered.connect(lambda _checked=False, value=key: self.set_camera_border(value))
        self._device_menus = {}
        for loopback, label in ((True, "系统声音设备"), (False, "麦克风设备")):
            menu = options.addMenu(label)
            menu.aboutToShow.connect(lambda source=loopback: self._populate_audio_menu(source))
            self._device_menus[loopback] = menu
        row.addWidget(self.options_button)

        self.rerecord_btn = capture_icon_button("refresh", "重录", self)
        self.rerecord_btn.setObjectName("ReRecordButton")
        self.rerecord_btn.setEnabled(False)
        row.addWidget(self.rerecord_btn)

        self.save_btn = capture_icon_button("save", "保存录制", self)
        self.save_btn.setEnabled(False)
        row.addWidget(self.save_btn)

        self.encode_progress = QProgressBar(self)
        self.encode_progress.setRange(0, 100)
        self.encode_progress.setMinimumWidth(155)
        self.encode_progress.hide()
        row.addWidget(self.encode_progress)

        self.cancel_encode_btn = capture_icon_button("stop", "取消转码", self)
        self.cancel_encode_btn.hide()
        row.addWidget(self.cancel_encode_btn)

        self.close_btn = capture_icon_button("cancel", "关闭", self)
        row.addWidget(self.close_btn)

        self.fps_combo.currentIndexChanged.connect(self._on_fps_changed)
        self.format_combo.currentIndexChanged.connect(self._on_format_changed)
        self.record_btn.clicked.connect(self.toggle_record_stop)
        self.pause_btn.clicked.connect(self.toggle_pause_resume)
        self.key_mouse_btn.toggled.connect(self._on_key_mouse_toggled)
        self.camera_btn.toggled.connect(self.set_camera_enabled)
        self.camera_size_combo.currentIndexChanged.connect(self._on_camera_size_changed)
        self.rerecord_btn.clicked.connect(self.rerecord)
        self.save_btn.clicked.connect(lambda: self.export_manual(background=True))
        self.cancel_encode_btn.clicked.connect(self.cancel_export)
        self.close_btn.clicked.connect(self.cancel)

    def show_session(self) -> None:
        if self._closed:
            return
        if self._read_escape is not None:
            self._escape_held = self._read_escape()
            self._escape_timer.start()
        self.border_overlay.show()
        self.adjustSize()
        self.move(self._logical_selection.x(), self._logical_selection.bottom() + 8)
        self.show()
        apply_native_backdrop(self, self.settings.glass_effect, dark=False)
        self.raise_()
        self.activateWindow()
        self.setFocus(Qt.FocusReason.ActiveWindowFocusReason)

    def apply_updated_settings(self, settings: Settings) -> None:
        self.settings = settings
        self.engine.smooth_mouse_track = bool(settings.record_smooth_mouse_track)
        self.engine.simplify_mouse_animation = bool(settings.record_simplify_mouse_animation)
        self.engine.bubbles.configure(
            max_history_count=settings.record_keyboard_max_history,
            keep_time_s=settings.record_keyboard_keep_time,
            max_continue_char=settings.record_keyboard_max_continue_char,
        )

    def _on_fps_changed(self, *_: object) -> None:
        if self.engine.is_recording or self._exporting or self._save_dialog_open:
            return
        fps = int(self.fps_combo.currentData() or 24)
        self.engine.fps = fps
        self._sync_timer_interval()

    def _on_format_changed(self, *_: object) -> None:
        if self.engine.is_recording or self._exporting or self._save_dialog_open:
            return
        fmt = str(self.format_combo.currentData() or "mp4")
        self.engine.fmt = fmt
        self._sync_record_options()

    def _populate_audio_menu(self, loopback: bool) -> None:
        menu = self._device_menus[loopback]
        menu.clear()
        if self._offscreen:
            devices = (AudioEndpoint("系统默认设备", loopback),)
        else:
            devices = recording_audio_endpoints(loopback)
        for endpoint in devices:
            action = menu.addAction(endpoint.name)
            action.setCheckable(True)
            action.setChecked(endpoint == self._audio_devices[loopback])
            action.triggered.connect(
                lambda _checked=False, selected=endpoint: self._select_audio_device(selected)
            )

    def _select_audio_device(self, endpoint: AudioEndpoint) -> None:
        self._audio_devices[endpoint.loopback] = endpoint
        button = self.system_audio_btn if endpoint.loopback else self.microphone_btn
        button.setToolTip(f"{button.accessibleName()} · {endpoint.name}")

    def _sync_record_options(self):
        busy = self._closed or self._exporting or self._save_dialog_open
        idle = not (busy or self.engine.is_recording or self._countdown_deadline is not None)
        has_recording = idle and self.engine.frame_count > 0
        supported_audio = self.engine.fmt == "mp4" and self._audio_source_factory is not None
        self.system_audio_btn.setEnabled(idle and supported_audio)
        self.microphone_btn.setEnabled(idle and supported_audio)
        for menu in self._device_menus.values():
            menu.setEnabled(supported_audio)
        self.format_combo.setEnabled(idle)
        self.fps_combo.setEnabled(idle)
        self.options_button.setEnabled(idle)
        self.record_btn.setEnabled(not busy)
        self.save_btn.setEnabled(has_recording)
        self.rerecord_btn.setEnabled(has_recording)

    def _on_key_mouse_toggled(self, enabled: bool) -> None:
        self.engine.show_key_mouse = bool(enabled)

    def _on_camera_size_changed(self, *_: object) -> None:
        lvl = int(self.camera_size_combo.currentData() or 1)
        self.engine.camera_size_level = lvl
        self._reposition_camera_overlay()

    def _reposition_camera_overlay(self) -> None:
        rect = compute_camera_pip_rect(
            self.selection.width, self.selection.height,
            size_level=self.engine.camera_size_level, corner=self.engine.camera_corner,
        )
        self.camera_overlay.resize(max(1, round(rect.width() / self._dpr)),
                                   max(1, round(rect.height() / self._dpr)))
        self.camera_overlay.move(self._logical_selection.x() + round(rect.x() / self._dpr),
                                 self._logical_selection.y() + round(rect.y() / self._dpr))

    def set_camera_mirrored(self, checked: bool) -> None:
        self.engine.camera_mirrored = self.camera_overlay.mirrored = bool(checked)
        self.camera_overlay.update()

    def set_camera_border(self, border: str) -> None:
        self.engine.camera_border = self.camera_overlay.border = border
        self.camera_overlay.update()

    def set_camera_enabled(self, enabled: bool) -> bool:
        want = bool(enabled)
        if not want:
            self.engine.camera_enabled = False
            self.camera_provider.stop()
            self.camera_overlay.hide()
            if self.camera_btn.isChecked():
                with QSignalBlocker(self.camera_btn):
                    self.camera_btn.setChecked(False)
            return False

        if not self.camera_provider.start():
            self.engine.camera_enabled = False
            self.camera_overlay.hide()
            with QSignalBlocker(self.camera_btn):
                self.camera_btn.setChecked(False)
            self.error.emit("未检测到可用的摄像头设备。")
            return False

        self.engine.camera_enabled = True
        self._reposition_camera_overlay()
        cam_img = self.camera_provider.grab_frame()
        if cam_img is not None and not cam_img.isNull():
            self.camera_overlay.update_camera_frame(cam_img)
            self.camera_overlay.show()
        return True

    def toggle_record_stop(self) -> None:
        if self._countdown_deadline is not None:
            self._cancel_countdown()
        elif self.engine.is_recording:
            self.stop_recording(background=True)
        else:
            self.start_recording()

    def start_recording(self) -> None:
        if (
            self._closed or self._exporting or self._save_dialog_open
            or self.engine.is_recording or self._countdown_deadline is not None
        ):
            return
        if self.countdown_seconds:
            self._countdown_deadline = self._clock() + self.countdown_seconds
            set_capture_button_icon(self.record_btn, "cancel", "取消倒计时")
            self._sync_record_options()
            self._tick_countdown()
            self._countdown_timer.start()
        else:
            self._begin_recording()

    def _tick_countdown(self):
        if self._countdown_deadline is None:
            return
        remaining = max(0, math.ceil(self._countdown_deadline - self._clock()))
        self.border_overlay.set_countdown(remaining)
        if remaining == 0:
            self._cancel_countdown()
            self._begin_recording()

    def _cancel_countdown(self):
        self._countdown_timer.stop()
        self._countdown_deadline = None
        self.border_overlay.set_countdown(0)
        set_capture_button_icon(self.record_btn, "record_start", "开始录制")
        self._sync_record_options()

    def _begin_recording(self):
        self._saved_bytes = None
        self.engine.audio_sources = ()
        if self.engine.fmt == "mp4" and self._audio_source_factory is not None:
            choices = ((True, self.system_audio_btn), (False, self.microphone_btn))
            self.engine.audio_sources = tuple(
                self._audio_source_factory(self._audio_devices[loopback])
                for loopback, button in choices if button.isChecked()
            )
        self.engine.start()
        self._sync_record_options()
        set_capture_button_icon(self.record_btn, "stop", "停止录制")
        self.pause_btn.setEnabled(True)
        set_capture_button_icon(self.pause_btn, "pause", "暂停")
        self.rerecord_btn.setEnabled(False)
        self.save_btn.setEnabled(False)
        self.border_overlay.set_recording_state(recording=True, paused=False)
        self._refresh_time_label()
        self.capture_tick()
        self._timer.start()

    def toggle_pause_resume(self) -> None:
        if not self.engine.is_recording:
            return
        if self.engine.is_paused:
            self.engine.resume()
            set_capture_button_icon(self.pause_btn, "pause", "暂停")
            self.border_overlay.set_recording_state(recording=True, paused=False)
        else:
            self.engine.pause()
            set_capture_button_icon(self.pause_btn, "play", "继续")
            self.border_overlay.set_recording_state(recording=True, paused=True)
        self._refresh_time_label()

    def stop_recording(self, *, background: bool = False) -> Path | None:
        if self._countdown_deadline is not None:
            self._cancel_countdown()
        if not self.engine.is_recording:
            return None
        self._timer.stop()
        self.engine.stop()
        self._sync_record_options()
        self._refresh_time_label()
        set_capture_button_icon(self.record_btn, "record_start", "开始录制")
        self.pause_btn.setEnabled(False)
        set_capture_button_icon(self.pause_btn, "pause", "暂停")
        self.border_overlay.set_recording_state(recording=False, paused=False)
        if self.engine.frame_count == 0:
            return None
        if self.settings.save_quick_recording_enabled:
            return self._export_quick_recording(background=background)
        return self.export_manual(background=background)

    def rerecord(self) -> None:
        if self._closed or self._exporting or self._save_dialog_open:
            return
        self._timer.stop()
        self.engine.reset()
        self._saved_bytes = None
        self._refresh_time_label()
        self.save_btn.setEnabled(False)
        self.rerecord_btn.setEnabled(False)
        self.start_recording()

    def capture_tick(self, *, timestamp_s: float | None = None) -> bool:
        if self._closed or not self.engine.is_recording or self.engine.is_paused:
            return False

        self.engine.poll_audio_warnings()
        hide_bar = (
            int(self.settings.record_toolbar_display_mode)
            == int(RecordToolbarDisplayMode.ALWAYS_HIDE_IN_CAPTURE)
            and self.isVisible()
            and self.geometry().intersects(self._logical_selection)
        )
        cam_visible = self.camera_overlay.isVisible()
        if hide_bar:
            self.hide()
        if cam_visible:
            self.camera_overlay.hide()
        try:
            raw_frame = self._grabber(self.selection)
        finally:
            if hide_bar and not self._closed:
                self.show()
            if cam_visible and not self._closed and self.engine.camera_enabled:
                self.camera_overlay.show()

        if raw_frame.isNull():
            return False

        snap = self.input_provider.poll()
        cam_frame = self.camera_provider.grab_frame() if self.engine.camera_enabled else None
        if cam_frame is not None and not cam_frame.isNull():
            self.camera_overlay.update_camera_frame(cam_frame)

        ok = self.engine.record_step(
            raw_frame,
            snap,
            cam_frame,
            timestamp_s=timestamp_s,
        )
        self._refresh_time_label()
        if self.engine.frame_count >= self.engine.max_frames:
            self.stop_recording(background=True)
        return ok

    def _refresh_time_label(self) -> None:
        secs = self.engine.elapsed_seconds
        mins = int(secs) // 60
        rem = secs - mins * 60
        self.time_label.setText(f"{mins:02d}:{rem:04.1f}")
        estimated = self._saved_bytes is None
        value = self.engine.estimated_bytes if estimated else self._saved_bytes
        if value >= 1024 * 1024:
            caption = f"{value / (1024 * 1024):.1f} MiB"
        elif value >= 1024:
            caption = f"{value / 1024:.1f} KiB"
        else:
            caption = f"{value} B"
        self.size_label.setText(f"约 {caption}" if estimated and value else caption)

    def _set_exporting(self, exporting: bool) -> None:
        self._exporting = exporting
        self.encode_progress.setVisible(exporting)
        self.cancel_encode_btn.setVisible(exporting)
        self._sync_record_options()
        self.adjustSize()

    def _encode(
        self, target: Path, ext: str, mode: str, *, background: bool,
        conflict: int | None = None,
    ) -> Path | None:
        self._encode_request += 1
        job = _EncodeJob(
            self._encode_request, mode, self._encoder or self.engine.export_to_file,
            target, ext, conflict,
        )
        self._encode_job = job
        self.encode_progress.setValue(0)
        self.encode_progress.setFormat("正在转码 %p%...")
        self.cancel_encode_btn.setEnabled(True)
        self._set_exporting(True)
        job.progressed.connect(self._encode_progressed)
        job.completed.connect(self._encode_finished)
        job.start()
        if self._wait_for_direct_export and not background:
            # Preserve the existing direct Path result for headless callers.
            job.wait()
            return self._encode_finished(job.request_id, job.worker.result, mode)
        return None

    @Slot(int, int, int)
    def _encode_progressed(self, request_id: int, done: int, total: int) -> None:
        job = self._encode_job
        if job is not None and job.request_id == request_id and not job.cancel_event.is_set():
            self.encode_progress.setValue(min(100, max(0, 100 * done // total)))

    @Slot(int, object, str)
    def _encode_finished(self, request_id: int, result: _EncodeResult, mode: str) -> Path | None:
        if self._closed or self._encode_job is None or self._encode_job.request_id != request_id:
            return None
        self._encode_job = None
        self._set_exporting(False)
        if result.error:
            action = "快速录制导出" if mode == "quick" else "保存录制"
            self.error.emit(f"{action}失败：{result.error}")
            return None
        if result.path is None:
            return None

        self._saved_bytes = result.size
        self._last_saved_dir = str(result.path.parent)
        self._refresh_time_label()
        if self.engine.last_export_warning:
            self.error.emit(self.engine.last_export_warning)
        if self.settings.record_exit_after_encode:
            self._ended_by_export = True
            self.close_session()
        self.exported.emit(result.path, mode)
        return result.path

    def cancel_export(self) -> None:
        job = self._encode_job
        if job is not None:
            job.cancel_event.set()
            self.encode_progress.setFormat("正在取消转码...")
            self.cancel_encode_btn.setEnabled(False)

    def _default_recording_target(self) -> Path:
        return resolve_quick_recording_output_path(
            self.settings, data_directory(), fmt_override=self.engine.fmt,
            variables=self._variables, reserve=False,
        )

    def _export_quick_recording(self, *, background: bool) -> Path | None:
        try:
            target = self._default_recording_target()
            return self._encode(
                target, self.engine.fmt, "quick", background=background,
                conflict=self.settings.save_quick_recording_conflict,
            )
        except (OSError, ValueError, RuntimeError) as exc:
            self.error.emit(f"快速录制导出失败：{exc}")
            return None

    def _choose_recording_target(self) -> Path | str | None:
        if self._save_path_picker is None:
            return None
        default_target = self._default_recording_target()
        if self._last_saved_dir:
            default_target = Path(self._last_saved_dir) / default_target.name
        self._save_dialog_open = True
        self._sync_record_options()
        try:
            return self._save_path_picker(default_target, self.engine.fmt, owner=int(self.winId()))
        finally:
            self._save_dialog_open = False
            if self._read_escape is not None:
                self._escape_held = self._read_escape()
            self._sync_record_options()

    def export_manual(
        self, target_path: str | Path | None = None, *, background: bool = False,
    ) -> Path | None:
        if self._closed or self._exporting or self._save_dialog_open or self.engine.is_recording:
            return None
        if self.engine.frame_count <= 0:
            self.error.emit("尚无已录制的视频帧。")
            return None
        try:
            chosen = target_path if target_path is not None else self._choose_recording_target()
            if not chosen or self._closed:
                return None
            target = Path(chosen).absolute()
            if not target.suffix:
                target = target.with_suffix(f".{self.engine.fmt}")
            target = validate_save_selection(target, RECORDING_FORMATS)
            ext = target.suffix.lower().lstrip(".")
            return self._encode(target, ext, "manual", background=background)
        except (OSError, ValueError, RuntimeError) as exc:
            self.error.emit(f"保存录制失败：{exc}")
            return None

    def cancel(self) -> None:
        self.close_session()

    def close_session(self) -> None:
        if not self._closed:
            self.close()

    def closeEvent(self, event: QCloseEvent) -> None:
        if not self._closed:
            self._closed = True
            self._timer.stop()
            self._countdown_timer.stop()
            self._escape_timer.stop()
            self._countdown_deadline = None
            if self._encode_job is not None:
                self._encode_job.cancel_event.set()
                self._encode_job = None
            self._exporting = False
            for cleanup in (
                self.engine.stop, self.input_provider.close, self.camera_provider.stop,
                self.camera_overlay.close, self.border_overlay.close,
            ):
                try:
                    cleanup()
                except Exception:
                    log.exception("录屏会话清理失败")
            if not self._ended_by_export:
                self.cancelled.emit()
        super().closeEvent(event)

    def _handle_escape(self) -> None:
        if self._closed or self._save_dialog_open:
            return
        if self._countdown_deadline is not None:
            self._cancel_countdown()
        elif self._exporting:
            self.cancel_export()
        else:
            self.cancel()

    def _shortcut_escape(self) -> None:
        if self._closed or self._save_dialog_open:
            return
        if self._read_escape is not None and self._read_escape():
            if self._escape_held:
                return
            self._escape_held = True
        self._handle_escape()

    def _poll_escape(self) -> None:
        if self._read_escape is None or self._closed or self._save_dialog_open:
            return
        pressed = self._read_escape()
        rising = pressed and not self._escape_held
        self._escape_held = pressed
        if not rising:
            return
        if self._windows_escape_poll and any(
            ctypes.windll.user32.GetAsyncKeyState(key) & 0x8000
            for key in (0x10, 0x11, 0x12, 0x5B, 0x5C)
        ):
            return
        self._handle_escape()

    def keyPressEvent(self, event: QKeyEvent) -> None:
        if event.key() == Qt.Key.Key_Escape and event.modifiers() == Qt.KeyboardModifier.NoModifier:
            if not event.isAutoRepeat():
                self._shortcut_escape()
            event.accept()
            return
        super().keyPressEvent(event)
