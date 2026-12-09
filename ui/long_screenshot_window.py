"""Interactive Long Screenshot session, preview with green reference frame, and crop float panel."""
from __future__ import annotations

import queue
import threading
import time
from typing import Callable

from PySide6.QtCore import (
    QPoint,
    QRect,
    QRectF,
    QSignalBlocker,
    QTimer,
    Qt,
    Signal,
    Slot,
)
from PySide6.QtGui import QColor, QImage, QKeyEvent, QPainter, QPen
from PySide6.QtWidgets import (
    QApplication,
    QComboBox,
    QHBoxLayout,
    QLabel,
    QSlider,
    QVBoxLayout,
    QWidget,
)

from core.builtin_shortcuts import builtin_shortcut_key, match_builtin_shortcut
from core.geometry import PixelRect
from core.long_screenshot import (
    LONG_SHOT_DIRECTION_CHOICES,
    SUPER_LONG_THRESHOLD_PX,
    LongScreenshotStitcher,
    LongShotInitAction,
    NoopScrollInjector,
    ScrollDirection,
    ScrollInjector,
    StitchStatus,
    Win32WheelScrollInjector,
    compute_auto_scroll_step,
    is_shift_key_down,
)
from ui.capture_toolbar import capture_icon_button, set_capture_button_icon
from ui.glass import paint_glass
from ui.settings_layout import SettingsCheckBox
from utils.settings import Settings


class LongShotMaskBorderOverlay(QWidget):
    """Click-through selection frame indicator during scrolling capture."""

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
        self._accent = QColor(accent_color)
        pad = 4
        self.setGeometry(target_logical_rect.adjusted(-pad, -pad, pad, pad))
        self._inner = QRectF(
            pad - 2.0,
            pad - 2.0,
            target_logical_rect.width() + 4.0,
            target_logical_rect.height() + 4.0,
        )

    def paintEvent(self, _event) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        pen = QPen(self._accent, 2.0, Qt.PenStyle.DashLine)
        p.setPen(pen)
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawRect(self._inner)
        p.end()


class LongShotPreviewWidget(QWidget):
    """Live stitched thumbnail preview with green viewport reference frame (0x1400898e0)."""

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setWindowFlags(
            Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.Tool
            | Qt.WindowType.WindowStaysOnTopHint
        )
        self.setFixedSize(180, 320)
        self._preview_image = QImage()
        self._viewport_range: tuple[float, float] = (0.0, 1.0)
        self._direction = ScrollDirection.VERTICAL
        self._match_failed = False
        self._crop_ratios: tuple[float, float] = (0.0, 0.0)
        self.update_count: int = 0

    def update_preview(
        self,
        full_image: QImage,
        *,
        viewport_range: tuple[float, float],
        direction: ScrollDirection,
        match_failed: bool = False,
        crop_ratios: tuple[float, float] = (0.0, 0.0),
    ) -> None:
        self._preview_image = full_image
        self._viewport_range = viewport_range
        self._direction = direction
        self._match_failed = bool(match_failed)
        self._crop_ratios = crop_ratios
        self.update_count += 1
        self.update()

    @property
    def match_failed(self) -> bool:
        return self._match_failed

    @property
    def viewport_range(self) -> tuple[float, float]:
        return self._viewport_range

    def paintEvent(self, _event) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        p.fillRect(self.rect(), QColor(28, 30, 34, 235))

        inner = self.rect().adjusted(8, 8, -8, -8)
        if self._preview_image.isNull():
            p.setPen(QColor("#a0a4ab"))
            p.drawText(inner, Qt.AlignmentFlag.AlignCenter, "滚动窗口以拼接")
            p.end()
            return

        scaled_size = self._preview_image.size().scaled(
            inner.size(),
            Qt.AspectRatioMode.KeepAspectRatio,
        )
        draw_rect = QRect(
            inner.x() + (inner.width() - scaled_size.width()) // 2,
            inner.y() + (inner.height() - scaled_size.height()) // 2,
            scaled_size.width(),
            scaled_size.height(),
        )
        p.drawImage(draw_rect, self._preview_image)

        c_start, c_end = self._crop_ratios
        if c_start > 0.0 or c_end > 0.0:
            p.fillRect(
                self._slice_rect(draw_rect, 0.0, c_start),
                QColor(0, 0, 0, 140),
            )
            p.fillRect(
                self._slice_rect(draw_rect, 1.0 - c_end, 1.0),
                QColor(0, 0, 0, 140),
            )

        v0, v1 = self._viewport_range
        vp_rect = self._slice_rect(draw_rect, v0, v1)
        frame_color = QColor("#ef4444") if self._match_failed else QColor("#22c55e")
        p.setPen(QPen(frame_color, 2.0))
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.drawRect(vp_rect)
        p.end()

    def _slice_rect(self, base: QRect, r0: float, r1: float) -> QRectF:
        r0 = max(0.0, min(1.0, r0))
        r1 = max(r0, min(1.0, r1))
        if self._direction == ScrollDirection.VERTICAL:
            y0 = base.y() + base.height() * r0
            y1 = base.y() + base.height() * r1
            return QRectF(base.x(), y0, base.width(), max(2.0, y1 - y0))
        x0 = base.x() + base.width() * r0
        x1 = base.x() + base.width() * r1
        return QRectF(x0, base.y(), max(2.0, x1 - x0), base.height())


class LongShotCropFloatPanel(QWidget):
    """Floating start/end crop & AutoCrop panel attached to the Crop button (0x14008da10)."""

    cropChanged = Signal(int, int)
    autoCropToggled = Signal(bool)

    def __init__(self, *, auto_crop: bool = False, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setWindowFlags(
            Qt.WindowType.Popup
            | Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.WindowStaysOnTopHint
        )
        self.setFixedWidth(260)
        self.setStyleSheet(
            "QWidget { background:#ffffff; color:#202020; border:1px solid #d4d8dd; border-radius:6px; }"
            "QLabel { border:none; font-size:12px; }"
        )
        layout = QVBoxLayout(self)
        layout.setContentsMargins(12, 10, 12, 10)
        layout.setSpacing(8)

        self.start_label = QLabel("起始裁剪：0 px", self)
        self.start_slider = QSlider(Qt.Orientation.Horizontal, self)
        self.start_slider.setRange(0, 0)

        self.end_label = QLabel("结束裁剪：0 px", self)
        self.end_slider = QSlider(Qt.Orientation.Horizontal, self)
        self.end_slider.setRange(0, 0)

        self.auto_crop_check = SettingsCheckBox("滚动方向改变时自动裁剪", self)
        self.auto_crop_check.setChecked(bool(auto_crop))

        layout.addWidget(self.start_label)
        layout.addWidget(self.start_slider)
        layout.addWidget(self.end_label)
        layout.addWidget(self.end_slider)
        layout.addWidget(self.auto_crop_check)

        self.start_slider.valueChanged.connect(self._on_slider_changed)
        self.end_slider.valueChanged.connect(self._on_slider_changed)
        self.auto_crop_check.toggled.connect(self.autoCropToggled.emit)

    def sync_total_length(self, total_px: int, start_px: int, end_px: int) -> None:
        max_crop = max(0, int(total_px) // 2 - 1)
        with QSignalBlocker(self.start_slider), QSignalBlocker(self.end_slider):
            self.start_slider.setRange(0, max_crop)
            self.end_slider.setRange(0, max_crop)
            self.start_slider.setValue(min(max_crop, max(0, int(start_px))))
            self.end_slider.setValue(min(max_crop, max(0, int(end_px))))
        self._refresh_labels()

    def _refresh_labels(self) -> None:
        self.start_label.setText(f"起始裁剪：{self.start_slider.value()} px")
        self.end_label.setText(f"结束裁剪：{self.end_slider.value()} px")

    def _on_slider_changed(self, *_: object) -> None:
        self._refresh_labels()
        self.cropChanged.emit(self.start_slider.value(), self.end_slider.value())


class LongScreenshotControlBar(QWidget):
    """Floating action bar aligned with LongShotActionsBar (0x14008da10)."""

    completed = Signal(object, str)  # (QImage, action_name)
    cancelled = Signal()
    autoCropChanged = Signal(bool)
    _asyncTickFinished = Signal(int, object, object, int, object, int, int, object, object, bool)
    _asyncTickIdle = Signal(int)

    def __init__(
        self,
        selection: PixelRect,
        settings: Settings,
        frame_grabber: Callable[[PixelRect], QImage],
        *,
        initial_frame: QImage | None = None,
        dpr: float = 1.0,
        scroll_injector: ScrollInjector | None = None,
        use_async_worker: bool | None = None,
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
        self._closed = False
        self._capturing = False
        self._auto_scroll = False
        self._super_long_mode = False
        self._match_fail_since: float | None = None
        self._pending_command: str | None = None
        self._has_preview_image = False
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self._stitch_lock = threading.RLock()
        self._session_epoch: int = 1
        self._worker_busy: bool = False
        self._worker_last_thumb_rev: int = -1
        self._preview_canvas_rev: int = -1
        self._cached_preview_thumb = QImage()
        self._last_preview_signature: tuple | None = None

        app = QApplication.instance()
        is_offscreen = app is not None and app.platformName() == "offscreen"
        self._use_async_worker = (not is_offscreen) if use_async_worker is None else bool(use_async_worker)
        self.scroll_injector: ScrollInjector = (
            scroll_injector
            if scroll_injector is not None
            else (NoopScrollInjector() if is_offscreen else Win32WheelScrollInjector())
        )

        init_action = int(settings.long_shot_init_action)
        init_dir = (
            ScrollDirection.HORIZONTAL
            if init_action == int(LongShotInitAction.HORIZONTAL)
            else ScrollDirection.VERTICAL
        )
        self.stitcher = LongScreenshotStitcher(
            direction=init_dir,
            auto_crop_on_reverse=settings.long_shot_auto_crop,
        )

        self._worker_queue: queue.Queue[tuple[int, str, PixelRect] | None] = queue.Queue()
        self._worker_stop_event = threading.Event()
        self._worker_thread: threading.Thread | None = None
        if self._use_async_worker:
            self._asyncTickFinished.connect(
                self._on_async_tick_finished, Qt.ConnectionType.QueuedConnection
            )
            self._asyncTickIdle.connect(
                self._on_async_tick_idle, Qt.ConnectionType.QueuedConnection
            )
            self._worker_thread = threading.Thread(
                target=self._worker_loop,
                name="PixelPinLongShotStitcher",
                daemon=True,
            )
            self._worker_thread.start()

        logical_rect = QRect(
            int(round(selection.x / self._dpr)),
            int(round(selection.y / self._dpr)),
            max(1, int(round(selection.width / self._dpr))),
            max(1, int(round(selection.height / self._dpr))),
        )
        self._logical_selection = logical_rect
        self.border_overlay = LongShotMaskBorderOverlay(logical_rect, settings.theme_color)
        self.preview_widget = LongShotPreviewWidget()
        self.crop_panel = LongShotCropFloatPanel(auto_crop=settings.long_shot_auto_crop)

        self._build_ui(init_action, init_dir)

        self._timer = QTimer(self)
        self._timer.setInterval(90)
        self._timer.timeout.connect(self._on_timer_tick)

        if initial_frame is not None and not initial_frame.isNull():
            self._ingest_frame(initial_frame)

        # Per 0x140087260 lines 566-568: init_action in {1, 2} starts capturing immediately
        if init_action in (int(LongShotInitAction.VERTICAL), int(LongShotInitAction.HORIZONTAL)):
            self.start_capture_loop()

    def _build_ui(self, init_action: int, init_dir: ScrollDirection) -> None:
        self.setStyleSheet(
            "QWidget { color:#202020; font-size:12px; }"
            "QPushButton { padding:4px 8px; border:1px solid #d4d8dd; border-radius:4px; background:#f8f9fa; }"
            "QPushButton:checked { background:#e6f0ff; border-color:#3388ff; color:#1d4ed8; }"
            "QPushButton#StartStopButton { color:rgb(244, 67, 54); font-weight:600; }"
        )
        layout = QVBoxLayout(self)
        layout.setContentsMargins(8, 6, 8, 6)
        row = QHBoxLayout()
        layout.addLayout(row)
        row.setSpacing(6)

        self.size_label = QLabel(f"{self.selection.width} x {self.selection.height}", self)
        row.addWidget(self.size_label)

        self.direction_combo = QComboBox(self)
        for label, val in LONG_SHOT_DIRECTION_CHOICES:
            self.direction_combo.addItem(label, val)
        self.direction_combo.setCurrentIndex(self.direction_combo.findData(int(init_dir)))
        row.addWidget(self.direction_combo)

        self.auto_scroll_btn = capture_icon_button("long_shot", "自动滚动", self)
        self.auto_scroll_btn.setCheckable(True)
        row.addWidget(self.auto_scroll_btn)

        self.manual_frame_btn = capture_icon_button("camera", "手动拍帧", self)
        self.manual_frame_btn.setToolTip("暂停自动取帧，采集当前选区")
        self.undo_frame_btn = capture_icon_button("undo", "撤回上一帧", self)
        self.undo_frame_btn.setEnabled(False)
        row.addWidget(self.manual_frame_btn)
        row.addWidget(self.undo_frame_btn)

        self.crop_btn = capture_icon_button("crop", "裁剪", self)
        row.addWidget(self.crop_btn)

        self.start_stop_btn = capture_icon_button("play", "开始", self)
        self.start_stop_btn.setObjectName("StartStopButton")
        show_start_stop = init_action in (
            int(LongShotInitAction.DO_NOT_START_AUTO),
            int(LongShotInitAction.SHOW_START_STOP),
        )
        self.start_stop_btn.setVisible(show_start_stop)
        row.addWidget(self.start_stop_btn)

        self.edit_btn = capture_icon_button("image_edit", "编辑", self)
        self.ocr_btn = capture_icon_button("ocr", "识字复制", self)
        self.pin_btn = capture_icon_button("pin", "贴图", self)
        self.save_btn = capture_icon_button("save", "保存", self)
        self.quick_save_btn = capture_icon_button("quick_save", "快速保存", self)
        self.close_btn = capture_icon_button("cancel", "关闭", self)
        self.copy_btn = capture_icon_button("copy", "复制并关闭", self)

        self._terminal_buttons = (
            self.edit_btn,
            self.ocr_btn,
            self.pin_btn,
            self.save_btn,
            self.quick_save_btn,
            self.copy_btn,
        )
        for btn in self._terminal_buttons:
            btn.setEnabled(False)
            row.addWidget(btn)
        row.addWidget(self.close_btn)

        self.recovery_hint = QLabel("滚动太快或画面已变化。请缓慢滚回上一次匹配的位置，再继续截图。", self)
        self.recovery_hint.setStyleSheet("color:#983f13; background:#fff0de; padding:4px 8px; border-radius:5px;")
        self.recovery_hint.setWordWrap(True)
        self.recovery_hint.hide()
        layout.addWidget(self.recovery_hint)

        self.manual_frame_btn.clicked.connect(self.capture_manual_frame)
        self.undo_frame_btn.clicked.connect(self.undo_last_frame)
        self.direction_combo.currentIndexChanged.connect(self._on_direction_changed)
        self.auto_scroll_btn.toggled.connect(self.set_auto_scroll)
        self.crop_btn.clicked.connect(self._toggle_crop_panel)
        self.start_stop_btn.clicked.connect(self.toggle_start_stop)
        self.crop_panel.cropChanged.connect(self._on_crop_changed)
        self.crop_panel.autoCropToggled.connect(self._on_auto_crop_toggled)

        self.edit_btn.clicked.connect(lambda: self.finish_with_action("edit"))
        self.ocr_btn.clicked.connect(lambda: self.finish_with_action("ocr"))
        self.pin_btn.clicked.connect(lambda: self.finish_with_action("pin"))
        self.save_btn.clicked.connect(lambda: self.finish_with_action("save"))
        self.quick_save_btn.clicked.connect(lambda: self.finish_with_action("quick_save"))
        self.copy_btn.clicked.connect(lambda: self.finish_with_action("copy"))
        self.close_btn.clicked.connect(self.cancel)

    def paintEvent(self, event):
        painter = QPainter(self)
        paint_glass(painter, self.rect(), self.settings.glass_effect, 8, dark=False)
        painter.end()

    @property
    def is_capturing(self) -> bool:
        return self._capturing

    def show_session(self) -> None:
        self.border_overlay.show()
        self.adjustSize()
        bar_x = self._logical_selection.x()
        bar_y = self._logical_selection.bottom() + 8
        self.move(bar_x, bar_y)
        self.show()

        prev_x = self._logical_selection.right() + 12
        prev_y = self._logical_selection.y()
        self.preview_widget.move(prev_x, prev_y)
        self.preview_widget.show()

    def toggle_start_stop(self) -> None:
        if self._capturing:
            self.stop_capture_loop()
        else:
            self.start_capture_loop()

    def start_capture_loop(self) -> None:
        if self._closed:
            return
        self._capturing = True
        set_capture_button_icon(self.start_stop_btn, "stop", "停止")
        with self._stitch_lock:
            has_img = self.stitcher.has_image
        if not has_img and not self._use_async_worker:
            frame = self._grabber(self.selection)
            if not frame.isNull():
                self._ingest_frame(frame)
        self._timer.start()

    def stop_capture_loop(self) -> None:
        self._capturing = False
        self._timer.stop()
        set_capture_button_icon(self.start_stop_btn, "play", "开始")

    def set_auto_scroll(self, enabled: bool) -> None:
        self._auto_scroll = bool(enabled)
        if self.auto_scroll_btn.isChecked() != self._auto_scroll:
            with QSignalBlocker(self.auto_scroll_btn):
                self.auto_scroll_btn.setChecked(self._auto_scroll)
        if self._auto_scroll and not self._capturing:
            self.start_capture_loop()

    def _on_direction_changed(self, *_: object) -> None:
        new_dir = ScrollDirection(int(self.direction_combo.currentData()))
        self._session_epoch += 1
        self._pending_command = None
        self._worker_busy = False
        self._preview_canvas_rev = -1
        self._cached_preview_thumb = QImage()
        self._last_preview_signature = None
        with self._stitch_lock:
            self.stitcher.reset(direction=new_dir)
            self._worker_last_thumb_rev = -1
        self._super_long_mode = False
        self._set_match_recovery(False)
        self._refresh_ui_after_stitch()
        if not self._use_async_worker:
            frame = self._grabber(self.selection)
            if not frame.isNull():
                self._ingest_frame(frame)

    def _toggle_crop_panel(self) -> None:
        if self.crop_panel.isVisible():
            self.crop_panel.hide()
            return
        with self._stitch_lock:
            total_len = self.stitcher.total_length
            c_start = self.stitcher.crop_start_px
            c_end = self.stitcher.crop_end_px
        self.crop_panel.sync_total_length(total_len, c_start, c_end)
        anchor = self.crop_btn.mapToGlobal(QPoint(0, self.crop_btn.height() + 4))
        self.crop_panel.move(anchor)
        self.crop_panel.show()

    def _on_crop_changed(self, start_px: int, end_px: int) -> None:
        with self._stitch_lock:
            self.stitcher.set_crop_offsets(start_px, end_px)
        self._refresh_ui_after_stitch(match_failed=self.preview_widget.match_failed)

    def _on_auto_crop_toggled(self, enabled: bool) -> None:
        with self._stitch_lock:
            self.stitcher.auto_crop_on_reverse = bool(enabled)
        self.autoCropChanged.emit(bool(enabled))

    def _maybe_inject_auto_scroll(self, cursor_in_selection: bool | None = None) -> None:
        if self._auto_scroll and self._has_preview_image and self._match_fail_since is None and not is_shift_key_down():
            direction = ScrollDirection(int(self.direction_combo.currentData()))
            if cursor_in_selection is None:
                from PySide6.QtGui import QCursor

                cursor_in_selection = self._logical_selection.contains(QCursor.pos())
            if cursor_in_selection:
                vertical = direction == ScrollDirection.VERTICAL
                logical_len = (
                    self._logical_selection.height()
                    if vertical
                    else self._logical_selection.width()
                )
                step = compute_auto_scroll_step(logical_len)
                self.scroll_injector.scroll(vertical=vertical, step=step)

    def capture_manual_frame(self) -> StitchStatus | None:
        """Capture the selected region once, including when the timer is stopped."""
        if self._closed:
            return None
        self.set_auto_scroll(False)
        self.stop_capture_loop()
        self.start_stop_btn.show()
        if self._use_async_worker:
            self._submit_command("capture", explicit=True)
            return None
        frame = self._grabber(self.selection)
        return None if frame is None or frame.isNull() else self._ingest_frame(frame)

    def undo_last_frame(self) -> None:
        if self._closed:
            return
        self.set_auto_scroll(False)
        self.stop_capture_loop()
        self.start_stop_btn.show()
        if self._use_async_worker:
            self._submit_command("undo", explicit=True)
            return
        with self._stitch_lock:
            self.stitcher.undo_last_frame()
        self._set_match_recovery(False)
        self._refresh_ui_after_stitch()

    def _submit_command(self, command: str, *, explicit: bool = False) -> None:
        if self._worker_busy:
            if explicit:
                self._pending_command = command
            return
        self._worker_busy = True
        self._worker_queue.put((self._session_epoch, command, self.selection))

    def _drain_pending_command(self):
        command = self._pending_command
        self._pending_command = None
        if command is not None:
            self._submit_command(command)

    def _worker_loop(self) -> None:
        while not self._worker_stop_event.is_set():
            item = self._worker_queue.get()
            if item is None or self._worker_stop_event.is_set():
                break
            epoch, command, selection = item
            frame = self._grabber(selection) if command == "capture" else None
            if self._worker_stop_event.is_set():
                break
            if command == "capture" and (frame is None or frame.isNull()):
                self._asyncTickIdle.emit(epoch)
                continue
            with self._stitch_lock:
                if epoch != self._session_epoch:
                    continue
                if command == "undo":
                    self.stitcher.undo_last_frame()
                    status = StitchStatus.UNCHANGED_OR_IN_RANGE
                else:
                    status = self.stitcher.try_add_image(frame).status
                dims = self.stitcher.stitched_dimensions()
                total = self.stitcher.total_length
                vp = self.stitcher.viewport_fraction()
                rev = self.stitcher.canvas_revision
                dir_int = int(self.stitcher.direction)
                crops = (self.stitcher.crop_start_px, self.stitcher.crop_end_px)
                can_undo = self.stitcher.can_undo
                thumb = None
                if rev != self._worker_last_thumb_rev and self.stitcher.has_image:
                    thumb = self.stitcher.export_preview_thumbnail()
                    self._worker_last_thumb_rev = rev
            if not self._worker_stop_event.is_set():
                self._asyncTickFinished.emit(epoch, status, dims, total, vp, rev, dir_int, crops, thumb, can_undo)

    def _on_timer_tick(self) -> None:
        if self._closed or not self._capturing:
            return
        if not self._use_async_worker:
            self.capture_tick()
            return
        if self._worker_busy:
            return
        self._maybe_inject_auto_scroll()
        self._submit_command("capture")

    @Slot(int)
    def _on_async_tick_idle(self, epoch: int) -> None:
        if epoch == self._session_epoch and not self._closed:
            self._worker_busy = False
            self._drain_pending_command()

    @Slot(int, object, object, int, object, int, int, object, object, bool)
    def _on_async_tick_finished(
        self,
        epoch: int,
        status: object,
        dims: object,
        total: int,
        vp_range: object,
        canvas_rev: int,
        dir_int: int,
        crops: object,
        thumb: object,
        can_undo: bool,
    ) -> None:
        if epoch == self._session_epoch:
            self._worker_busy = False
        if self._closed or epoch != self._session_epoch:
            return
        assert isinstance(status, StitchStatus)
        match_failed = status == StitchStatus.MATCH_FAILED
        self._set_match_recovery(match_failed)

        w, h = dims
        if isinstance(thumb, QImage) and not thumb.isNull():
            self._cached_preview_thumb = thumb
            self._preview_canvas_rev = canvas_rev
        self._apply_ui_snapshot(
            dims=(w, h),
            total=total,
            vp_range=vp_range,
            canvas_rev=canvas_rev,
            direction=ScrollDirection(dir_int),
            crops=crops,
            match_failed=match_failed,
            can_undo=can_undo,
        )
        self._drain_pending_command()

    def capture_tick(self, *, cursor_in_selection: bool | None = None) -> StitchStatus | None:
        if self._closed or not self._capturing:
            return None
        self._maybe_inject_auto_scroll(cursor_in_selection)
        frame = self._grabber(self.selection)
        if frame.isNull():
            return None
        return self._ingest_frame(frame)

    def _ingest_frame(self, frame: QImage) -> StitchStatus:
        with self._stitch_lock:
            outcome = self.stitcher.try_add_image(frame)
            w, h = self.stitcher.stitched_dimensions()
        match_failed = outcome.status == StitchStatus.MATCH_FAILED
        self._set_match_recovery(match_failed)

        self._refresh_ui_after_stitch(match_failed=match_failed)
        return outcome.status

    def _set_match_recovery(self, failed: bool):
        if failed and self._match_fail_since is None:
            self._match_fail_since = time.monotonic()
            self.recovery_hint.show()
            self.adjustSize()
        elif not failed and self._match_fail_since is not None:
            self._match_fail_since = None
            self.recovery_hint.hide()
            self.adjustSize()

    def _refresh_ui_after_stitch(self, *, match_failed: bool = False) -> None:
        with self._stitch_lock:
            w, h = self.stitcher.stitched_dimensions()
            total = self.stitcher.total_length
            vp_range = self.stitcher.viewport_fraction()
            canvas_rev = self.stitcher.canvas_revision
            direction = self.stitcher.direction
            crops = (self.stitcher.crop_start_px, self.stitcher.crop_end_px)
            can_undo = self.stitcher.can_undo
            if canvas_rev != self._preview_canvas_rev:
                self._cached_preview_thumb = self.stitcher.export_preview_thumbnail()
                self._preview_canvas_rev = canvas_rev
        self._apply_ui_snapshot(
            dims=(w, h),
            total=total,
            vp_range=vp_range,
            canvas_rev=canvas_rev,
            direction=direction,
            crops=crops,
            match_failed=match_failed,
            can_undo=can_undo,
        )

    def _apply_ui_snapshot(
        self,
        *,
        dims: tuple[int, int],
        total: int,
        vp_range: tuple[float, float],
        canvas_rev: int,
        direction: ScrollDirection,
        crops: tuple[int, int],
        match_failed: bool,
        can_undo: bool,
    ) -> None:
        w, h = dims
        if w > 0 and h > 0:
            self.size_label.setText(f"{w} x {h}")
        has_img = total > 0
        self._has_preview_image = has_img
        self._super_long_mode = max(w, h) > SUPER_LONG_THRESHOLD_PX
        self.undo_frame_btn.setEnabled(can_undo)
        for btn in self._terminal_buttons:
            if btn is self.pin_btn and self._super_long_mode:
                btn.setEnabled(False)
            else:
                btn.setEnabled(has_img)

        denom = float(max(1, total))
        crop_ratios = (float(crops[0]) / denom, float(crops[1]) / denom)
        signature = (
            canvas_rev,
            int(direction),
            round(vp_range[0], 4),
            round(vp_range[1], 4),
            bool(match_failed),
            round(crop_ratios[0], 4),
            round(crop_ratios[1], 4),
        )
        if signature == self._last_preview_signature:
            return
        self._last_preview_signature = signature
        self.preview_widget.update_preview(
            self._cached_preview_thumb,
            viewport_range=vp_range,
            direction=direction,
            match_failed=match_failed,
            crop_ratios=crop_ratios,
        )

    def export_final_image(self) -> QImage:
        with self._stitch_lock:
            img = self.stitcher.export_image(apply_crop=True)
        if img.isNull():
            img = self._grabber(self.selection)
        return img

    def finish_with_action(self, action: str) -> None:
        if self._closed:
            return
        if action == "pin" and self._super_long_mode:
            return
        self.stop_capture_loop()
        result_img = self.export_final_image()
        self.close_session()
        if not result_img.isNull():
            self.completed.emit(result_img, action)

    def cancel(self) -> None:
        if self._closed:
            return
        self.stop_capture_loop()
        self.close_session()
        self.cancelled.emit()

    def close_session(self) -> None:
        if self._closed:
            return
        self._closed = True
        self._session_epoch += 1
        self._pending_command = None
        self._timer.stop()
        if self._worker_thread is not None:
            self._worker_stop_event.set()
            self._worker_queue.put(None)
            if self._worker_thread.is_alive() and threading.current_thread() is not self._worker_thread:
                self._worker_thread.join(timeout=1.5)
            self._worker_thread = None
        self.crop_panel.close()
        self.crop_panel.deleteLater()
        self.preview_widget.close()
        self.preview_widget.deleteLater()
        self.border_overlay.close()
        self.border_overlay.deleteLater()
        self.close()
        self.deleteLater()

    def keyPressEvent(self, event: QKeyEvent) -> None:
        if not self.settings.long_shot_respond_shortcuts:
            if event.key() == Qt.Key.Key_Escape:
                self.cancel()
                return
            super().keyPressEvent(event)
            return

        if event.key() == Qt.Key.Key_Escape:
            self.cancel()
            return

        matched = match_builtin_shortcut("long", event.key(), event.modifiers(), self.settings)
        if matched is None and (
            event.key() == Qt.Key.Key_Enter
            and event.modifiers() in (Qt.KeyboardModifier.NoModifier, Qt.KeyboardModifier.KeypadModifier)
            and builtin_shortcut_key("long.confirm", self.settings) == "Return"
        ):
            matched = "long.confirm"

        if matched == "long.close":
            self.cancel()
            return
        if matched in ("long.copy", "long.confirm"):
            if self._has_preview_image:
                self.finish_with_action("copy")
            return
        if matched == "long.pin":
            if self._has_preview_image and not self._super_long_mode:
                self.finish_with_action("pin")
            return
        if matched == "long.save":
            if self._has_preview_image:
                self.finish_with_action("save")
            return
        if matched == "long.quick_save":
            if self._has_preview_image:
                self.finish_with_action("quick_save")
            return
        if matched == "long.ocr_copy":
            if self._has_preview_image:
                self.finish_with_action("ocr")
            return
        if matched == "long.auto_scroll":
            self.set_auto_scroll(not self._auto_scroll)
            return
        if matched == "long.start_stop":
            self.toggle_start_stop()
            return
        if matched in ("long.crop_start", "long.crop_end"):
            if not self.crop_panel.isVisible():
                self._toggle_crop_panel()
            target_slider = (
                self.crop_panel.start_slider if matched == "long.crop_start" else self.crop_panel.end_slider
            )
            target_slider.setFocus(Qt.FocusReason.ShortcutFocusReason)
            return
        super().keyPressEvent(event)
