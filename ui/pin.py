"""Original pin presentation; transforms never modify the source bitmap."""
from __future__ import annotations

from dataclasses import replace
import math
import time
import weakref

from shiboken6 import isValid

from PySide6.QtCore import (
    QCoreApplication,
    QEvent,
    QMimeData,
    QPoint,
    QPointF,
    QPropertyAnimation,
    QRect,
    QRectF,
    QSignalBlocker,
    QSize,
    QTimer,
    QUrl,
    Qt,
    Signal,
)
from PySide6.QtGui import (
    QColor,
    QCursor,
    QDrag,
    QFontMetrics,
    QFontMetricsF,
    QGuiApplication,
    QImage,
    QKeySequence,
    QPainter,
    QPalette,
    QPen,
    QPixmap,
    QTextCursor,
)
from PySide6.QtWidgets import (
    QApplication,
    QCheckBox,
    QDialog,
    QFrame,
    QGraphicsDropShadowEffect,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QMenu,
    QPlainTextEdit,
    QPushButton,
    QSlider,
    QVBoxLayout,
    QWidget,
)

from core.ocr_languages import resolve_ocr_language, resolve_ocr_language_for_settings
from core.ocr_preferences import OcrWindowPreferences
from core.ocr_runner import AsyncOcrRunner
from core.ocr_selection import OcrSelectionData
from core.ocr_text import format_ocr_result, process_punctuation
from core.mouse_actions import (
    encode_click_event_code,
    encode_drag_event_code,
    encode_qt_modifiers,
    encode_wheel_event_code,
)
from core.pin_multiselect import (
    PinMultiSelectManager,
    build_drag_preview_pixmap,
    default_multi_select_manager,
    load_multi_select_close_dont_ask,
    multi_select_badge_polygon,
    save_multi_select_close_dont_ask,
    write_drag_export_temp_png,
)
from core.annotations import (
    COLOR_TOOL_SLOTS,
    DEFAULT_MARK_TOOLBAR_BUTTONS,
    MAX_TEXT_FONT_SIZE,
    MIN_TEXT_FONT_SIZE,
    PENCIL_SHIFT_DEGREE_STEPS,
    SHIFT_DIGIT_BINDINGS,
    AnnotationItem,
    AnnotationStack,
    AnnotationStyle,
    AutoMosaicAnnotation,
    EraserRectAnnotation,
    GeometryAnnotation,
    LineAnnotation,
    MosaicAnnotation,
    SerialAnnotation,
    SpotlightAnnotation,
    StrokeAnnotation,
    TextAnnotation,
    WatermarkAnnotation,
    annotation_font,
    apply_secondary_edit_drag,
    apply_style_to_annotation,
    build_capture_cross_cursor,
    build_mosaic_source,
    build_pencil_cursor,
    can_secondary_edit_annotation,
    compute_arrow_mid_control_point,
    compute_dragged_corner_radius,
    compute_rect_corner_control_points,
    cursor_for_secondary_handle,
    delete_annotation_at_index,
    hit_test_annotation,
    hit_test_secondary_edit_handle,
    load_global_serial_index,
    load_mark_state,
    paint_annotation_items,
    paint_arrow_curve_handle,
    paint_focused_annotation_handles,
    paint_geometry_corner_handles,
    parse_mark_toolbar_buttons,
    render_annotations_on_image,
    save_global_serial_index,
    save_mark_state,
    snap_point_to_angle_step,
    sync_style_from_annotation,
)
from core.geometry import PixelRect
from core.auto_mosaic import (
    AutoMosaicCandidate,
    AutoMosaicState,
    build_auto_mosaic_candidates,
    detect_auto_mosaic_candidates,
    hit_test_auto_mosaic_candidate,
    initial_masked_rects,
    load_auto_mosaic_state,
    paint_auto_mosaic_guides,
    save_auto_mosaic_state,
    toggle_auto_mosaic_candidate,
)
from core.watermark import WatermarkState, load_watermark_state, save_watermark_state
from ui.pin_markup_toolbar import PinMarkupToolbar
from ui.watermark_dialog import WatermarkInputDialog
from core.pin_geometry import (
    DEFAULT_THUMBNAIL_SIZE,
    clamp_rect_to_screen,
    compute_thumbnail_crop,
    ensure_pin_visible,
    fit_scale_for_screen,
    hit_test_pin_frame,
    place_penetration_bar,
    resize_pin_zoom,
    resolve_pin_scale_anchor,
    restore_from_thumbnail_pos,
    scale_thumbnail_geometry,
)
from core.pin_confirm import (
    CLOSE_CONFIRM_MESSAGE,
    DESTROY_CONFIRM_MESSAGE,
    PIN_CONFIRM_COOLDOWN_SECONDS,
    clear_confirmation_flag,
    required_pin_confirmation_flag,
    should_prompt_pin_confirmation,
)
from core.pin_history import PinSnapshot
from core.pin_lock import (
    PinLockType,
    drag_exceeds_lock_tip_threshold,
    is_pin_lock_prohibited,
    lock_tip_message,
)
from core.pin_repeat import (
    REPEAT_SHAKE_DURATION_MS,
    REPEAT_SHAKE_KEYFRAMES,
    REPEAT_SHAKE_LOOPS,
    compute_pin_image_digest,
)
from core.pin_replace import extract_replaceable_image
from core.pin_shake import PinShake
from core.pin_title import (
    PIN_TITLE_PLACEHOLDER,
    compute_pin_title_width,
    place_pin_title_rect,
)
from core.pin_taskbar import (
    TASKBAR_PROMPT_HIDE_TEXT,
    TASKBAR_PROMPT_MESSAGE,
    TASKBAR_PROMPT_SHOW_TEXT,
    TASKBAR_PROMPT_TITLE,
    apply_window_show_in_taskbar,
    apply_window_topmost,
    load_taskbar_dont_ask_again,
    resolve_pin_show_in_taskbar,
    save_taskbar_dont_ask_again,
    should_prompt_taskbar_icon_on_unpin,
    topmost_tip_message,
)
from ui.pin_shadow import (
    SHADOW_ENTRANCE_FRAMES,
    SHADOW_FRAME_INTERVAL_MS,
    SHADOW_MARGIN,
    entrance_shadow_color,
    paint_outer_shadow,
    pin_outline,
    shadow_backdrop,
    state_shadow_color,
)
from ui.selection_info import _card_dialog_stylesheet

_HANDLE_TO_CURSOR = {
    "nw": Qt.CursorShape.SizeFDiagCursor,
    "se": Qt.CursorShape.SizeFDiagCursor,
    "ne": Qt.CursorShape.SizeBDiagCursor,
    "sw": Qt.CursorShape.SizeBDiagCursor,
    "w": Qt.CursorShape.SizeHorCursor,
    "e": Qt.CursorShape.SizeHorCursor,
    "n": Qt.CursorShape.SizeVerCursor,
    "s": Qt.CursorShape.SizeVerCursor,
}


class _BarDragHandle(QWidget):
    dragged = Signal(QPoint)

    def __init__(self, parent: QWidget | None = None):
        super().__init__(parent)
        self._drag_last_global: QPoint | None = None
        self.setFixedSize(56, 24)
        self.setCursor(Qt.CursorShape.SizeAllCursor)
        self.setToolTip("按住并拖动可移动穿透中的贴图")

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setBrush(QColor("#f7f7f7"))
        painter.setPen(QPen(QColor("#dddddd"), 1))
        painter.drawRoundedRect(self.rect().adjusted(0, 0, -1, -1), 4, 4)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor("#777777"))
        for col in (8, 13):
            for row in (7, 12, 17):
                painter.drawEllipse(QPointF(col, row), 1.4, 1.4)
        painter.setPen(QColor("#333333"))
        font = self.font()
        font.setPixelSize(12)
        font.setBold(True)
        painter.setFont(font)
        painter.drawText(
            QRect(20, 0, self.width() - 24, self.height()),
            Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft,
            "移动",
        )
        painter.end()

    def mousePressEvent(self, event):
        if event.button() == Qt.MouseButton.LeftButton:
            self._drag_last_global = event.globalPosition().toPoint()
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event):
        if self._drag_last_global is not None:
            now = event.globalPosition().toPoint()
            delta = now - self._drag_last_global
            self._drag_last_global = now
            if not delta.isNull():
                self.dragged.emit(delta)
            event.accept()
            return
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event):
        if event.button() == Qt.MouseButton.LeftButton:
            self._drag_last_global = None
            event.accept()
            return
        super().mouseReleaseEvent(event)


class _PinMarkTextEditor(QPlainTextEdit):
    """Transparent multi-line inline text annotation editor for PinWindow (`EditItemText`)."""

    returnPressed = Signal()
    editingFinished = Signal()

    def __init__(self, pin: "PinWindow") -> None:
        super().__init__(pin)
        self.pin = pin
        self.setObjectName("pinMarkTextEditor")
        self.setFrameShape(QFrame.Shape.NoFrame)
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
        self.setAutoFillBackground(False)
        self.viewport().setAutoFillBackground(False)
        self.setVerticalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.document().setDocumentMargin(2.0)
        self._halo_effect: QGraphicsDropShadowEffect | None = None
        self.textChanged.connect(self._sync_size)

    def text(self) -> str:
        return self.toPlainText()

    def setText(self, value: str) -> None:
        self.setPlainText(value)

    def insert(self, value: str) -> None:
        self.insertPlainText(value)

    def selectAll(self) -> None:
        cursor = self.textCursor()
        cursor.select(QTextCursor.SelectionType.Document)
        self.setTextCursor(cursor)

    def apply_style(self, style: AnnotationStyle, scale_factor: float) -> None:
        logical_px = max(8, round(style.font_size * scale_factor))
        font = annotation_font(
            logical_px,
            bold=style.text_bold,
            family=style.text_font_family,
            italic=style.text_italic,
        )
        safe_fam = (style.text_font_family or "Microsoft YaHei UI").replace('"', "").replace(";", "")
        weight_css = "600" if style.text_bold else "400"
        italic_css = "italic" if style.text_italic else "normal"
        bg_css = "transparent"
        if style.text_background:
            bg_qcol = QColor(style.text_background_color)
            if bg_qcol.isValid():
                bg_css = f"rgba({bg_qcol.red()}, {bg_qcol.green()}, {bg_qcol.blue()}, {bg_qcol.alpha()})"
        self.setStyleSheet(
            f"QPlainTextEdit#pinMarkTextEditor {{"
            f' font-family: "{safe_fam}";'
            f" font-size: {logical_px}px;"
            f" font-weight: {weight_css};"
            f" font-style: {italic_css};"
            f" background: {bg_css};"
            f" color: {style.color};"
            f" border: 1px dashed #3388ff;"
            f" border-radius: 4px;"
            f" padding: 2px 5px;"
            f" selection-background-color: rgba(51, 136, 255, 96);"
            f"}}"
        )
        self.setFont(font)
        self.document().setDefaultFont(font)
        pal = self.palette()
        pal.setColor(QPalette.ColorRole.Base, QColor(0, 0, 0, 0))
        pal.setColor(QPalette.ColorRole.Text, QColor(style.color))
        self.setPalette(pal)
        app = QApplication.instance()
        is_offscreen = app is not None and app.platformName() == "offscreen"
        if not is_offscreen and style.text_outline:
            fg_col = QColor(style.color)
            ol_col = QColor(style.text_outline_color)
            if not ol_col.isValid():
                ol_col = QColor("#ffffff")
            if fg_col.lightnessF() > 0.86 and ol_col.lightnessF() > 0.85:
                ol_col = QColor(24, 24, 27, 215)
            else:
                ol_col.setAlpha(215)
            if self._halo_effect is None:
                self._halo_effect = QGraphicsDropShadowEffect(self.viewport())
                self.viewport().setGraphicsEffect(self._halo_effect)
            self._halo_effect.setBlurRadius(max(3.5, min(6.5, logical_px * 0.20)))
            self._halo_effect.setOffset(0.0, 0.0)
            self._halo_effect.setColor(ol_col)
            self._halo_effect.setEnabled(True)
        elif self._halo_effect is not None:
            self._halo_effect.setEnabled(False)
        self._sync_size()

    def _sync_size(self) -> None:
        content = self.pin.content_rect()
        max_w = max(64, round(content.right()) - self.x() - 4)
        max_h = max(28, round(content.bottom()) - self.y() - 4)
        fm = QFontMetricsF(self.font())
        lines = (self.toPlainText() or "输入文字").split("\n")
        longest = max((fm.horizontalAdvance(line or " ") for line in lines), default=60.0)
        needed_w = round(longest + 26)
        needed_h = round(max(1, len(lines)) * fm.height() + 12)
        self.setFixedSize(min(max_w, max(96, needed_w)), min(max_h, max(28, needed_h)))

    def keyPressEvent(self, event) -> None:
        key = event.key()
        if key in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
            if event.modifiers() & Qt.KeyboardModifier.ShiftModifier:
                self.insertPlainText("\n")
            else:
                self.returnPressed.emit()
            event.accept()
            return
        if key == Qt.Key.Key_Escape:
            self.pin.cancel_mark_text_editor()
            event.accept()
            return
        super().keyPressEvent(event)


class PinPenetrationBar(QWidget):
    """Floating topmost recovery bar for a click-through PinWindow (0x14009fb50)."""

    def __init__(self, pin: PinWindow):
        super().__init__(
            None,
            Qt.WindowType.Tool
            | Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.WindowStaysOnTopHint,
        )
        self.pin = pin
        self.setWindowTitle("PixelPin 穿透控制条")
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating)

        outer = QHBoxLayout(self)
        outer.setContentsMargins(0, 0, 0, 0)
        panel = QFrame(self)
        panel.setObjectName("penetrationBar")
        panel.setStyleSheet(
            "QFrame#penetrationBar {"
            "  background-color: rgba(255, 255, 255, 245);"
            "  border: 1px solid #dddddd;"
            "  border-radius: 6px;"
            "}"
        )
        row = QHBoxLayout(panel)
        row.setContentsMargins(8, 4, 8, 4)
        row.setSpacing(8)

        self.drag_handle = _BarDragHandle(panel)
        self.drag_handle.dragged.connect(self._move_pin_by)
        row.addWidget(self.drag_handle)

        sep = QFrame(panel)
        sep.setFrameShape(QFrame.Shape.VLine)
        sep.setStyleSheet("color:#dddddd;")
        row.addWidget(sep)

        opacity_title = QLabel("透明度", panel)
        opacity_title.setStyleSheet("color:#555555; font-size:12px;")
        row.addWidget(opacity_title)

        self.opacity_slider = QSlider(Qt.Orientation.Horizontal, panel)
        self.opacity_slider.setRange(10, 100)
        self.opacity_slider.setSingleStep(1)
        self.opacity_slider.setPageStep(5)
        self.opacity_slider.setFixedHeight(22)
        self.opacity_slider.setMinimumWidth(112)
        self.opacity_slider.setToolTip("鼠标穿透透明度")
        self.opacity_slider.valueChanged.connect(self._slider_changed)
        row.addWidget(self.opacity_slider)

        self.opacity_value_label = QLabel("50%", panel)
        self.opacity_value_label.setMinimumWidth(34)
        self.opacity_value_label.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
        self.opacity_value_label.setStyleSheet("color:#3388ff; font-size:12px;")
        row.addWidget(self.opacity_value_label)

        self.exit_button = QPushButton("退出鼠标穿透", panel)
        self.exit_button.setCursor(Qt.CursorShape.PointingHandCursor)
        self.exit_button.setToolTip("退出鼠标穿透并恢复原透明度")
        self.exit_button.setStyleSheet(
            "QPushButton {"
            "  background:white; color:#333333; border:1px solid #dddddd;"
            "  border-radius:4px; padding:3px 9px; font-size:12px;"
            "}"
            "QPushButton:hover { background:#eef5ff; border-color:#3388ff; }"
        )
        self.exit_button.clicked.connect(lambda: self.pin.set_click_through(False))
        row.addWidget(self.exit_button)

        outer.addWidget(panel)
        self.adjustSize()
        self.sync_from_pin()

    def _move_pin_by(self, delta: QPoint):
        self.pin.move(self.pin.pos() + delta)

    def _slider_changed(self, value: int):
        self.opacity_value_label.setText(f"{int(value)}%")
        self.pin.set_opacity(value / 100.0)

    def sync_from_pin(self):
        pct = max(10, min(100, round(self.pin.opacity * 100)))
        with QSignalBlocker(self.opacity_slider):
            self.opacity_slider.setValue(pct)
        self.opacity_value_label.setText(f"{pct}%")


class PinLockTipToast(QWidget):
    """Non-activating floating toast above a pin window for lock/unlock feedback."""

    DURATION_MS = 1500

    def __init__(self, pin: PinWindow):
        super().__init__(
            None,
            Qt.WindowType.ToolTip
            | Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.WindowStaysOnTopHint
            | Qt.WindowType.WindowTransparentForInput
            | Qt.WindowType.WindowDoesNotAcceptFocus,
        )
        self.pin = pin
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating)
        self.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents)

        outer = QHBoxLayout(self)
        outer.setContentsMargins(0, 0, 0, 0)
        self.label = QLabel(self)
        self.label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.label.setStyleSheet(
            "QLabel {"
            "  background: rgba(32, 34, 38, 218);"
            "  color: #ffffff;"
            "  border-radius: 6px;"
            "  padding: 5px 12px;"
            "  font-size: 12px;"
            "}"
        )
        outer.addWidget(self.label)

        self._timer = QTimer(self)
        self._timer.setSingleShot(True)
        self._timer.timeout.connect(self.hide)

    def show_message(self, text: str):
        self.label.setText(text)
        self.adjustSize()
        self.reposition()
        if self.pin.isVisible() and not self.pin._closed:
            self.show()
            self.raise_()
        self._timer.start(self.DURATION_MS)

    def reposition(self):
        rect = self.pin.content_global_rect()
        x = rect.center().x() - self.width() // 2
        y = rect.top() + 10 if rect.height() >= self.height() + 20 else rect.center().y() - self.height() // 2
        self.move(x, y)


class PinConfirmDialog(QDialog):
    """Non-modal secondary confirmation card for pin close or destroy (0x1401f5020)."""

    def __init__(self, message: str, parent: QWidget | None = None) -> None:
        super().__init__(
            parent,
            Qt.WindowType.Dialog
            | Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.WindowStaysOnTopHint,
        )
        self.setObjectName("pinConfirmDialog")
        self.setWindowTitle("关闭确认")
        self.setFixedWidth(320)
        self.setStyleSheet(_card_dialog_stylesheet("pinConfirmDialog"))

        layout = QVBoxLayout(self)
        layout.setContentsMargins(16, 12, 16, 14)
        layout.setSpacing(12)

        header = QHBoxLayout()
        header.addSpacing(24)
        header.addWidget(QLabel("关闭确认"), 1, Qt.AlignmentFlag.AlignCenter)
        close_btn = QPushButton("×")
        close_btn.setObjectName("closeEditor")
        close_btn.setFixedWidth(24)
        close_btn.clicked.connect(self.reject)
        header.addWidget(close_btn)
        layout.addLayout(header)

        self.message_label = QLabel(message)
        self.message_label.setWordWrap(True)
        layout.addWidget(self.message_label)

        footer = QHBoxLayout()
        self.dont_ask_checkbox = QCheckBox("不再提示")
        footer.addWidget(self.dont_ask_checkbox)
        footer.addStretch()
        self.no_button = QPushButton("否")
        self.no_button.clicked.connect(self.reject)
        self.yes_button = QPushButton("是")
        self.yes_button.setObjectName("applySelection")
        self.yes_button.setDefault(True)
        self.yes_button.setAutoDefault(True)
        self.yes_button.clicked.connect(self.accept)
        footer.addWidget(self.no_button)
        footer.addWidget(self.yes_button)
        layout.addLayout(footer)

    def keyPressEvent(self, event) -> None:
        key = event.key()
        if key in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
            self.accept()
            event.accept()
            return
        if key == Qt.Key.Key_Escape:
            self.reject()
            event.accept()
            return
        super().keyPressEvent(event)


class PinTaskbarPromptDialog(QDialog):
    """First-time non-modal prompt when unpinning a pin from topmost (`0x1400c0780`)."""

    def __init__(self, parent: QWidget | None = None):
        super().__init__(
            parent,
            Qt.WindowType.Dialog
            | Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.WindowStaysOnTopHint,
        )
        self.setModal(False)
        self.setObjectName("pinTaskbarPromptDialog")
        self.setWindowTitle(TASKBAR_PROMPT_TITLE)
        self.setFixedWidth(340)
        self.setStyleSheet(_card_dialog_stylesheet("pinTaskbarPromptDialog"))

        layout = QVBoxLayout(self)
        layout.setContentsMargins(16, 12, 16, 14)
        layout.setSpacing(12)

        header = QHBoxLayout()
        header.addWidget(QLabel(TASKBAR_PROMPT_TITLE), 1, Qt.AlignmentFlag.AlignCenter)
        close_btn = QPushButton("×")
        close_btn.setObjectName("closeEditor")
        close_btn.setFixedWidth(24)
        close_btn.clicked.connect(self.reject)
        header.addWidget(close_btn)
        layout.addLayout(header)

        self.message_label = QLabel(TASKBAR_PROMPT_MESSAGE)
        self.message_label.setWordWrap(True)
        layout.addWidget(self.message_label)

        footer = QHBoxLayout()
        footer.addStretch()
        self.hide_button = QPushButton(TASKBAR_PROMPT_HIDE_TEXT)
        self.hide_button.clicked.connect(self.reject)
        self.show_button = QPushButton(TASKBAR_PROMPT_SHOW_TEXT)
        self.show_button.setObjectName("applySelection")
        self.show_button.setDefault(True)
        self.show_button.setAutoDefault(True)
        self.show_button.clicked.connect(self.accept)
        footer.addWidget(self.hide_button)
        footer.addWidget(self.show_button)
        layout.addLayout(footer)

    def keyPressEvent(self, event) -> None:
        key = event.key()
        if key in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
            self.accept()
            event.accept()
            return
        if key == Qt.Key.Key_Escape:
            self.reject()
            event.accept()
            return
        super().keyPressEvent(event)


class PinTitleBar(QLineEdit):
    """Floating caption bar anchored at bottom-center or top-center of a PinWindow (`0x1400bd7e0`)."""

    title_committed = Signal(str)

    def __init__(self, pin: PinWindow):
        flags = Qt.WindowType.Tool | Qt.WindowType.FramelessWindowHint
        if pin.always_on_top:
            flags |= Qt.WindowType.WindowStaysOnTopHint
        super().__init__(pin)
        self.pin = pin
        self._before_edit_text = ""
        self._committing = False
        self.setWindowFlags(flags)
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
        self.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.setPlaceholderText(PIN_TITLE_PLACEHOLDER)
        self.setReadOnly(True)
        self.setProperty("editing", False)
        self.setStyleSheet(
            "QLineEdit { background: rgba(34, 38, 44, 216); color: #ffffff; "
            "border: 1px solid rgba(255, 255, 255, 45); border-radius: 5px; "
            "padding: 2px 8px; font-size: 12px; }"
            "QLineEdit[editing='true'] { background: rgba(255, 255, 255, 248); color: #1f2329; "
            "border: 1px solid #3388ff; }"
        )

    def _refresh_style(self, editing: bool) -> None:
        self.setProperty("editing", editing)
        self.style().unpolish(self)
        self.style().polish(self)

    def set_display_text(self, text: str) -> None:
        self.setReadOnly(True)
        self._refresh_style(False)
        self.setText(text)
        self.deselect()
        self.reposition()

    def begin_editing(self) -> None:
        self._before_edit_text = self.text()
        self.setReadOnly(False)
        self._refresh_style(True)
        self.reposition()
        if self.pin.isVisible() and not self.pin._closed:
            self.show()
            self.raise_()
        self.activateWindow()
        self.setFocus()
        self.selectAll()

    def commit_edit(self) -> None:
        if self.isReadOnly() or self._committing:
            return
        self._committing = True
        try:
            text = self.text()
            self.setReadOnly(True)
            self._refresh_style(False)
            self.deselect()
            self.title_committed.emit(text)
        finally:
            self._committing = False

    def cancel_edit(self) -> None:
        if self.isReadOnly() or self._committing:
            return
        self.setText(self._before_edit_text)
        self.commit_edit()

    def reposition(self) -> QRect:
        fm = QFontMetrics(self.font())
        x_adv = max(1, fm.horizontalAdvance("x"))
        text_adv = fm.horizontalAdvance(self.text())
        width = compute_pin_title_width(
            base_size_hint_width=self.sizeHint().width(),
            x_glyph_advance=x_adv,
            text_pixel_advance=text_adv,
            text_char_len=len(self.text()),
            editing=not self.isReadOnly(),
        )
        height = max(22, self.sizeHint().height())
        rect = place_pin_title_rect(
            self.pin.geometry(),
            QSize(width, height),
            self.pin.preferences.pin_title_position,
            margin=self.pin.MARGIN,
        )
        self.setGeometry(rect)
        return rect

    def sync_topmost(self) -> None:
        apply_window_topmost(self, self.pin.always_on_top, activate=False)

    def mouseDoubleClickEvent(self, event) -> None:
        if (
            event.button() == Qt.MouseButton.LeftButton
            and self.isReadOnly()
            and not self.pin.is_lock_prohibited(PinLockType.DISABLE_MOVE)
        ):
            self.begin_editing()
            event.accept()
            return
        super().mouseDoubleClickEvent(event)

    def keyPressEvent(self, event) -> None:
        if not self.isReadOnly():
            if event.key() in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
                self.commit_edit()
                event.accept()
                return
            if event.key() == Qt.Key.Key_Escape:
                self.cancel_edit()
                event.accept()
                return
        super().keyPressEvent(event)

    def focusOutEvent(self, event) -> None:
        super().focusOutEvent(event)
        if not self.isReadOnly():
            self.commit_edit()


class PinWindow(QWidget):
    closed = Signal(object)
    save_requested = Signal(object)
    state_changed = Signal()
    snapshot_changed = Signal()
    shake_requested = Signal(object)
    confirmation_flags_changed = Signal(int)
    taskbar_icon_preference_changed = Signal(bool)
    MARGIN = SHADOW_MARGIN
    THUMBNAIL_SIZE = DEFAULT_THUMBNAIL_SIZE

    def __init__(
        self, image: QImage, origin_rect=None, mappings=None, preferences=None,
        *, border_radius: float = 0.0,
    ):
        super().__init__(
            None,
            Qt.WindowType.Tool
            | Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.WindowStaysOnTopHint,
        )
        if image.isNull():
            raise ValueError("无法贴出空图片")
        from utils.settings import Settings
        self.preferences=preferences or Settings()
        self.copy_handler=None
        self.text_copy_handler=None
        self.ocr_confirm_handler=None
        self.ai_recognize_handler=None
        self.image_edit_handler=None
        self.print_handler=None
        self.replace_handler=None
        self.image = image
        self.image_digest = compute_pin_image_digest(self.image)
        self._display_image: QImage | None = None
        self.translation_status = ""
        self.translation = None
        self.drag_offset: QPoint | None = None
        self._shake = PinShake()
        self._attention_shake_anim: QPropertyAnimation | None = None
        self.attention_shake_count = 0
        self._resize_handle: str | None = None
        self._resize_start_global = QPointF()
        self._resize_start_content = QRectF()
        self._resize_start_crop = QRectF()
        self._hover_handle: str | None = None

        self.zoom = 1.0
        self.opacity = self.preferences.pin_default_opacity/100
        self.setWindowOpacity(self.opacity)
        self.click_through = False
        self.always_on_top = True
        self.shown_in_taskbar = False
        self.locked = False
        self.thumbnail_mode = False
        self._saved_normal_zoom = 1.0
        self._saved_normal_pos = QPoint()
        self._mid_saved_opacity = 1.0
        self._mid_saved_zoom = 1.0
        self._thumb_moved = False
        self._thumb_source_rect = QRectF(0, 0, image.width(), image.height())
        self._thumb_size = QSize(self.THUMBNAIL_SIZE, self.THUMBNAIL_SIZE)
        self._opacity_before_penetration: float | None = None
        self._backdrop_cache: tuple[QSize, int, float, bool, float, QPixmap] | None = None
        self._border_radius = 0.0
        self.set_border_radius(border_radius)
        self._shadow_frame = None
        self._shadow_timer = QTimer(self, interval=SHADOW_FRAME_INTERVAL_MS)
        self._shadow_timer.timeout.connect(self._advance_shadow_entrance)
        self.penetration_bar: PinPenetrationBar | None = None
        self.title_bar: PinTitleBar | None = None
        self.pin_title: str = ""
        self.lock_tip_toast: PinLockTipToast | None = None
        self.confirm_dialog: PinConfirmDialog | None = None
        self.taskbar_prompt_dialog: PinTaskbarPromptDialog | None = None
        self._native_topmost_executor = None
        self._native_taskbar_executor = None
        self._confirm_cooldown_until = 0.0
        self.last_lock_tip: str | None = None
        self.lock_tip_history: list[str] = []
        self.last_topmost_tip: str | None = None
        self.topmost_tip_history: list[str] = []
        self._locked_press_global: QPointF | None = None
        self._locked_drag_tip_shown = False
        self._press_click_code: int = 0
        self._press_global_pos = QPointF()
        self._press_drag_moved = False
        self._handled_click_on_press = False
        self._suppress_release_click = False
        self._suppress_next_context_menu = False
        self._roi_pan_active = False
        self._roi_pan_start_global = QPointF()
        self._roi_pan_start_crop = QRectF()
        self._roi_select_active = False
        self._roi_select_start_local = QPointF()
        self._roi_select_current_local = QPointF()
        self._copy_all_on_ocr_done = False
        self.annotations = AnnotationStack()
        self.markup_bar: PinMarkupToolbar | None = None
        self._markup_bar_open = False
        self.active_mark_tool: str | None = None
        init_mark_state = load_mark_state()
        init_txt_style = init_mark_state.get("text_style")
        self.mark_style = (
            AnnotationStyle(**init_txt_style).normalized()
            if isinstance(init_txt_style, dict)
            else AnnotationStyle()
        )
        self.watermark_state: WatermarkState = load_watermark_state()
        self.auto_mosaic_state: AutoMosaicState = load_auto_mosaic_state()
        self.auto_mosaic_ocr_detector = None
        self._pin_auto_mosaic_candidates: tuple[AutoMosaicCandidate, ...] | None = None
        self._pin_auto_mosaic_initialized: bool = False
        self._hovered_pin_auto_mosaic_index: int | None = None
        self.hide_annotations = False
        self._mark_drawing = False
        self._mark_start_src: tuple[int, int] | None = None
        self._mark_current_src: tuple[int, int] | None = None
        self._mark_points_src: list[tuple[int, int]] = []
        self._mark_shift_held = False
        self._mark_text_editor: QLineEdit | None = None
        self._mark_text_pos_src: tuple[int, int] | None = None
        self._editing_pin_text_index: int | None = None
        self._focused_pin_mark_index: int | None = None
        self._unblurred_pin_mark_index: int | None = None
        self._pin_secondary_drag_state: tuple[
            int, str, tuple[int, int], AnnotationItem, tuple[AnnotationItem, ...]
        ] | None = None
        self._pin_drag_preview_items: tuple[AnnotationItem, ...] | None = None
        self._syncing_pin_style_from_focus: bool = False
        self._pin_mosaic_cache: dict[tuple[str, int], QImage] = {}
        self.multi_select_manager: PinMultiSelectManager = default_multi_select_manager()
        self.multi_selected: bool = False
        self._in_batch_close: bool = False
        self._content_drag_pending: bool = False
        self._active_content_drag: QDrag | None = None
        self.drag_exec_handler = None
        self.ocr_result = None
        self.ocr_data = OcrSelectionData()
        self.text_selectable: bool = bool(getattr(self.preferences, "pin_default_text_selectable", True))
        self._ocr_state: int = 0
        self.last_ocr_tip: str | None = None
        self._active_ocr_dialog = None
        self._ocr_hide_reasons: set[str] = set()
        self._ocr_anchor = -1
        self._ocr_first = -1
        self._ocr_last = -1
        self._ocr_runner: AsyncOcrRunner | None = None
        self._ocr_request_id = 0
        self._ocr_starting = False
        self.ocr_runner_factory = AsyncOcrRunner
        self.record_close_history = True
        self.window_roi_session = None
        self.convert_to_image_pin_handler = None
        self._closed = False

        self.setWindowTitle("PixelPin 贴图")
        self.setMouseTracking(True)
        self.setAcceptDrops(True)
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        self.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating)
        self.setCursor(Qt.CursorShape.OpenHandCursor)

        placement = self.preferences.pin_position
        cursor = QCursor.pos()
        logical_origin = None
        if placement == 0 and origin_rect is not None:
            screen, logical_origin = self._resolve_origin(origin_rect, mappings)
        else:
            primary = QApplication.primaryScreen()
            screen = primary if placement == 2 else QApplication.screenAt(cursor) or primary
        self._dpr = screen.devicePixelRatio()
        self.winId()
        self.windowHandle().setScreen(screen)
        self.windowHandle().screenChanged.connect(self.screen_changed)
        available = screen.availableGeometry()

        if origin_rect is not None:
            self.resize(
                max(1, round(self.image.width() / self._dpr)) + self.MARGIN * 2,
                max(1, round(self.image.height() / self._dpr)) + self.MARGIN * 2,
            )
        else:
            initial_scale = (fit_scale_for_screen(self.image.size(), self._dpr, available, ratio=0.8)
                             if self.preferences.pin_auto_shrink else 1.)
            self.set_zoom(initial_scale)
        if logical_origin is not None:
            self.move(round(logical_origin.x()) - self.MARGIN, round(logical_origin.y()) - self.MARGIN)
        else:
            frame = QRect(QPoint(), self.size())
            frame.moveCenter(cursor if placement == 1 else available.center())
            if placement == 1 or available.contains(frame):
                self.move(frame.topLeft())
            else:
                self.move(clamp_rect_to_screen(self.size(), available.center(), available))

        self._sync_taskbar_icon()
        self._sync_ocr_layer_mode()
        self.update_tooltip()

    @staticmethod
    def _resolve_origin(origin_rect, mappings=None) -> tuple[ object, QPointF ]:
        app = QApplication.instance()
        resolved_mappings = list(mappings) if mappings is not None else []
        if not resolved_mappings and app is not None:
            try:
                from core.windows import screen_mappings

                resolved_mappings = screen_mappings(app)
            except Exception:
                resolved_mappings = []

        best_mapping = None
        best_area = 0
        for mapping in resolved_mappings:
            inter = mapping.physical.intersection(origin_rect)
            area = inter.width * inter.height if inter is not None else 0
            if area > best_area:
                best_area = area
                best_mapping = mapping
            elif best_mapping is None and mapping.physical.contains((origin_rect.x, origin_rect.y)):
                best_mapping = mapping

        if best_mapping is not None and app is not None:
            lx, ly = best_mapping.physical_to_local(origin_rect.x, origin_rect.y)
            logical_pt = QPointF(best_mapping.logical.x + lx, best_mapping.logical.y + ly)
            for screen in app.screens():
                geo = screen.geometry()
                if (geo.x(), geo.y(), geo.width(), geo.height()) == (
                    best_mapping.logical.x,
                    best_mapping.logical.y,
                    best_mapping.logical.width,
                    best_mapping.logical.height,
                ):
                    return screen, logical_pt
            fallback_screen = QApplication.screenAt(logical_pt.toPoint()) or QApplication.primaryScreen()
            return fallback_screen, logical_pt

        probe = QPoint(origin_rect.x, origin_rect.y)
        screen = QApplication.screenAt(probe) or QApplication.primaryScreen()
        dpr = max(0.1, screen.devicePixelRatio())
        geo = screen.geometry()
        return screen, QPointF(geo.x() + (origin_rect.x - geo.x()) / dpr,
                               geo.y() + (origin_rect.y - geo.y()) / dpr)

    def set_preferences(self,settings):
        """Refresh interaction preferences without resetting the current pin."""
        self.preferences=settings
        self._backdrop_cache=None
        if self.locked:
            self.setCursor(
                Qt.CursorShape.ArrowCursor
                if self.is_lock_prohibited(PinLockType.DISABLE_MOVE)
                else Qt.CursorShape.OpenHandCursor
            )
        if not self.preferences.pin_show_lock_tips and self.lock_tip_toast is not None:
            self.lock_tip_toast.hide()
        self._sync_taskbar_icon()
        self._sync_title_bar()
        self._sync_penetration_bar()
        self._sync_ocr_layer_mode()
        if self.markup_bar is not None:
            self.markup_bar.set_icon_size_level(int(getattr(self.preferences, "toolbar_icon_size", 1)))
            raw_buttons = str(getattr(self.preferences, "mark_toolbar_buttons", DEFAULT_MARK_TOOLBAR_BUTTONS))
            allowed = parse_mark_toolbar_buttons(raw_buttons)
            if self.active_mark_tool is not None and self.active_mark_tool not in allowed:
                self.set_active_mark_tool(None)
            self.markup_bar.set_visible_tool_slots(raw_buttons)
            self._sync_markup_bar()
        self.update()

    def export_image(self):
        if self.window_roi_session is not None:
            live = self.window_roi_session.capture_current_image(fallback=self.image)
            base = live if not live.isNull() else self.display_image
            if self.preferences.pin_export_original:
                return base
            if self.annotations.items and not self.hide_annotations:
                return render_annotations_on_image(
                    base,
                    PixelRect(0, 0, base.width(), base.height()),
                    self.annotations.items,
                )
            return base
        if self.preferences.pin_export_original:
            return self.image
        base = self.display_image
        if self.annotations.items and not self.hide_annotations:
            return render_annotations_on_image(
                base,
                PixelRect(0, 0, base.width(), base.height()),
                self.annotations.items,
            )
        return base

    def _physical_content_dest_rect(self) -> PixelRect:
        c = self.content_rect()
        dpr = max(1.0, float(self._dpr))
        return PixelRect(
            int(round(c.x() * dpr)),
            int(round(c.y() * dpr)),
            max(1, int(round(c.width() * dpr))),
            max(1, int(round(c.height() * dpr))),
        )

    def attach_window_roi_session(self, session) -> bool:
        """Bind a live `WindowRoiSession` (`PinWindowWinRoi`, `0x1401034b0`)."""
        self.record_close_history = False
        self.text_selectable = False
        self._sync_ocr_layer_mode()
        self.window_roi_session = session
        session.stateChanged.connect(lambda _s: self.update())
        ok = session.start(int(self.winId()), self._physical_content_dest_rect())
        if not ok:
            self.window_roi_session = None
            return False
        self.update_tooltip()
        self.update()
        return True

    def convert_to_image_pin(self):
        """Convert live window pin to static image pin (`0x140105580`)."""
        if self.window_roi_session is not None and callable(self.convert_to_image_pin_handler):
            return self.convert_to_image_pin_handler(self)
        return None

    @classmethod
    def from_snapshot(cls, snapshot: PinSnapshot, preferences=None) -> PinWindow:
        pin = cls(snapshot.image.copy(), preferences=preferences)
        pin.set_display_image(snapshot.display_image)
        pin._saved_normal_zoom = snapshot.saved_normal_zoom
        pin.set_always_on_top(snapshot.always_on_top)
        pin.set_opacity(snapshot.opacity)
        if snapshot.thumbnail_mode and not snapshot.thumb_source_rect.isEmpty():
            pin.zoom = snapshot.zoom
            pin.thumbnail_mode = True
            pin._thumb_source_rect = QRectF(snapshot.thumb_source_rect)
            pin._thumb_size = QSize(snapshot.thumb_size)
            pin.resize(
                pin._thumb_size.width() + pin.MARGIN * 2,
                pin._thumb_size.height() + pin.MARGIN * 2,
            )
            pin.move(snapshot.pos)
        else:
            pin.set_zoom(snapshot.zoom)
            pin.move(snapshot.pos)
        if pin.preferences.pin_ensure_displayed:
            pin.ensure_displayed()
        if snapshot.locked:
            pin.set_locked(True, show_tip=False)
        if snapshot.title:
            pin.set_pin_title(snapshot.title)
        if snapshot.text_selectable is not None:
            pin.text_selectable = bool(snapshot.text_selectable)
        pin._sync_ocr_layer_mode()
        pin.update_tooltip()
        return pin

    def snapshot(self) -> PinSnapshot:
        effective_opacity = (
            self._opacity_before_penetration
            if self.click_through and self._opacity_before_penetration is not None
            else self.opacity
        )
        return PinSnapshot(
            image=QImage(self.image),
            pos=QPoint(self.pos()),
            zoom=self.zoom,
            opacity=effective_opacity,
            always_on_top=self.always_on_top,
            locked=self.locked,
            thumbnail_mode=self.thumbnail_mode,
            saved_normal_zoom=self._saved_normal_zoom,
            thumb_source_rect=QRectF(self._thumb_source_rect),
            thumb_size=QSize(self._thumb_size),
            display_image=QImage(self._display_image) if self._display_image is not None else None,
            title=self.pin_title,
            text_selectable=self.text_selectable,
        )

    @property
    def display_image(self) -> QImage:
        return self._display_image if self._display_image is not None else self.image

    def set_display_image(self, image: QImage | None):
        if image is not None and (image.isNull() or image.size() != self.image.size()):
            raise ValueError("覆盖图像必须与原图尺寸一致")
        self._display_image = image.copy() if image is not None else None
        self._pin_mosaic_cache.clear()
        self.update()
        self.snapshot_changed.emit()

    def set_translation_status(self, message: str):
        self.translation_status = message
        self.update_tooltip()

    def content_rect(self) -> QRectF:
        return QRectF(
            self.MARGIN,
            self.MARGIN,
            max(1, self.width() - self.MARGIN * 2),
            max(1, self.height() - self.MARGIN * 2),
        )

    def content_global_rect(self) -> QRect:
        content = self.content_rect()
        return QRect(
            self.x() + round(content.left()),
            self.y() + round(content.top()),
            round(content.width()),
            round(content.height()),
        )

    def ensure_displayed(self):
        screen = QApplication.screenAt(self.content_global_rect().center()) or self.screen() or QApplication.primaryScreen()
        if screen is None:
            return
        available = screen.availableGeometry()
        ok, _ = ensure_pin_visible(self.content_global_rect(), available)
        if not ok:
            primary = QApplication.primaryScreen() or screen
            avail = primary.availableGeometry()
            self._dpr = primary.devicePixelRatio()
            if not self.thumbnail_mode:
                self.set_zoom(fit_scale_for_screen(self.image.size(), self._dpr, avail, ratio=0.8))
            self.move(clamp_rect_to_screen(self.size(), avail.center(), avail))

    def zoom_bounds(self):
        maximum = min(
            8.0,
            8192 / max(self.image.width(), self.image.height()),
            math.sqrt(16_000_000 / (self.image.width() * self.image.height())),
        )
        return min(0.05, maximum), maximum

    def set_zoom(self, value, anchor=None):
        minimum, maximum = self.zoom_bounds()
        value = max(minimum, min(maximum, float(value)))
        if self.thumbnail_mode:
            new_zoom, new_crop, new_thumb_size, new_pos = scale_thumbnail_geometry(
                mode=self.preferences.pin_thumbnail_zoom_mode,
                target_zoom=value,
                zoom_bounds=(minimum, maximum),
                image_size=self.image.size(),
                dpr=self._dpr,
                current_crop=self._thumb_source_rect,
                current_thumb_size=self._thumb_size,
                current_window_pos=self.pos(),
                anchor_local=QPointF(anchor) if anchor is not None else None,
                margin=self.MARGIN,
            )
            self.zoom = new_zoom
            self._thumb_source_rect = new_crop
            if new_thumb_size != self._thumb_size:
                self._thumb_size = new_thumb_size
                self.resize(
                    new_thumb_size.width() + self.MARGIN * 2,
                    new_thumb_size.height() + self.MARGIN * 2,
                )
            if new_pos != self.pos():
                self._thumb_moved = True
                self.move(new_pos)
            self._sync_penetration_bar()
            self._sync_markup_bar()
            self.update_tooltip()
            self.update()
            self.state_changed.emit()
            return

        old = self.content_rect()
        anchor = QPointF(anchor) if anchor is not None else old.center()
        rx = max(0.0, min(1.0, (anchor.x() - self.MARGIN) / max(1.0, old.width())))
        ry = max(0.0, min(1.0, (anchor.y() - self.MARGIN) / max(1.0, old.height())))
        old_position = QPointF(self.pos()) + anchor
        self.zoom = value
        self.resize(
            max(1, round(self.image.width() * value / self._dpr)) + self.MARGIN * 2,
            max(1, round(self.image.height() * value / self._dpr)) + self.MARGIN * 2,
        )
        rect = self.content_rect()
        self.move(
            (old_position - QPointF(self.MARGIN + rx * rect.width(), self.MARGIN + ry * rect.height())).toPoint()
        )
        self._sync_penetration_bar()
        self._sync_markup_bar()
        self.update_tooltip()
        self.update()
        self.state_changed.emit()

    def fit_to_screen(self):
        if self.thumbnail_mode:
            self.set_thumbnail_mode(False)
        screen = self.screen() or QApplication.primaryScreen()
        available = screen.availableGeometry()
        self._dpr = screen.devicePixelRatio()
        self.set_zoom(fit_scale_for_screen(self.image.size(), self._dpr, available, ratio=0.8))
        self.move(clamp_rect_to_screen(self.size(), self.content_global_rect().center(), available))

    def screen_changed(self, screen):
        if screen is None:
            return
        self._dpr = screen.devicePixelRatio()
        self.set_zoom(self.zoom)
        if self.drag_offset is not None:
            self.drag_offset = QCursor.pos() - self.pos()

    def set_opacity(self, value):
        self.opacity = max(0.1, min(1.0, float(value)))
        self.setWindowOpacity(self.opacity)
        if self.penetration_bar is not None:
            self.penetration_bar.sync_from_pin()
        self.update_tooltip()
        self.state_changed.emit()

    def is_lock_prohibited(self, flag: PinLockType) -> bool:
        return is_pin_lock_prohibited(self.locked, self.preferences.pin_lock_type, int(flag))

    def show_lock_tip(self) -> str | None:
        message = lock_tip_message(self.locked, self.preferences.pin_show_lock_tips)
        if message is None:
            return None
        self.last_lock_tip = message
        self.lock_tip_history.append(message)
        if len(self.lock_tip_history) > 16:
            del self.lock_tip_history[:-16]
        if self.isVisible() and not self._closed:
            if self.lock_tip_toast is None:
                self.lock_tip_toast = PinLockTipToast(self)
            self.lock_tip_toast.show_message(message)
        return message

    def set_locked(self, locked: bool, *, show_tip: bool = True):
        locked = bool(locked)
        if self.locked == locked:
            return
        self.locked = locked
        self.drag_offset = None
        self._resize_handle = None
        self._hover_handle = None
        self._locked_press_global = None
        self._locked_drag_tip_shown = False
        self.setCursor(
            Qt.CursorShape.ArrowCursor
            if self.is_lock_prohibited(PinLockType.DISABLE_MOVE)
            else Qt.CursorShape.OpenHandCursor
        )
        self.update_tooltip()
        self.update()
        if show_tip:
            self.show_lock_tip()
        self.state_changed.emit()

    def _sync_taskbar_icon(self) -> bool:
        target = resolve_pin_show_in_taskbar(
            self.always_on_top,
            bool(self.preferences.pin_show_taskbar_when_unpinned),
        )
        self.shown_in_taskbar = target
        apply_window_show_in_taskbar(
            self,
            target,
            native_executor=self._native_taskbar_executor,
        )
        return target

    def _show_topmost_tip(self, enabled: bool) -> str:
        message = topmost_tip_message(enabled)
        self.last_topmost_tip = message
        self.topmost_tip_history.append(message)
        if len(self.topmost_tip_history) > 16:
            del self.topmost_tip_history[:-16]
        if self.isVisible() and not self._closed:
            if self.lock_tip_toast is None:
                self.lock_tip_toast = PinLockTipToast(self)
            self.lock_tip_toast.show_message(message)
        return message

    def _prompt_taskbar_icon_on_unpin(self) -> None:
        if self._closed or self.taskbar_prompt_dialog is not None:
            return
        dialog = PinTaskbarPromptDialog(None)
        self.taskbar_prompt_dialog = dialog

        def _on_finished(result: int) -> None:
            if self.taskbar_prompt_dialog is not dialog:
                dialog.deleteLater()
                return
            self.taskbar_prompt_dialog = None
            dialog.deleteLater()
            choice = result == QDialog.DialogCode.Accepted
            save_taskbar_dont_ask_again(True)
            self.preferences = replace(
                self.preferences,
                pin_show_taskbar_when_unpinned=choice,
            )
            self.taskbar_icon_preference_changed.emit(choice)
            if not self._closed:
                self._sync_taskbar_icon()
                self.state_changed.emit()

        dialog.finished.connect(_on_finished)
        dialog.adjustSize()
        rect = self.content_global_rect()
        dialog.move(
            rect.center().x() - dialog.width() // 2,
            rect.center().y() - dialog.height() // 2,
        )
        dialog.open()

    def set_always_on_top(self, enabled: bool, *, interactive: bool = False):
        enabled = bool(enabled)
        if self.always_on_top == enabled:
            self._sync_taskbar_icon()
            return
        self.always_on_top = enabled
        apply_window_topmost(
            self,
            enabled,
            activate=False,
            native_executor=self._native_topmost_executor,
        )
        if enabled and self.taskbar_prompt_dialog is not None:
            dlg = self.taskbar_prompt_dialog
            self.taskbar_prompt_dialog = None
            dlg.close()
            dlg.deleteLater()
        elif should_prompt_taskbar_icon_on_unpin(
            enabled,
            dont_ask_again=load_taskbar_dont_ask_again(),
            interactive=interactive,
        ):
            self._prompt_taskbar_icon_on_unpin()
        self._sync_taskbar_icon()
        if self.title_bar is not None:
            self.title_bar.sync_topmost()
        if self.markup_bar is not None:
            self.markup_bar.sync_topmost(self.always_on_top)
        if interactive:
            self._show_topmost_tip(enabled)
        self.update_tooltip()
        self.state_changed.emit()

    def _ensure_title_bar(self) -> PinTitleBar:
        if self.title_bar is None:
            self.title_bar = PinTitleBar(self)
            self.title_bar.title_committed.connect(self._on_title_bar_committed)
        return self.title_bar

    def _destroy_title_bar(self) -> None:
        if self.title_bar is not None:
            bar = self.title_bar
            self.title_bar = None
            bar.hide()
            bar.close()
            bar.deleteLater()

    def _sync_title_bar(self) -> None:
        if self._closed or self.title_bar is None:
            return
        self.title_bar.reposition()
        if self.isVisible():
            if not self.title_bar.isVisible():
                self.title_bar.show()
            self.title_bar.raise_()
        else:
            self.title_bar.hide()

    def _on_title_bar_committed(self, text: str) -> None:
        self.set_pin_title(text)

    def set_pin_title(self, title: str) -> None:
        """Set or clear pin floating caption (`0x1400bdd80` / `0x1400d9af0`)."""
        title = str(title)
        changed = self.pin_title != title
        self.pin_title = title
        if not title:
            self._destroy_title_bar()
        else:
            bar = self._ensure_title_bar()
            bar.set_display_text(title)
            self._sync_title_bar()
        self.update_tooltip()
        if changed:
            self.snapshot_changed.emit()
            self.state_changed.emit()

    def start_title_edit(self) -> PinTitleBar:
        """Open floating caption editor and select existing text (`0x1400d99c0`)."""
        bar = self._ensure_title_bar()
        if self.pin_title and bar.text() != self.pin_title:
            bar.setText(self.pin_title)
        bar.begin_editing()
        return bar

    def is_markup_bar_visible(self) -> bool:
        """Return whether the floating pin markup bar is open (`0x1400c3800`)."""
        return bool(self._markup_bar_open and self.markup_bar is not None)

    def _destroy_markup_bar(self) -> None:
        self.commit_mark_text_editor()
        self._cancel_mark_drawing()
        self._unblurred_pin_mark_index = None
        self._focused_pin_mark_index = None
        self._pin_secondary_drag_state = None
        self._pin_drag_preview_items = None
        self._editing_pin_text_index = None
        self._markup_bar_open = False
        self.active_mark_tool = None
        if self.markup_bar is not None:
            bar = self.markup_bar
            self.markup_bar = None
            bar.hide()
            bar.close()
            bar.deleteLater()

    def _sync_markup_bar(self) -> None:
        if self._closed or self.markup_bar is None or not self._markup_bar_open:
            return
        self.markup_bar.sync_watermark_state(self.watermark_state)
        self.markup_bar.sync_auto_mosaic_state(self.auto_mosaic_state)
        self.markup_bar.sync_state(
            self.active_mark_tool,
            self.mark_style,
            self.annotations.can_undo,
        )
        if self.isVisible():
            self.markup_bar.reposition()
            if not self.markup_bar.isVisible():
                self.markup_bar.show()
            self.markup_bar.raise_()
        else:
            self.markup_bar.hide()

    def set_markup_bar_visible(self, visible: bool) -> bool:
        """Open or close floating pin annotation toolbar (`0x1400c3900`)."""
        visible = bool(visible)
        if not visible:
            if not self._markup_bar_open and self.markup_bar is None:
                return False
            self._destroy_markup_bar()
            self._apply_hover_cursor(QPointF(self.mapFromGlobal(QCursor.pos())))
            self.update()
            self.state_changed.emit()
            return True

        if self.click_through or self._closed:
            return False
        if self._markup_bar_open and self.markup_bar is not None:
            self._sync_markup_bar()
            return True

        state = load_mark_state()
        self.watermark_state = load_watermark_state()
        self.auto_mosaic_state = load_auto_mosaic_state()
        style = replace(
            self.mark_style,
            text_mode="text",
            eraser_rect_round_radius=float(state.get("eraser_rect_round_radius", 0.0) or 0.0),
        )
        if bool(getattr(self.preferences, "mark_remember_toolbar_selection", False)):
            subs = state.get("subtool_selections")
            if isinstance(subs, dict):
                style = replace(
                    style,
                    geometry_shape=str(subs.get("geometry_shape", style.geometry_shape)),
                    geometry_filled=bool(subs.get("geometry_filled", style.geometry_filled)),
                    pencil_mode=str(subs.get("pencil_mode", style.pencil_mode)),
                    arrow_mode=str(subs.get("arrow_mode", style.arrow_mode)),
                    mosaic_mode=str(subs.get("mosaic_mode", style.mosaic_mode)),
                    mosaic_draw_mode=str(subs.get("mosaic_draw_mode", style.mosaic_draw_mode)),
                    eraser_mode=str(subs.get("eraser_mode", style.eraser_mode)),
                    eraser_rect_round_radius=float(
                        subs.get("eraser_rect_round_radius", style.eraser_rect_round_radius)
                    ),
                    spotlight_mode=str(subs.get("spotlight_mode", style.spotlight_mode)),
                    spotlight_shape=str(subs.get("spotlight_shape", style.spotlight_shape)),
                    spotlight_magnification=float(
                        subs.get("spotlight_magnification", style.spotlight_magnification)
                    ),
                    spotlight_shadow=bool(subs.get("spotlight_shadow", style.spotlight_shadow)),
                    spotlight_erase_mark=bool(subs.get("spotlight_erase_mark", style.spotlight_erase_mark)),
                    spotlight_round_radius=float(
                        subs.get("spotlight_round_radius", style.spotlight_round_radius)
                    ),
                )
        shared_col = state.get("shared_color")
        if isinstance(shared_col, str):
            style = replace(style, color=shared_col)
        self.mark_style = style.normalized()

        icon_level = int(getattr(self.preferences, "toolbar_icon_size", 1))
        bar = PinMarkupToolbar(self, icon_size_level=icon_level)
        bar.sync_topmost(self.always_on_top)
        raw_buttons = str(getattr(self.preferences, "mark_toolbar_buttons", DEFAULT_MARK_TOOLBAR_BUTTONS))
        allowed = parse_mark_toolbar_buttons(raw_buttons)
        bar.set_visible_tool_slots(raw_buttons)
        bar.tool_selected.connect(self.set_active_mark_tool)
        bar.style_changed.connect(self.set_mark_style)
        bar.undo_requested.connect(self.undo_pin_annotation)
        bar.clear_requested.connect(self.clear_pin_annotations)
        bar.save_requested.connect(lambda: self.save_requested.emit(self.export_image()))
        bar.done_requested.connect(lambda: self.set_markup_bar_visible(False))
        bar.watermark_text_requested.connect(self.open_pin_watermark_dialog)
        bar.watermark_state_changed.connect(self.set_pin_watermark_state)
        bar.auto_mosaic_state_changed.connect(self.set_pin_auto_mosaic_state)

        self.markup_bar = bar
        self._markup_bar_open = True

        initial_tool: str | None = None
        if bool(getattr(self.preferences, "mark_remember_last_tool_pin", False)):
            remembered = state.get("last_pin_tool")
            if isinstance(remembered, str) and remembered in allowed:
                initial_tool = remembered
        self.set_active_mark_tool(initial_tool, persist=False)
        self._sync_markup_bar()
        self.state_changed.emit()
        return True

    def _effective_pin_watermark_color(self) -> str:
        if bool(getattr(self.preferences, "mark_same_color_for_all", False)):
            shared = load_mark_state().get("shared_color")
            if isinstance(shared, str):
                return shared
            return self.mark_style.color
        return self.watermark_state.color

    def _sync_pin_watermark(self, *, ensure_present: bool = False) -> bool:
        items = list(self.annotations.items)
        wm_indices = [idx for idx, it in enumerate(items) if isinstance(it, WatermarkAnnotation)]
        if not self.watermark_state.text.strip():
            if wm_indices:
                remaining = [it for it in items if not isinstance(it, WatermarkAnnotation)]
                changed = self.annotations.commit_snapshot(remaining)
                if changed:
                    self.snapshot_changed.emit()
                return changed
            return False
        col = self._effective_pin_watermark_color()
        if wm_indices:
            first = wm_indices[0]
            prev_wm = items[first]
            assert isinstance(prev_wm, WatermarkAnnotation)
            updated_wm = WatermarkAnnotation(
                text=self.watermark_state.text,
                color=col,
                font_family=self.watermark_state.font_family,
                font_size=self.watermark_state.font_size,
                opacity=self.watermark_state.opacity,
                angle=self.watermark_state.angle,
                gap=self.watermark_state.gap,
                position=self.watermark_state.position,
                outline=self.watermark_state.outline,
                created_at_ms=prev_wm.created_at_ms,
            )
            rebuilt = [
                updated_wm if idx == first else it
                for idx, it in enumerate(items)
                if idx == first or not isinstance(it, WatermarkAnnotation)
            ]
            changed = self.annotations.commit_snapshot(rebuilt)
            if changed:
                self.snapshot_changed.emit()
            return changed
        if ensure_present:
            added = self.annotations.add(
                WatermarkAnnotation(
                    text=self.watermark_state.text,
                    color=col,
                    font_family=self.watermark_state.font_family,
                    font_size=self.watermark_state.font_size,
                    opacity=self.watermark_state.opacity,
                    angle=self.watermark_state.angle,
                    gap=self.watermark_state.gap,
                    position=self.watermark_state.position,
                    outline=self.watermark_state.outline,
                    created_at_ms=int(time.time() * 1000),
                )
            )
            if added:
                self.snapshot_changed.emit()
            return added
        return False

    def set_pin_watermark_state(self, state: WatermarkState) -> None:
        self.watermark_state = save_watermark_state(state)
        is_wm = self.active_mark_tool == "text" and self.mark_style.text_mode == "watermark"
        self._sync_pin_watermark(ensure_present=is_wm and bool(self.watermark_state.text.strip()))
        self._sync_markup_bar()
        self.update()
        self.state_changed.emit()

    def set_pin_watermark_text(self, text: str) -> None:
        self.set_pin_watermark_state(replace(self.watermark_state, text=str(text)))

    def open_pin_watermark_dialog(self) -> None:
        self.commit_mark_text_editor()
        dlg = WatermarkInputDialog(self.watermark_state.text, self)
        if dlg.exec() == QDialog.DialogCode.Accepted:
            self.set_pin_watermark_text(dlg.watermark_text())

    def is_pin_auto_mosaic_active(self) -> bool:
        return (
            self.is_markup_bar_visible()
            and self.active_mark_tool == "mosaic"
            and self.mark_style.mosaic_draw_mode == "auto"
        )

    def current_pin_auto_mosaic_rects(self) -> tuple[PixelRect, ...]:
        for it in self.annotations.items:
            if isinstance(it, AutoMosaicAnnotation):
                return it.rects
        return ()

    def _sync_pin_auto_mosaic(self, rects: tuple[PixelRect, ...] | list[PixelRect] | None = None) -> bool:
        items = list(self.annotations.items)
        am_indices = [idx for idx, it in enumerate(items) if isinstance(it, AutoMosaicAnnotation)]
        target_rects = tuple(rects) if rects is not None else self.current_pin_auto_mosaic_rects()
        if not target_rects:
            if am_indices:
                remaining = [it for it in items if not isinstance(it, AutoMosaicAnnotation)]
                changed = self.annotations.commit_snapshot(remaining)
                if changed:
                    self.snapshot_changed.emit()
                return changed
            return False
        updated_am = AutoMosaicAnnotation(
            mode=self.auto_mosaic_state.mode,
            strength=self.auto_mosaic_state.active_strength,
            rects=target_rects,
        )
        if am_indices:
            first = am_indices[0]
            rebuilt = [
                updated_am if idx == first else it
                for idx, it in enumerate(items)
                if idx == first or not isinstance(it, AutoMosaicAnnotation)
            ]
            changed = self.annotations.commit_snapshot(rebuilt)
            if changed:
                self.snapshot_changed.emit()
            return changed
        added = self.annotations.add(updated_am)
        if added:
            self.snapshot_changed.emit()
        return added

    def ensure_pin_auto_mosaic_ready(self) -> tuple[AutoMosaicCandidate, ...]:
        canvas = self._pin_canvas_rect()
        if self._pin_auto_mosaic_candidates is None:
            if self.auto_mosaic_ocr_detector is None and self.ocr_result is not None:
                from core.qrcode_detector import detect_qrcodes_in_image

                try:
                    qrs = tuple(detect_qrcodes_in_image(self.display_image, origin_x=0, origin_y=0))
                except Exception:
                    qrs = ()
                self._pin_auto_mosaic_candidates = build_auto_mosaic_candidates(
                    self.ocr_result, qrcodes=qrs, selection=canvas
                )
            else:
                self._pin_auto_mosaic_candidates = detect_auto_mosaic_candidates(
                    self.display_image,
                    canvas,
                    ocr_detector=self.auto_mosaic_ocr_detector,
                )
        cands = self._pin_auto_mosaic_candidates
        if not self._pin_auto_mosaic_initialized:
            self._pin_auto_mosaic_initialized = True
            has_existing = any(isinstance(it, AutoMosaicAnnotation) for it in self.annotations.items)
            if not has_existing:
                init_rects = initial_masked_rects(
                    cands,
                    auto_process_privacy=bool(getattr(self.preferences, "auto_process_privacy_mosaic", True)),
                )
                if init_rects:
                    self._sync_pin_auto_mosaic(init_rects)
        return cands

    def set_pin_auto_mosaic_state(self, state: AutoMosaicState) -> None:
        self.auto_mosaic_state = save_auto_mosaic_state(state)
        self._sync_pin_auto_mosaic(None)
        self._sync_markup_bar()
        self.update()
        self.state_changed.emit()

    def toggle_pin_auto_mosaic_at(self, src_point: tuple[int, int]) -> bool:
        cands = self.ensure_pin_auto_mosaic_ready()
        hit_idx = hit_test_auto_mosaic_candidate(cands, src_point)
        if hit_idx is None:
            return False
        new_rects = toggle_auto_mosaic_candidate(
            cands,
            self.current_pin_auto_mosaic_rects(),
            hit_idx,
            sync_enabled=self.auto_mosaic_state.sync_enabled,
        )
        self._sync_pin_auto_mosaic(new_rects)
        self._sync_markup_bar()
        self.update()
        self.state_changed.emit()
        return True

    def _pin_secondary_editing_mode(self) -> int:
        return int(getattr(self.preferences, "mark_secondary_editing", 1))

    def can_secondary_edit_pin_mark(self, index: int) -> bool:
        items = self.annotations.items
        if index < 0 or index >= len(items):
            return False
        return can_secondary_edit_annotation(
            self._pin_secondary_editing_mode(),
            items[index],
            is_current_unblurred=(index == self._unblurred_pin_mark_index),
        )

    def _sync_focused_pin_mark_index(self) -> None:
        items = self.annotations.items
        if self._unblurred_pin_mark_index is not None and (
            self._unblurred_pin_mark_index < 0 or self._unblurred_pin_mark_index >= len(items)
        ):
            self._unblurred_pin_mark_index = None
        if self._focused_pin_mark_index is not None and not self.can_secondary_edit_pin_mark(
            self._focused_pin_mark_index
        ):
            self._focused_pin_mark_index = None

    def _blur_pin_new_annotation(self) -> None:
        if self._unblurred_pin_mark_index is None:
            return
        self._unblurred_pin_mark_index = None
        self._sync_focused_pin_mark_index()

    def _record_new_pin_annotation(self, index: int) -> None:
        if self._pin_secondary_editing_mode() == 2:
            self._unblurred_pin_mark_index = None
            self._focused_pin_mark_index = None
        else:
            self._unblurred_pin_mark_index = index
            self._set_focused_pin_mark_index(index, sync_style=False)

    def _set_focused_pin_mark_index(self, index: int | None, *, sync_style: bool = False) -> None:
        if index is None or not self.can_secondary_edit_pin_mark(index):
            self._focused_pin_mark_index = None
            return
        self._focused_pin_mark_index = index
        if sync_style:
            item = self.annotations.items[index]
            _slot, synced = sync_style_from_annotation(self.mark_style, item)
            self._syncing_pin_style_from_focus = True
            try:
                self.mark_style = synced
            finally:
                self._syncing_pin_style_from_focus = False
            self._sync_markup_bar()

    def focused_pin_annotation(self) -> AnnotationItem | None:
        self._sync_focused_pin_mark_index()
        idx = self._focused_pin_mark_index
        if idx is None:
            return None
        source = self._pin_drag_preview_items if self._pin_drag_preview_items is not None else self.annotations.items
        return source[idx] if 0 <= idx < len(source) else None

    def hit_pin_secondary_edit_target(self, src_pt: tuple[int, int]) -> tuple[int, str] | None:
        if not self.is_markup_bar_visible() or self.click_through or self.hide_annotations:
            return None
        if self.active_mark_tool == "eraser" or self.is_pin_auto_mosaic_active():
            return None
        if self.active_mark_tool == "text" and self.mark_style.text_mode == "watermark":
            return None
        self._sync_focused_pin_mark_index()
        items = self.annotations.items
        hit_rad = max(5.0, 8.0 * float(self._dpr) / max(0.25, self.zoom))
        f_idx = self._focused_pin_mark_index
        if f_idx is not None and 0 <= f_idx < len(items) and self.can_secondary_edit_pin_mark(f_idx):
            f_item = items[f_idx]
            if (
                isinstance(f_item, (GeometryAnnotation, SpotlightAnnotation))
                and f_item.shape == "rect"
                and int(getattr(self.preferences, "geometry_control_point_display", 2)) != 0
            ):
                c_pts = compute_rect_corner_control_points(f_item.rect, f_item.corner_radius, dragging=False)
                if any(math.hypot(src_pt[0] - cx, src_pt[1] - cy) <= hit_rad + 1.5 for cx, cy in c_pts):
                    return (f_idx, "corner")
            if (
                isinstance(f_item, LineAnnotation)
                and f_item.mode == "arrow"
                and not bool(getattr(self.preferences, "arrow_disable_curve_control_point", False))
            ):
                mx, my = compute_arrow_mid_control_point(f_item)
                if math.hypot(src_pt[0] - mx, src_pt[1] - my) <= hit_rad:
                    return (f_idx, "curve")
            if not (self.active_mark_tool == "text" and isinstance(f_item, TextAnnotation)):
                handle = hit_test_secondary_edit_handle(f_item, src_pt, include_handles=True, radius=hit_rad)
                if handle is not None:
                    return (f_idx, handle)
        for idx in range(len(items) - 1, -1, -1):
            if idx == f_idx or not self.can_secondary_edit_pin_mark(idx):
                continue
            cand = items[idx]
            if self.active_mark_tool == "text" and isinstance(cand, TextAnnotation):
                continue
            if (
                self.active_mark_tool is not None
                and isinstance(cand, (SpotlightAnnotation, MosaicAnnotation))
                and getattr(cand, "rect", None) is not None
            ):
                same_tool = (
                    (self.active_mark_tool == "spotlight" and isinstance(cand, SpotlightAnnotation))
                    or (self.active_mark_tool == "mosaic" and isinstance(cand, MosaicAnnotation))
                )
                if not same_tool:
                    r = cand.rect
                    outer = QRectF(r.x, r.y, r.width, r.height).adjusted(-hit_rad, -hit_rad, hit_rad, hit_rad)
                    inner = QRectF(r.x, r.y, r.width, r.height).adjusted(hit_rad, hit_rad, -hit_rad, -hit_rad)
                    pt_f = QPointF(src_pt[0], src_pt[1])
                    if not (
                        outer.contains(pt_f)
                        and (inner.width() <= 0 or inner.height() <= 0 or not inner.contains(pt_f))
                    ):
                        continue
                    return (idx, "move")
            handle = hit_test_secondary_edit_handle(cand, src_pt, include_handles=False, radius=max(4.5, hit_rad * 0.75))
            if handle is not None:
                return (idx, handle)
        return None

    def delete_focused_pin_annotation(self) -> bool:
        if not self.is_markup_bar_visible() or self._mark_text_editor is not None or self._mark_drawing:
            return False
        self._sync_focused_pin_mark_index()
        idx = self._focused_pin_mark_index
        if idx is None or not self.can_secondary_edit_pin_mark(idx):
            return False
        auto_upd = bool(getattr(self.preferences, "serial_auto_update_on_delete", True))
        remaining = delete_annotation_at_index(
            self.annotations.items,
            idx,
            auto_update_serial=auto_upd,
        )
        if not self.annotations.commit_snapshot(remaining):
            return False
        self._unblurred_pin_mark_index = None
        self._set_focused_pin_mark_index(None)
        self._sync_markup_bar()
        self.update()
        self.snapshot_changed.emit()
        self.state_changed.emit()
        return True

    def redo_pin_annotation(self) -> bool:
        self.commit_mark_text_editor()
        if not self.annotations.redo():
            return False
        self._sync_focused_pin_mark_index()
        self._sync_markup_bar()
        self.update()
        self.snapshot_changed.emit()
        self.state_changed.emit()
        return True

    def set_active_mark_tool(self, tool: str | None, *, persist: bool = True) -> None:
        """Select or clear current pin annotation tool (`0x1401d0c20`)."""
        self.commit_mark_text_editor()
        self._cancel_mark_drawing()
        allowed = parse_mark_toolbar_buttons(
            str(getattr(self.preferences, "mark_toolbar_buttons", DEFAULT_MARK_TOOLBAR_BUTTONS))
        )
        resolved = tool if (isinstance(tool, str) and tool in allowed) else None
        if resolved != self.active_mark_tool:
            self._blur_pin_new_annotation()
            self._set_focused_pin_mark_index(None)
        is_watermark = resolved == "text" and self.mark_style.text_mode == "watermark"
        is_auto_mosaic = resolved == "mosaic" and self.mark_style.mosaic_draw_mode == "auto"
        if resolved in COLOR_TOOL_SLOTS:
            state = load_mark_state()
            if bool(getattr(self.preferences, "mark_same_color_for_all", False)):
                col = state.get("shared_color")
            elif is_watermark:
                col = self.watermark_state.color
            else:
                tcols = state.get("tool_colors")
                col = tcols.get(resolved) if isinstance(tcols, dict) else None
            if isinstance(col, str):
                self.mark_style = replace(self.mark_style, color=col).normalized()
        self.active_mark_tool = resolved
        if resolved is not None and self.hide_annotations:
            self.hide_annotations = False
        if is_watermark:
            self._sync_pin_watermark(ensure_present=bool(self.watermark_state.text.strip()))
        elif is_auto_mosaic:
            self.ensure_pin_auto_mosaic_ready()
        else:
            self._hovered_pin_auto_mosaic_index = None
            if (
                persist
                and resolved is not None
                and bool(getattr(self.preferences, "mark_remember_last_tool_pin", False))
            ):
                save_mark_state(last_pin_tool=resolved)
        self._sync_markup_bar()
        self._apply_hover_cursor(QPointF(self.mapFromGlobal(QCursor.pos())))
        self.update()
        self.state_changed.emit()

    def set_mark_style(self, style: AnnotationStyle) -> None:
        prev = self.mark_style
        normalized = style.normalized()
        self.mark_style = normalized
        subtools = (
            {
                "geometry_shape": normalized.geometry_shape,
                "geometry_filled": normalized.geometry_filled,
                "pencil_mode": normalized.pencil_mode,
                "arrow_mode": normalized.arrow_mode,
                "text_font_family": normalized.text_font_family,
                "text_custom_size": normalized.text_custom_size,
                "text_bold": normalized.text_bold,
                "text_italic": normalized.text_italic,
                "text_outline": normalized.text_outline,
                "text_background": normalized.text_background,
                "mosaic_mode": normalized.mosaic_mode,
                "mosaic_draw_mode": normalized.mosaic_draw_mode,
                "eraser_mode": normalized.eraser_mode,
                "eraser_rect_round_radius": normalized.eraser_rect_round_radius,
                "spotlight_mode": normalized.spotlight_mode,
                "spotlight_shape": normalized.spotlight_shape,
                "spotlight_magnification": normalized.spotlight_magnification,
                "spotlight_shadow": normalized.spotlight_shadow,
                "spotlight_erase_mark": normalized.spotlight_erase_mark,
                "spotlight_round_radius": normalized.spotlight_round_radius,
            }
            if bool(getattr(self.preferences, "mark_remember_toolbar_selection", False))
            else None
        )
        if normalized.text_mode != prev.text_mode and self.active_mark_tool == "text":
            self.commit_mark_text_editor()
            if normalized.text_mode == "watermark":
                if not bool(getattr(self.preferences, "mark_same_color_for_all", False)):
                    self.mark_style = replace(normalized, color=self.watermark_state.color).normalized()
                self._sync_pin_watermark(ensure_present=bool(self.watermark_state.text.strip()))
            elif bool(getattr(self.preferences, "mark_remember_last_tool_pin", False)):
                save_mark_state(last_pin_tool="text", subtool_selections=subtools)
        elif normalized.mosaic_draw_mode != prev.mosaic_draw_mode and self.active_mark_tool == "mosaic":
            if normalized.mosaic_draw_mode == "auto":
                self.ensure_pin_auto_mosaic_ready()
            else:
                self._hovered_pin_auto_mosaic_index = None
                if bool(getattr(self.preferences, "mark_remember_last_tool_pin", False)):
                    save_mark_state(last_pin_tool="mosaic", subtool_selections=subtools)
        elif self.active_mark_tool in COLOR_TOOL_SLOTS:
            if bool(getattr(self.preferences, "mark_same_color_for_all", False)):
                save_mark_state(shared_color=normalized.color, subtool_selections=subtools)
            elif self.active_mark_tool == "text" and normalized.text_mode == "watermark":
                self.watermark_state = save_watermark_state(self.watermark_state, color=normalized.color)
                if subtools is not None:
                    save_mark_state(subtool_selections=subtools)
            else:
                save_mark_state(
                    tool_colors={self.active_mark_tool: normalized.color},
                    subtool_selections=subtools,
                )
            if normalized.color.casefold() != prev.color.casefold():
                self._sync_pin_watermark(ensure_present=False)
        elif subtools is not None:
            save_mark_state(subtool_selections=subtools)

        if (
            normalized.text_font_family != prev.text_font_family
            or normalized.text_custom_size != prev.text_custom_size
            or normalized.text_bold != prev.text_bold
            or normalized.text_italic != prev.text_italic
            or normalized.text_outline != prev.text_outline
            or normalized.text_outline_color != prev.text_outline_color
            or normalized.text_background != prev.text_background
            or normalized.text_background_color != prev.text_background_color
        ):
            save_mark_state(
                text_style={
                    "text_font_family": normalized.text_font_family,
                    "text_custom_size": normalized.text_custom_size,
                    "text_bold": normalized.text_bold,
                    "text_italic": normalized.text_italic,
                    "text_outline": normalized.text_outline,
                    "text_outline_color": normalized.text_outline_color,
                    "text_background": normalized.text_background,
                    "text_background_color": normalized.text_background_color,
                }
            )

        if self._mark_text_editor is not None:
            scale_factor = self.zoom / max(0.1, self._dpr)
            self._mark_text_editor.apply_style(normalized, scale_factor)
        if not self._syncing_pin_style_from_focus:
            self._sync_focused_pin_mark_index()
            f_idx = self._focused_pin_mark_index
            if (
                f_idx is not None
                and 0 <= f_idx < len(self.annotations.items)
                and not (self.active_mark_tool == "text" and normalized.text_mode == "watermark")
                and not (self.active_mark_tool == "mosaic" and normalized.mosaic_draw_mode == "auto")
            ):
                f_item = self.annotations.items[f_idx]
                max_pw = int(getattr(self.preferences, "max_pencil_width", 50))
                updated_item = apply_style_to_annotation(f_item, prev, normalized, max_pencil_width=max_pw)
                if updated_item != f_item:
                    updated_items = list(self.annotations.items)
                    updated_items[f_idx] = updated_item
                    if self.annotations.commit_snapshot(updated_items):
                        self.snapshot_changed.emit()
                        self.state_changed.emit()
        self._sync_markup_bar()
        self._apply_hover_cursor(QPointF(self.mapFromGlobal(QCursor.pos())))
        self.update()

    def undo_pin_annotation(self) -> bool:
        self.commit_mark_text_editor()
        if not self.annotations.undo():
            return False
        self._sync_focused_pin_mark_index()
        self._sync_markup_bar()
        self.update()
        self.snapshot_changed.emit()
        self.state_changed.emit()
        return True

    def clear_pin_annotations(self) -> bool:
        self.commit_mark_text_editor()
        if not self.annotations.clear_all():
            return False
        self._unblurred_pin_mark_index = None
        self._set_focused_pin_mark_index(None)
        self._sync_markup_bar()
        self.update()
        self.snapshot_changed.emit()
        self.state_changed.emit()
        return True

    def set_hide_annotations(self, hidden: bool) -> None:
        """Toggle visibility of pin annotations (`0x1400c3790` HideMark)."""
        hidden = bool(hidden)
        if self.hide_annotations == hidden:
            return
        self.hide_annotations = hidden
        self.update()
        self.state_changed.emit()

    def _pin_canvas_rect(self) -> PixelRect:
        return PixelRect(0, 0, max(1, self.image.width()), max(1, self.image.height()))

    def _local_to_clamped_source_int(self, local_pos: QPointF) -> tuple[int, int]:
        pt = self._local_to_source_point(local_pos, clamp=True)
        if pt is None:
            return (0, 0)
        max_x = max(0, self.image.width() - 1)
        max_y = max(0, self.image.height() - 1)
        return (
            max(0, min(max_x, round(pt.x()))),
            max(0, min(max_y, round(pt.y()))),
        )

    def _pin_mosaic_provider(self, mode: str, strength: int) -> QImage:
        key = (str(mode), int(strength))
        cached = self._pin_mosaic_cache.get(key)
        if cached is None:
            cached = build_mosaic_source(self.display_image, str(mode), int(strength))
            self._pin_mosaic_cache[key] = cached
        return cached

    def _cancel_mark_drawing(self) -> None:
        self._mark_drawing = False
        self._mark_start_src = None
        self._mark_current_src = None
        self._mark_points_src.clear()
        self._mark_shift_held = False
        self._pin_secondary_drag_state = None
        self._pin_drag_preview_items = None

    def edit_pin_text_annotation_at(self, local_pos: QPointF, src_pos: tuple[int, int]) -> bool:
        items = self.annotations.items
        for idx in range(len(items) - 1, -1, -1):
            cand = items[idx]
            if not isinstance(cand, TextAnnotation):
                continue
            if not hit_test_annotation(cand, src_pos, radius=4.0):
                continue
            if not self.can_secondary_edit_pin_mark(idx):
                return False
            self._editing_pin_text_index = idx
            self._set_focused_pin_mark_index(idx, sync_style=True)
            self._open_mark_text_editor(local_pos, cand.pos, initial_text=cand.text)
            return True
        return False

    def cancel_mark_text_editor(self) -> bool:
        editor = self._mark_text_editor
        if editor is None:
            return False
        self._mark_text_editor = None
        self._mark_text_pos_src = None
        self._editing_pin_text_index = None
        editor.hide()
        editor.deleteLater()
        self.update()
        return True

    def commit_mark_text_editor(self) -> bool:
        editor = self._mark_text_editor
        pos_src = self._mark_text_pos_src
        edit_idx = self._editing_pin_text_index
        if editor is None:
            return False
        self._mark_text_editor = None
        self._mark_text_pos_src = None
        self._editing_pin_text_index = None
        raw_text = editor.text().replace("\r\n", "\n").replace("\r", "\n")
        text = raw_text.strip("\n ")
        editor.hide()
        editor.deleteLater()
        if edit_idx is not None and 0 <= edit_idx < len(self.annotations.items):
            target_text = self.annotations.items[edit_idx]
            if isinstance(target_text, TextAnnotation):
                updated = list(self.annotations.items)
                if text:
                    wrap_mode = int(getattr(self.preferences, "text_auto_line_wrap", 4))
                    max_w = max(16, self.image.width() - target_text.pos[0]) if wrap_mode in (3, 4) else 0
                    updated[edit_idx] = replace(
                        target_text,
                        text=text,
                        color=self.mark_style.color,
                        font_size=self.mark_style.font_size,
                        wrap_mode=wrap_mode,
                        max_width=max_w,
                        font_family=self.mark_style.text_font_family,
                        bold=self.mark_style.text_bold,
                        italic=self.mark_style.text_italic,
                        outline=self.mark_style.text_outline,
                        outline_color=self.mark_style.text_outline_color,
                        background=self.mark_style.text_background,
                        background_color=self.mark_style.text_background_color,
                    )
                    changed = self.annotations.commit_snapshot(updated)
                    self._set_focused_pin_mark_index(edit_idx, sync_style=False)
                else:
                    del updated[edit_idx]
                    changed = self.annotations.commit_snapshot(updated)
                    self._set_focused_pin_mark_index(None)
                self._sync_markup_bar()
                self.update()
                if changed:
                    self.snapshot_changed.emit()
                    self.state_changed.emit()
                return changed
        if text and pos_src is not None:
            self._blur_pin_new_annotation()
            wrap_mode = int(getattr(self.preferences, "text_auto_line_wrap", 4))
            max_w = max(16, self.image.width() - pos_src[0]) if wrap_mode in (3, 4) else 0
            item = TextAnnotation(
                pos=pos_src,
                text=text,
                color=self.mark_style.color,
                font_size=self.mark_style.font_size,
                wrap_mode=wrap_mode,
                max_width=max_w,
                font_family=self.mark_style.text_font_family,
                bold=self.mark_style.text_bold,
                italic=self.mark_style.text_italic,
                outline=self.mark_style.text_outline,
                outline_color=self.mark_style.text_outline_color,
                background=self.mark_style.text_background,
                background_color=self.mark_style.text_background_color,
            )
            if self.annotations.add(item):
                self._record_new_pin_annotation(len(self.annotations.items) - 1)
                self._sync_markup_bar()
                self.update()
                self.snapshot_changed.emit()
                self.state_changed.emit()
                return True
        self.update()
        return False

    def _open_mark_text_editor(
        self,
        local_pos: QPointF,
        src_pos: tuple[int, int],
        *,
        initial_text: str = "",
    ) -> _PinMarkTextEditor:
        saved_edit_idx = self._editing_pin_text_index
        self._editing_pin_text_index = None
        self.commit_mark_text_editor()
        self._editing_pin_text_index = saved_edit_idx
        content = self.content_rect()
        editor = _PinMarkTextEditor(self)
        scale_factor = self.zoom / max(0.1, self._dpr)
        px = max(10, round(self.mark_style.font_size * scale_factor))
        ex = max(round(content.left()), min(round(content.right()) - 48, round(local_pos.x())))
        ey = max(round(content.top()), min(round(content.bottom()) - (px + 12), round(local_pos.y())))
        editor.move(ex, ey)
        if initial_text:
            editor.setText(initial_text)
        editor.apply_style(self.mark_style, scale_factor)
        if initial_text:
            editor.selectAll()
        self._mark_text_editor = editor
        self._mark_text_pos_src = src_pos
        editor.returnPressed.connect(self.commit_mark_text_editor)
        editor.editingFinished.connect(self.commit_mark_text_editor)
        editor.show()
        editor.setFocus()
        self.update()
        return editor

    def _make_source_pixel_rect(
        self,
        start: tuple[int, int],
        end: tuple[int, int],
        *,
        square: bool = False,
    ) -> PixelRect:
        sx, sy = start
        ex, ey = end
        if square:
            dx = ex - sx
            dy = ey - sy
            side = max(abs(dx), abs(dy))
            ex = sx + (side if dx >= 0 else -side)
            ey = sy + (side if dy >= 0 else -side)
            ex = max(0, min(self.image.width() - 1, ex))
            ey = max(0, min(self.image.height() - 1, ey))
        x0, x1 = sorted((sx, ex))
        y0, y1 = sorted((sy, ey))
        return PixelRect(x0, y0, max(1, x1 - x0 + 1), max(1, y1 - y0 + 1))

    def _next_pin_serial_number(self) -> int:
        start_zero = bool(getattr(self.preferences, "serial_start_from_zero", False))
        global_counting = bool(getattr(self.preferences, "serial_global_counting", False))
        default_start = 0 if start_zero else 1
        floor_val = load_global_serial_index(default_start) if global_counting else None
        return self.annotations.next_serial_number(
            start_from_zero=start_zero,
            global_floor=floor_val,
        )

    def _build_mark_item_from_drag(self) -> AnnotationItem | None:
        tool = self.active_mark_tool
        start = self._mark_start_src
        cur = self._mark_current_src
        if tool is None or start is None or cur is None:
            return None
        style = self.mark_style
        prefs = self.preferences
        canvas = self._pin_canvas_rect()

        if tool == "geometry":
            rect = self._make_source_pixel_rect(start, cur, square=self._mark_shift_held)
            if rect.width < 2 and rect.height < 2:
                return None
            return GeometryAnnotation(
                shape=style.geometry_shape,
                rect=rect,
                color=style.color,
                stroke_width=style.stroke_width,
                filled=style.geometry_filled,
            )
        if tool == "pencil":
            max_w = int(getattr(prefs, "max_pencil_width", 50))
            width = style.effective_pencil_width(max_w)
            smooth = style.pencil_mode == "pencil" and bool(getattr(prefs, "pencil_smooth_handwriting", True))
            pts = tuple(self._mark_points_src) if self._mark_points_src else (start, cur)
            if self._mark_shift_held:
                if style.pencil_mode == "pencil":
                    shift_mode = int(getattr(prefs, "pencil_shift_mode", 0))
                    step = PENCIL_SHIFT_DEGREE_STEPS.get(shift_mode)
                    snapped = snap_point_to_angle_step(start, cur, step, canvas)
                else:
                    hl_mode = int(getattr(prefs, "highlighter_default_mode", 0))
                    snapped = snap_point_to_angle_step(start, cur, 45.0 if hl_mode == 1 else None, canvas)
                pts = (start, snapped)
            return StrokeAnnotation(
                mode=style.pencil_mode,
                points=pts,
                color=style.color,
                stroke_width=width,
                smooth=smooth and len(pts) > 2,
            )
        if tool == "arrow":
            end_pt = snap_point_to_angle_step(start, cur, 45.0, canvas) if self._mark_shift_held else cur
            if math.hypot(end_pt[0] - start[0], end_pt[1] - start[1]) < 2.0:
                return None
            mode = "line" if style.arrow_mode == "polyline" else style.arrow_mode
            return LineAnnotation(
                mode=mode,
                start=start,
                end=end_pt,
                color=style.color,
                stroke_width=style.stroke_width,
                join_style=int(getattr(prefs, "broken_line_join_style", 1)),
                cap_style=int(getattr(prefs, "broken_line_cap_style", 1)),
            )
        if tool == "serial":
            num = self._next_pin_serial_number()
            dist = math.hypot(cur[0] - start[0], cur[1] - start[1])
            arrow_end = cur if dist > style.serial_radius + 2 else None
            return SerialAnnotation(
                center=start,
                number=num,
                color=style.color,
                radius=style.serial_radius,
                outline_color_mode=str(getattr(prefs, "serial_outline_color_mode", "auto")),
                outline_color=str(getattr(prefs, "serial_outline_color", "#ffffffff")),
                text_size_level=int(getattr(prefs, "serial_text_size_level", 1)),
                arrow_end=arrow_end,
                arrow_size_level=int(getattr(prefs, "serial_arrow_size_level", 1)),
            )
        if tool == "mosaic":
            if style.mosaic_draw_mode in ("rect", "ellipse"):
                rect = self._make_source_pixel_rect(start, cur, square=self._mark_shift_held)
                if rect.width < 2 and rect.height < 2:
                    return None
                return MosaicAnnotation(
                    mode=style.mosaic_mode,
                    brush_width=style.mosaic_brush_width,
                    strength=style.mosaic_strength,
                    shape=style.mosaic_draw_mode,
                    rect=rect,
                )
            pts = tuple(self._mark_points_src) if self._mark_points_src else (start,)
            return MosaicAnnotation(
                mode=style.mosaic_mode,
                points=pts,
                brush_width=style.mosaic_brush_width,
                strength=style.mosaic_strength,
                shape="brush",
            )
        if tool == "eraser" and style.eraser_mode == "rect":
            rect = self._make_source_pixel_rect(start, cur, square=self._mark_shift_held)
            if rect.width < 2 and rect.height < 2:
                return None
            return EraserRectAnnotation(rect=rect, corner_radius=style.eraser_rect_round_radius)
        if tool == "spotlight":
            rect = self._make_source_pixel_rect(start, cur, square=self._mark_shift_held)
            if rect.width < 2 and rect.height < 2:
                return None
            return SpotlightAnnotation(
                rect=rect,
                mode=style.spotlight_mode,
                shape=style.spotlight_shape,
                color=style.color,
                stroke_width=style.stroke_width,
                magnification=style.spotlight_magnification,
                show_shadow=style.spotlight_shadow,
                erase_mark=style.spotlight_erase_mark,
                corner_radius=style.spotlight_round_radius,
            )
        return None

    def _current_mark_preview_item(self) -> AnnotationItem | None:
        if not self._mark_drawing or self._pin_secondary_drag_state is not None:
            return None
        return self._build_mark_item_from_drag()

    def set_thumbnail_mode(self, enabled: bool, anchor_global: QPointF | QPoint | None = None):
        enabled = bool(enabled)
        if self.thumbnail_mode == enabled:
            return
        self.drag_offset = None
        self._resize_handle = None
        if enabled:
            self._saved_normal_zoom = self.zoom
            self._saved_normal_pos = QPoint(self.pos())
            self._thumb_moved = False
            content_global = QRectF(self.content_global_rect())
            anchor_pt = QPointF(anchor_global) if anchor_global is not None else None
            thumb_zoom, crop, content_size, win_pos = compute_thumbnail_crop(
                self.image.size(),
                self._dpr,
                self.zoom,
                content_global,
                anchor_pt,
                thumb_logical=self.THUMBNAIL_SIZE,
                margin=self.MARGIN,
            )
            self.thumbnail_mode = True
            self.zoom = thumb_zoom
            self._thumb_source_rect = crop
            self._thumb_size = content_size
            self.resize(content_size.width() + self.MARGIN * 2, content_size.height() + self.MARGIN * 2)
            self.move(win_pos)
            self.ensure_displayed()
        else:
            thumb_global = QRectF(self.content_global_rect())
            source_crop = QRectF(self._thumb_source_rect)
            restored_zoom = self._saved_normal_zoom
            was_moved = self._thumb_moved
            saved_pos = QPoint(self._saved_normal_pos)
            self.thumbnail_mode = False
            self.zoom = restored_zoom
            self.resize(
                max(1, round(self.image.width() * restored_zoom / self._dpr)) + self.MARGIN * 2,
                max(1, round(self.image.height() * restored_zoom / self._dpr)) + self.MARGIN * 2,
            )
            if was_moved:
                win_pos = restore_from_thumbnail_pos(
                    self.image.size(),
                    self._dpr,
                    restored_zoom,
                    thumb_global,
                    source_crop,
                    margin=self.MARGIN,
                )
                self.move(win_pos)
                self.ensure_displayed()
            else:
                self.move(saved_pos)
        self._sync_title_bar()
        self._sync_penetration_bar()
        self._sync_markup_bar()
        self._sync_ocr_layer_mode()
        self.update_tooltip()
        self.update()
        self.state_changed.emit()

    def _visible_source_rect(self) -> QRectF:
        if self.thumbnail_mode and not self._thumb_source_rect.isEmpty():
            return QRectF(self._thumb_source_rect)
        return QRectF(0.0, 0.0, float(self.image.width()), float(self.image.height()))

    def _local_to_source_point(self, local_pos: QPointF, *, clamp: bool = False) -> QPointF | None:
        content = QRectF(self.content_rect())
        if content.isEmpty():
            return None
        if not clamp and not content.contains(local_pos):
            return None
        px = max(content.left(), min(content.right(), local_pos.x())) if clamp else local_pos.x()
        py = max(content.top(), min(content.bottom(), local_pos.y())) if clamp else local_pos.y()
        src_rect = self._visible_source_rect()
        sx = src_rect.x() + (px - content.x()) * src_rect.width() / content.width()
        sy = src_rect.y() + (py - content.y()) * src_rect.height() / content.height()
        return QPointF(sx, sy)

    def _sync_ocr_layer_mode(self) -> None:
        """Gate inline OCR text layer by HideOcrLayerManual (0x1400f3150) & HideOcrLayerRoiMode (0x1400f3830)."""
        if not self.text_selectable:
            self._ocr_hide_reasons.add("HideOcrLayerManual")
        else:
            self._ocr_hide_reasons.discard("HideOcrLayerManual")
        selectable_in_roi = bool(getattr(self.preferences, "pin_text_selectable_in_thumbnail", False))
        if self.thumbnail_mode and not selectable_in_roi:
            self._ocr_hide_reasons.add("HideOcrLayerRoiMode")
        else:
            self._ocr_hide_reasons.discard("HideOcrLayerRoiMode")
        if self._ocr_hide_reasons:
            self.clear_ocr_selection()

    def is_ocr_layer_active(self) -> bool:
        return bool(self.ocr_data.units) and not self._ocr_hide_reasons and not self.click_through

    def is_text_selectable(self) -> bool:
        return bool(self.text_selectable)

    def _show_ocr_tip(self, message: str) -> None:
        self.last_ocr_tip = message
        if self.lock_tip_toast is None:
            self.lock_tip_toast = PinLockTipToast(self)
        self.lock_tip_toast.show_message(message)

    def set_text_selectable(self, enabled: bool) -> None:
        """Toggle per-pin OcrTextSelectable and HideOcrLayerManual (REA 0x1400f41e0)."""
        enabled = bool(enabled)
        if self._ocr_state == 1:
            return
        if self._ocr_state == 0 and self.ocr_result is None:
            if enabled:
                self.text_selectable = True
                self._sync_ocr_layer_mode()
                self._show_ocr_tip("正在识别文字...")
                self.start_ocr(make_selectable=False)
                self.snapshot_changed.emit()
                self.state_changed.emit()
                return
        elif enabled and self._ocr_state == 3:
            self._show_ocr_tip("未识别到文字")
            return

        changed = self.text_selectable != enabled
        self.text_selectable = enabled
        self._sync_ocr_layer_mode()
        self.update()
        if changed:
            self.snapshot_changed.emit()
            self.state_changed.emit()

    def select_all_ocr_text(self) -> bool:
        """Select all inline OCR units when active (REA 0x1400f13a0 selectAllText)."""
        if not self.is_ocr_layer_active():
            return False
        self._ocr_anchor = -1
        self._ocr_first = 0
        self._ocr_last = len(self.ocr_data.units) - 1
        self.update()
        return True

    def maybe_start_default_ocr(self, *, force: bool = False) -> int:
        """Start background OCR on new pin when defalutTextSelectable is True (REA 0x1400edd10)."""
        if (
            self.window_roi_session is not None
            or not self.text_selectable
            or self._ocr_state != 0
            or self.ocr_result is not None
        ):
            return 0
        app = QApplication.instance()
        on_windows_desktop = app is not None and app.platformName() == "windows"
        has_custom_runner = self.ocr_runner_factory is not AsyncOcrRunner
        if force or on_windows_desktop or has_custom_runner:
            return self.start_ocr(make_selectable=False)
        return 0

    def set_ocr_result(self, result) -> None:
        self.ocr_result = result
        self.ocr_data = OcrSelectionData(result)
        if result is None:
            self._ocr_state = 0
        else:
            self._ocr_state = 2 if self.ocr_data.units else 3
        self.clear_ocr_selection()
        self._sync_ocr_layer_mode()
        self.update()

    def clear_ocr_selection(self) -> None:
        changed = self._ocr_anchor >= 0 or self._ocr_first >= 0 or self._ocr_last >= 0
        self._ocr_anchor = -1
        self._ocr_first = -1
        self._ocr_last = -1
        if changed:
            self.update()

    def _close_active_ocr_dialog(self) -> None:
        """Close previous unfinished OCR confirmation window owned by this pin (0x1400f4360 / 0x1400f4510)."""
        if self._active_ocr_dialog is None:
            return
        dlg = self._active_ocr_dialog()
        self._active_ocr_dialog = None
        if dlg is not None and isValid(dlg):
            dlg.close()

    def all_ocr_text(self) -> str:
        if self.ocr_result is None or not getattr(self.ocr_result, "lines", ()):
            return ""
        layout = int(getattr(self.preferences, "ocr_layout", 0))
        punctuation = int(getattr(self.preferences, "ocr_punctuation", 0))
        remove_spaces = bool(getattr(self.preferences, "ocr_remove_spaces", False))
        vertical_order = int(OcrWindowPreferences.load(self.preferences).vertical_order)
        return format_ocr_result(
            self.ocr_result,
            layout,
            punctuation,
            remove_spaces,
            vertical_order=vertical_order,
        )

    def selected_ocr_text(self) -> str:
        if not self.is_ocr_layer_active():
            return ""
        raw = self.ocr_data.selected_text(self._ocr_first, self._ocr_last)
        if not raw:
            return ""
        layout = int(getattr(self.preferences, "ocr_layout", 0))
        punctuation = int(getattr(self.preferences, "ocr_punctuation", 0))
        remove_spaces = bool(getattr(self.preferences, "ocr_remove_spaces", False))
        text = raw.replace("\r\n", "\n").replace("\r", "\n")
        if layout == 1:
            text = " ".join(part.strip() for part in text.split("\n") if part.strip())
        text = process_punctuation(text, punctuation)
        if remove_spaces:
            text = "".join(ch for ch in text if not ch.isspace() or ch in "\r\n")
        return text

    def copy_selected_text(self) -> bool:
        """Copy selected inline OCR text or show confirmation dialog when bit 2 is set (0x1400f4360)."""
        text = self.selected_ocr_text()
        if not text:
            return False
        self._close_active_ocr_dialog()
        confirm_flags = int(getattr(self.preferences, "ocr_confirmation", 7))
        if (confirm_flags & 2) and self.ocr_confirm_handler is not None:
            dlg = self.ocr_confirm_handler(
                self,
                confirm_flag=2,
                initial_text=text,
                cached_result=None,
                allow_close_source_pin=False,
            )
            self._active_ocr_dialog = weakref.ref(dlg) if dlg is not None else None
            return True
        if self.text_copy_handler is not None:
            self.text_copy_handler(text)
        else:
            QApplication.clipboard().setText(text)
        return True

    def copy_all_text(self) -> bool:
        """Copy all recognized pin text or show confirmation dialog when bit 4 is set (0x1400f4510)."""
        text = self.all_ocr_text()
        if not text:
            return False
        self._close_active_ocr_dialog()
        confirm_flags = int(getattr(self.preferences, "ocr_confirmation", 7))
        if (confirm_flags & 4) and self.ocr_confirm_handler is not None:
            dlg = self.ocr_confirm_handler(
                self,
                confirm_flag=4,
                initial_text=None,
                cached_result=self.ocr_result,
                allow_close_source_pin=True,
            )
            self._active_ocr_dialog = weakref.ref(dlg) if dlg is not None else None
            return True
        if self.text_copy_handler is not None:
            self.text_copy_handler(text)
        else:
            QApplication.clipboard().setText(text)
        return True

    def start_ocr(self, *, make_selectable: bool = True) -> int:
        if self._closed:
            return 0
        if make_selectable and not self.text_selectable:
            self.text_selectable = True
            self._sync_ocr_layer_mode()
        if self._ocr_runner is None:
            runner = self.ocr_runner_factory()
            runner.completed.connect(self._on_ocr_completed)
            runner.failed.connect(self._on_ocr_failed)
            self._ocr_runner = runner
        language = resolve_ocr_language_for_settings(self.preferences)
        self._ocr_state = 1
        self._ocr_starting = True
        try:
            self._ocr_request_id = self._ocr_runner.start(self.display_image, language)
        finally:
            self._ocr_starting = False
        return self._ocr_request_id

    def _on_ocr_completed(self, request_id: int, result) -> None:
        if self._closed or (not self._ocr_starting and request_id != self._ocr_request_id):
            return
        self.set_ocr_result(result)
        if self._copy_all_on_ocr_done:
            self._copy_all_on_ocr_done = False
            self.copy_all_text()

    def _on_ocr_failed(self, request_id: int, _message: str) -> None:
        if self._closed or (not self._ocr_starting and request_id != self._ocr_request_id):
            return
        self._copy_all_on_ocr_done = False
        self._ocr_state = 0

    def set_click_through(self, enabled: bool):
        enabled = bool(enabled)
        if self.click_through == enabled:
            return
        self.click_through = enabled
        self.drag_offset = None
        self._resize_handle = None
        was_visible = self.isVisible()

        flags = self.windowFlags()
        mask = Qt.WindowType.WindowTransparentForInput | Qt.WindowType.WindowDoesNotAcceptFocus
        self.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, enabled)
        self.setWindowFlags(flags | mask if enabled else flags & ~mask)

        if enabled:
            if self.is_markup_bar_visible():
                self.set_markup_bar_visible(False)
            maximum=self.preferences.pin_through_opacity/100
            if self.opacity > maximum:
                self._opacity_before_penetration = self.opacity
                self.opacity = maximum
                self.setWindowOpacity(self.opacity)
            else:
                self._opacity_before_penetration = None
        else:
            if self._opacity_before_penetration is not None:
                restored = self._opacity_before_penetration
                self._opacity_before_penetration = None
                self.opacity = max(0.1, min(1.0, restored))
                self.setWindowOpacity(self.opacity)

        if was_visible:
            self.show()
        self._sync_penetration_bar()
        self.update_tooltip()
        self.update()
        self.state_changed.emit()

    def _sync_penetration_bar(self):
        if (not self.click_through or not self.isVisible() or self._closed
                or not self.preferences.pin_through_toolbar):
            if self.penetration_bar is not None:
                self.penetration_bar.hide()
            return
        if self.penetration_bar is None:
            self.penetration_bar = PinPenetrationBar(self)
        self.penetration_bar.sync_from_pin()
        self.penetration_bar.adjustSize()
        pin_rect = self.content_global_rect()
        screen = (
            QApplication.screenAt(pin_rect.center())
            or self.screen()
            or QApplication.primaryScreen()
        )
        screen_rect = screen.availableGeometry() if screen is not None else QRect(0, 0, 1920, 1080)
        bar_pos = place_penetration_bar(pin_rect, self.penetration_bar.size(), screen_rect)
        self.penetration_bar.move(bar_pos)
        if not self.penetration_bar.isVisible():
            self.penetration_bar.show()
        self.penetration_bar.raise_()

    def _check_lock_before_close_or_destroy(self, source: str) -> bool:
        if source == "click":
            if self.is_lock_prohibited(PinLockType.DISABLE_CLOSE_BY_CLICK):
                self.show_lock_tip()
                return False
        elif source == "key":
            if self.is_lock_prohibited(PinLockType.DISABLE_CLOSE_BY_KEY):
                self.show_lock_tip()
                return False
        elif self.locked:
            return False
        return True

    def _prompt_pin_confirmation(self, *, destroy: bool, required_flag: int) -> bool:
        if self._closed or self.confirm_dialog is not None:
            return False
        if time.monotonic() < self._confirm_cooldown_until:
            return False
        message = DESTROY_CONFIRM_MESSAGE if destroy else CLOSE_CONFIRM_MESSAGE
        dialog = PinConfirmDialog(message, None)
        self.confirm_dialog = dialog

        def _on_finished(result: int) -> None:
            if self.confirm_dialog is not dialog:
                dialog.deleteLater()
                return
            dont_ask = dialog.dont_ask_checkbox.isChecked()
            self.confirm_dialog = None
            dialog.deleteLater()
            self._confirm_cooldown_until = time.monotonic() + PIN_CONFIRM_COOLDOWN_SECONDS
            if self._closed:
                return
            if result == QDialog.DialogCode.Accepted:
                if dont_ask:
                    new_flags = clear_confirmation_flag(
                        self.preferences.pin_confirmation_flags,
                        required_flag,
                    )
                    self.preferences = replace(self.preferences, pin_confirmation_flags=new_flags)
                    self.confirmation_flags_changed.emit(new_flags)
                self.record_close_history = not destroy
                QTimer.singleShot(0, self.close)

        dialog.finished.connect(_on_finished)
        dialog.adjustSize()
        rect = self.content_global_rect()
        dialog.move(
            rect.center().x() - dialog.width() // 2,
            rect.center().y() - dialog.height() // 2,
        )
        dialog.open()
        return False

    def _request_multi_select_close(self, source: str = "direct") -> bool:
        """Close all multi-selected pins with optional `MultiSelectCloseConfirm` prompt (`0x1400b2bd0`)."""
        if not self._check_lock_before_close_or_destroy(source):
            return False
        mgr = self.multi_select_manager
        targets = [p for p in mgr.selected_pins if isValid(p) and not getattr(p, "_closed", False)]
        if len(targets) < 2:
            return False

        def _execute_batch_close() -> None:
            mgr.clear_selection()
            for pin in targets:
                if not isValid(pin) or getattr(pin, "_closed", False):
                    continue
                if hasattr(pin, "_check_lock_before_close_or_destroy") and not pin._check_lock_before_close_or_destroy(source):
                    continue
                pin._in_batch_close = True
                pin.record_close_history = True
                pin.close()

        need_prompt = (
            not load_multi_select_close_dont_ask()
            and int(getattr(self.preferences, "pin_confirmation_flags", 0)) != 0
        )
        if not need_prompt:
            _execute_batch_close()
            return True

        if self._closed or self.confirm_dialog is not None:
            return False
        if time.monotonic() < self._confirm_cooldown_until:
            return False

        message = f"确定要关闭全部 {len(targets)} 个选中的贴图吗？"
        dialog = PinConfirmDialog(message, None)
        self.confirm_dialog = dialog

        def _on_finished(result: int) -> None:
            if self.confirm_dialog is not dialog:
                dialog.deleteLater()
                return
            dont_ask = dialog.dont_ask_checkbox.isChecked()
            self.confirm_dialog = None
            dialog.deleteLater()
            self._confirm_cooldown_until = time.monotonic() + PIN_CONFIRM_COOLDOWN_SECONDS
            if dont_ask:
                save_multi_select_close_dont_ask(True)
            if result == QDialog.DialogCode.Accepted:
                QTimer.singleShot(0, _execute_batch_close)

        dialog.finished.connect(_on_finished)
        dialog.adjustSize()
        rect = self.content_global_rect()
        dialog.move(
            rect.center().x() - dialog.width() // 2,
            rect.center().y() - dialog.height() // 2,
        )
        dialog.open()
        return False

    def request_close(self, source: str = "direct") -> bool:
        """Interactive user close (Esc / double-click / context menu Close): respects LockType, ConfirmationFlags and records history."""
        if not self._in_batch_close and self.multi_select_manager.is_in_active_group(self):
            return self._request_multi_select_close(source=source)
        if not self._check_lock_before_close_or_destroy(source):
            return False
        flag = required_pin_confirmation_flag(destroy=False, source=source)
        if should_prompt_pin_confirmation(self.preferences.pin_confirmation_flags, flag):
            return self._prompt_pin_confirmation(destroy=False, required_flag=flag)
        self.record_close_history = True
        return bool(self.close())

    def destroy_pin(self, source: str = "direct") -> bool:
        """Permanent close without recording into closed-pin history (0x1400c0e40)."""
        if not self._check_lock_before_close_or_destroy(source):
            return False
        flag = required_pin_confirmation_flag(destroy=True, source=source)
        if should_prompt_pin_confirmation(self.preferences.pin_confirmation_flags, flag):
            return self._prompt_pin_confirmation(destroy=True, required_flag=flag)
        self.record_close_history = False
        return bool(self.close())

    def update_tooltip(self):
        tags = []
        if self.thumbnail_mode:
            tags.append("缩略图")
        if self.locked:
            tags.append("已锁定")
        if self.click_through:
            tags.append("鼠标穿透")
        suffix = f" · {' / '.join(tags)}" if tags else ""
        self.setToolTip(
            (f"{self.translation_status}\n" if self.translation_status else "") +
            f"缩放 {self.zoom:.0%} · 透明度 {self.opacity:.0%}{suffix}\n"
            "边框拖拽等比缩放 · 滚轮缩放 · Ctrl+滚轮透明度\n"
            "双击关闭 · Shift+双击缩略图 · Ctrl+L 锁定 · Ctrl+T 鼠标穿透"
        )

    def _shadow_color(self) -> QColor:
        return state_shadow_color(active=self.isActiveWindow(),locked=self.locked,
            through=self.click_through,thumbnail=self.thumbnail_mode,
            theme=self.palette().color(QPalette.ColorRole.Highlight),
            lock=self.preferences.pin_lock_color,penetration=self.preferences.pin_through_shadow_color)

    def set_border_radius(self, radius: float) -> None:
        radius = float(radius)
        radius = max(0.0, radius) if math.isfinite(radius) else 0.0
        if radius != self._border_radius:
            self._border_radius = radius
            self._backdrop_cache = None
            self.update()

    def _advance_shadow_entrance(self):
        self._shadow_frame += 1
        if self._shadow_frame >= SHADOW_ENTRANCE_FRAMES:
            self._shadow_timer.stop()
        self.update()

    def _backdrop_pixmap(self) -> QPixmap:
        shadow_color = self._shadow_color()
        dpr = max(1.0, float(self._dpr))
        enabled = self.preferences.pin_show_shadow
        key = (self.size(), shadow_color.rgba(), dpr, enabled, self._border_radius)
        if self._backdrop_cache is not None and self._backdrop_cache[:-1] == key:
            return self._backdrop_cache[-1]
        pixmap = shadow_backdrop(
            self.width(), self.height(), dpr, shadow_color,
            enabled=enabled, radius=self._border_radius,
        )
        self._backdrop_cache = (*key, pixmap)
        return pixmap

    def changeEvent(self, event):
        super().changeEvent(event)
        if event.type() == QEvent.Type.ActivationChange and self.isActiveWindow():
            multi_mod = int(getattr(self.preferences, "pin_mouse_multi_select", 0x04000001)) & 0xFFFF0000
            cur_mod = encode_qt_modifiers(QGuiApplication.queryKeyboardModifiers())
            holding = multi_mod != 0 and (cur_mod & multi_mod) == multi_mod
            self.multi_select_manager.record_active_pin(self, holding_multi_modifier=holding)
        if event.type() in (QEvent.Type.ActivationChange,QEvent.Type.PaletteChange):
            self._backdrop_cache=None
            self.update()

    def paintEvent(self, event):
        from core.window_pin import SourceWindowState

        painter = QPainter(self)
        frame = self._shadow_frame
        if frame is not None and frame < SHADOW_ENTRANCE_FRAMES:
            color = entrance_shadow_color(
                self._shadow_color(), self.preferences.pin_show_shadow, frame,
            )
            paint_outer_shadow(
                painter, self.width(), self.height(), max(1.0, float(self._dpr)),
                color, radius=self._border_radius,
            )
        else:
            painter.drawPixmap(0, 0, self._backdrop_pixmap())
        content = self.content_rect()
        if self._border_radius:
            painter.setRenderHint(QPainter.RenderHint.Antialiasing)
            painter.setClipPath(pin_outline(content, self._border_radius))
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, self.zoom != 1.0)
        if self.window_roi_session is not None:
            wstate = self.window_roi_session.state
            if wstate == SourceWindowState.ACTIVE:
                if self.window_roi_session.uses_native_dwm_compositor:
                    painter.save()
                    painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_Source)
                    painter.fillRect(content, QColor(0, 0, 0, 1))
                    painter.restore()
                else:
                    live_img = self.window_roi_session.capture_current_image(fallback=self.display_image)
                    if self.thumbnail_mode and not self._thumb_source_rect.isEmpty():
                        painter.drawImage(content, live_img, self._thumb_source_rect)
                    else:
                        painter.drawImage(content, live_img)
            else:
                painter.save()
                painter.fillRect(content, QColor(24, 27, 34, 240))
                title_txt = "源窗口已最小化" if wstate == SourceWindowState.MINIMIZED else "源窗口已关闭"
                desc_txt = (
                    "实时更新已暂停，恢复源窗口后继续。"
                    if wstate == SourceWindowState.MINIMIZED
                    else "此窗口贴图已失效，请新建窗口贴图。"
                )
                src_txt = f"源窗口：{self.window_roi_session.source_title}"
                painter.setPen(QColor("#f8fafc"))
                f_bold = painter.font()
                f_bold.setBold(True)
                painter.setFont(f_bold)
                inner = content.adjusted(10.0, 10.0, -10.0, -10.0)
                painter.drawText(
                    inner,
                    Qt.AlignmentFlag.AlignCenter,
                    f"{title_txt}\n{desc_txt}\n{src_txt}",
                )
                painter.restore()
        elif self.thumbnail_mode and not self._thumb_source_rect.isEmpty():
            painter.drawImage(content, self.display_image, self._thumb_source_rect)
        else:
            painter.drawImage(content, self.display_image)
        preview_item = self._current_mark_preview_item()
        base_items = (
            self._pin_drag_preview_items
            if self._pin_drag_preview_items is not None
            else self.annotations.items
        )
        if (
            self._mark_text_editor is not None
            and self._editing_pin_text_index is not None
            and 0 <= self._editing_pin_text_index < len(base_items)
        ):
            base_items = base_items[: self._editing_pin_text_index] + base_items[self._editing_pin_text_index + 1 :]
        items_to_draw = (
            (*base_items, preview_item)
            if preview_item is not None
            else base_items
        )
        is_pin_am = self.is_pin_auto_mosaic_active()
        focused_pin_item = self.focused_pin_annotation() if self.is_markup_bar_visible() else None
        if (items_to_draw or is_pin_am or focused_pin_item is not None) and not self.hide_annotations and not content.isEmpty():
            src_rect = self._visible_source_rect()
            if not src_rect.isEmpty():
                painter.save()
                painter.setClipRect(content)
                sx = content.width() / src_rect.width()
                sy = content.height() / src_rect.height()
                painter.translate(content.x() - src_rect.x() * sx, content.y() - src_rect.y() * sy)
                painter.scale(sx, sy)
                if items_to_draw:
                    paint_annotation_items(
                        painter,
                        self._pin_canvas_rect(),
                        items_to_draw,
                        mosaic_provider=self._pin_mosaic_provider,
                        base_image=self.display_image,
                    )
                if is_pin_am:
                    paint_auto_mosaic_guides(
                        painter,
                        self.ensure_pin_auto_mosaic_ready(),
                        self.current_pin_auto_mosaic_rects(),
                        hovered_index=self._hovered_pin_auto_mosaic_index,
                    )
                if focused_pin_item is not None and not (
                    self._mark_drawing and self._pin_secondary_drag_state is None
                ):
                    accent_col = str(getattr(self.preferences, "theme_color", "#ff3388ff"))
                    ui_scale = max(0.6, float(self._dpr) / max(0.25, self.zoom))
                    paint_focused_annotation_handles(
                        painter,
                        focused_pin_item,
                        accent_color=accent_col,
                        scale=ui_scale,
                    )
                    if isinstance(focused_pin_item, (GeometryAnnotation, SpotlightAnnotation)) and focused_pin_item.shape == "rect":
                        paint_geometry_corner_handles(
                            painter,
                            focused_pin_item,
                            int(getattr(self.preferences, "geometry_control_point_display", 2)),
                            has_focus=True,
                            is_hovered=True,
                            dragging=(
                                self._pin_secondary_drag_state is not None
                                and self._pin_secondary_drag_state[1] == "corner"
                            ),
                            accent_color=accent_col,
                            handle_diameter=max(7.0, 8.0 * ui_scale),
                            min_offset=16.0,
                        )
                    elif isinstance(focused_pin_item, LineAnnotation) and focused_pin_item.mode == "arrow":
                        paint_arrow_curve_handle(
                            painter,
                            focused_pin_item,
                            disable_curve_point=bool(
                                getattr(self.preferences, "arrow_disable_curve_control_point", False)
                            ),
                            visible=True,
                            radius=max(5.0, 6.0 * ui_scale),
                        )
                painter.restore()
        if self.is_ocr_layer_active() and self._ocr_first >= 0 and self._ocr_last >= 0 and not content.isEmpty():
            src_rect = self._visible_source_rect()
            if not src_rect.isEmpty():
                painter.save()
                painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
                painter.setClipRect(content)
                sx = content.width() / src_rect.width()
                sy = content.height() / src_rect.height()
                painter.translate(content.x() - src_rect.x() * sx, content.y() - src_rect.y() * sy)
                painter.scale(sx, sy)
                hl = QColor(self.palette().color(QPalette.ColorRole.Highlight))
                hl.setAlphaF(0.32)
                first, last = sorted((self._ocr_first, self._ocr_last))
                painter.fillPath(self.ocr_data.path(range(first, last + 1)), hl)
                painter.restore()
        if self._roi_select_active and self._press_drag_moved and not content.isEmpty():
            sel_rect = QRectF(self._roi_select_start_local, self._roi_select_current_local).normalized().intersected(content)
            if not sel_rect.isEmpty():
                painter.save()
                painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
                accent = QColor(self.palette().color(QPalette.ColorRole.Highlight))
                fill = QColor(accent)
                fill.setAlpha(45)
                painter.fillRect(sel_rect, fill)
                pen = QPen(accent, 1.5, Qt.PenStyle.DashLine)
                painter.setPen(pen)
                painter.drawRect(sel_rect)
                painter.restore()
        if self.multi_selected and not content.isEmpty():
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
            painter.setPen(Qt.PenStyle.NoPen)
            badge_col = QColor(str(getattr(self.preferences, "theme_color", "#ff2b7de9")))
            if not badge_col.isValid():
                badge_col = QColor(self.palette().color(QPalette.ColorRole.Highlight))
            painter.setBrush(badge_col)
            painter.drawPolygon(
                multi_select_badge_polygon(
                    content.right(),
                    content.top(),
                    content.width(),
                    content.height(),
                )
            )
            painter.restore()
        painter.end()

    def hideEvent(self, event):
        super().hideEvent(event)
        if not self.isVisible():
            self.multi_select_manager.remove_pin(self)
        if self.penetration_bar is not None and not self.isVisible():
            self.penetration_bar.hide()
        if self.title_bar is not None and not self.isVisible():
            self.title_bar.hide()
        if self.markup_bar is not None and not self.isVisible():
            self.markup_bar.hide()
        if self.lock_tip_toast is not None and not self.isVisible():
            self.lock_tip_toast.hide()

    def moveEvent(self, event):
        super().moveEvent(event)
        if self.window_roi_session is not None:
            self.window_roi_session.update_destination(self._physical_content_dest_rect())
        if self.click_through and self.isVisible():
            self._sync_penetration_bar()
        if self.title_bar is not None:
            self.title_bar.reposition()
        if self.markup_bar is not None and self._markup_bar_open and self.isVisible():
            self.markup_bar.reposition()
        if self.lock_tip_toast is not None and self.lock_tip_toast.isVisible():
            self.lock_tip_toast.reposition()
        self.snapshot_changed.emit()

    def resizeEvent(self, event):
        super().resizeEvent(event)
        if self.window_roi_session is not None:
            self.window_roi_session.update_destination(self._physical_content_dest_rect())
        if self.click_through and self.isVisible():
            self._sync_penetration_bar()
        if self.title_bar is not None:
            self.title_bar.reposition()
        if self.markup_bar is not None and self._markup_bar_open and self.isVisible():
            self.markup_bar.reposition()
        if self.lock_tip_toast is not None and self.lock_tip_toast.isVisible():
            self.lock_tip_toast.reposition()
        self.snapshot_changed.emit()

    def wheelEvent(self, event):
        if self.is_lock_prohibited(PinLockType.DISABLE_MOVE):
            event.accept()
            return
        raw_delta = event.angleDelta().y() or event.angleDelta().x()
        delta = raw_delta / 120
        if not delta:
            event.ignore()
            return
        if (
            self.is_markup_bar_visible()
            and self.active_mark_tool == "text"
            and self.mark_style.text_mode == "text"
            and not event.modifiers()
            and not bool(getattr(self.preferences, "mark_disable_wheel_adjust", False))
        ):
            steps = int(round(delta)) or (1 if delta > 0 else -1)
            new_px = max(MIN_TEXT_FONT_SIZE, min(MAX_TEXT_FONT_SIZE, self.mark_style.font_size + steps * 2))
            if new_px != self.mark_style.font_size:
                self.set_mark_style(replace(self.mark_style, text_custom_size=new_px))
            event.accept()
            return
        code = encode_wheel_event_code(event.modifiers())
        opacity_code = int(getattr(self.preferences, "pin_mouse_opacity", 0x04000040))
        scale_code = int(getattr(self.preferences, "pin_mouse_scale", 0x40))
        fine_code = int(getattr(self.preferences, "pin_mouse_scale_fine", 0x08000040))
        if (opacity_code & 0xFFFF) != 0 and code == opacity_code:
            delta_opacity = delta * self.preferences.pin_wheel_opacity_step / 100
            self.set_opacity(self.opacity + delta_opacity)
            self.multi_select_manager.propagate_opacity_delta(self, delta_opacity)
            event.accept()
            return
        hit_scale = (scale_code & 0xFFFF) != 0 and code == scale_code
        hit_fine = (fine_code & 0xFFFF) != 0 and code == fine_code
        if hit_scale or hit_fine:
            if self.thumbnail_mode and not self.preferences.pin_wheel_zoom_in_thumbnail:
                event.accept()
                return
            anchor = resolve_pin_scale_anchor(
                self.preferences.pin_wheel_scale_mode,
                self.content_rect(),
                event.position(),
            )
            if anchor is None:
                event.accept()
                return
            use_fine = hit_fine and not hit_scale
            step = (
                self.preferences.pin_wheel_fine_step
                if use_fine
                else self.preferences.pin_wheel_step
            ) / 100
            delta_zoom = step * delta
            self.set_zoom(self.zoom + delta_zoom, anchor)
            self.multi_select_manager.propagate_zoom_delta(self, delta_zoom)
            event.accept()
            return
        event.ignore()

    def reset_view(self, local_pos: QPointF | None = None) -> bool:
        """Toggle between 100% zoom/opacity and saved view (`0x1400da880`)."""
        if self.is_lock_prohibited(PinLockType.DISABLE_MOVE):
            self.show_lock_tip()
            return False
        pos = local_pos if local_pos is not None else self.content_rect().center()
        anchor = resolve_pin_scale_anchor(
            self.preferences.pin_mid_button_scale_mode,
            self.content_rect(),
            pos,
        )
        if anchor is None:
            return False
        if self.thumbnail_mode:
            self.set_thumbnail_mode(False)
            anchor = resolve_pin_scale_anchor(
                self.preferences.pin_mid_button_scale_mode,
                self.content_rect(),
                pos,
            )
        if abs(self.opacity - 1.0) < 1e-6 and abs(self.zoom - 1.0) < 1e-6:
            target_opacity = self._mid_saved_opacity
            target_zoom = self._mid_saved_zoom
        else:
            self._mid_saved_opacity = self.opacity
            self._mid_saved_zoom = self.zoom
            target_opacity = 1.0
            target_zoom = 1.0
        self.set_zoom(target_zoom, anchor)
        self.set_opacity(target_opacity)
        return True

    def set_thumbnail_region_from_local_rect(self, local_rect: QRectF) -> bool:
        """Crop pin view into thumbnail mode using a dragged local sub-region (`Pin/selectRoiRegion`)."""
        if self.is_lock_prohibited(PinLockType.DISABLE_MOVE):
            self.show_lock_tip()
            return False
        content = self.content_rect()
        if content.isEmpty():
            return False
        clipped = local_rect.normalized().intersected(content)
        if clipped.width() < 4.0 or clipped.height() < 4.0:
            return False
        vis_src = self._visible_source_rect()
        if vis_src.isEmpty():
            return False
        sx = vis_src.width() / content.width()
        sy = vis_src.height() / content.height()
        crop_x = max(0.0, min(float(self.image.width() - 1), vis_src.x() + (clipped.x() - content.x()) * sx))
        crop_y = max(0.0, min(float(self.image.height() - 1), vis_src.y() + (clipped.y() - content.y()) * sy))
        crop_w = max(1.0, min(float(self.image.width()) - crop_x, clipped.width() * sx))
        crop_h = max(1.0, min(float(self.image.height()) - crop_y, clipped.height() * sy))
        new_w = max(24, round(clipped.width()))
        new_h = max(24, round(clipped.height()))
        global_tl = self.pos() + QPoint(round(clipped.x()) - self.MARGIN, round(clipped.y()) - self.MARGIN)
        if not self.thumbnail_mode:
            self._saved_normal_zoom = self.zoom
            self._saved_normal_pos = QPoint(self.pos())
        self.thumbnail_mode = True
        self.zoom = max(0.05, (new_w * self._dpr) / max(1.0, crop_w))
        self._thumb_source_rect = QRectF(crop_x, crop_y, crop_w, crop_h)
        self._thumb_size = QSize(new_w, new_h)
        self._thumb_moved = True
        self.resize(new_w + self.MARGIN * 2, new_h + self.MARGIN * 2)
        self.move(global_tl)
        self._sync_title_bar()
        self._sync_penetration_bar()
        self._sync_markup_bar()
        self._sync_ocr_layer_mode()
        self.update_tooltip()
        self.update()
        self.snapshot_changed.emit()
        self.state_changed.emit()
        return True

    def _trigger_copy_content(self) -> None:
        if not self.copy_selected_text():
            self.copy_image()

    def _trigger_copy_text_action(self) -> bool:
        if self.selected_ocr_text():
            return self.copy_selected_text()
        if self.all_ocr_text():
            return self.copy_all_text()
        if self._ocr_state == 0 and self.ocr_result is None:
            self._copy_all_on_ocr_done = True
            self.start_ocr(make_selectable=True)
            return True
        return False

    def open_context_menu_at(self, global_pos: QPoint) -> None:
        menu = self.build_context_menu(global_pos)
        try:
            self.exec_context_menu(menu, global_pos)
        finally:
            menu.deleteLater()

    def _dispatch_click_mouse_action(self, code: int, event) -> bool:
        """Dispatch click / double-click mouse action in `0x1400da470` priority order."""
        if (code & 0xFFFF) == 0:
            return False
        prefs = self.preferences
        local_pos = event.position()
        global_pos = event.globalPosition()
        if code == int(getattr(prefs, "pin_mouse_close", 0x2)):
            self.request_close(source="click")
            return True
        if code == int(getattr(prefs, "pin_mouse_destroy", 0)):
            self.destroy_pin(source="click")
            return True
        if code == int(getattr(prefs, "pin_mouse_roi", 0x02000002)):
            if not self.is_lock_prohibited(PinLockType.DISABLE_MOVE):
                self.set_thumbnail_mode(not self.thumbnail_mode, global_pos)
            else:
                self.show_lock_tip()
            return True
        if code == int(getattr(prefs, "pin_mouse_copy", 0)):
            self._trigger_copy_content()
            return True
        if code == int(getattr(prefs, "pin_mouse_reset", 0x10)):
            self.reset_view(local_pos)
            return True
        if code == int(getattr(prefs, "pin_mouse_copy_and_close", 0)):
            self._trigger_copy_content()
            self.request_close(source="click")
            return True
        if code == int(getattr(prefs, "pin_mouse_copy_text", 0x02000004)):
            self._trigger_copy_text_action()
            return True
        if code == int(getattr(prefs, "pin_mouse_menu", 0x4)):
            self.open_context_menu_at(global_pos.toPoint())
            return True
        if code == int(getattr(prefs, "pin_mouse_mark_bar", 0)):
            self.set_markup_bar_visible(not self.is_markup_bar_visible())
            return True
        if code == int(getattr(prefs, "pin_mouse_multi_select", 0x04000001)):
            self.multi_select_manager.toggle_pin(self)
            return True
        return False

    def build_drag_mime_data(self) -> QMimeData:
        """Build outward drag `QMimeData` (`0x1400d9b40` -> vtable+0x278)."""
        mime = QMimeData()
        selected_text = self.selected_ocr_text()
        if selected_text:
            mime.setText(selected_text)
            return mime
        exported = self.export_image()
        mime.setImageData(exported)
        digest_hex = self.image_digest.hex() if isinstance(self.image_digest, (bytes, bytearray)) else ""
        temp_png = write_drag_export_temp_png(exported, digest_hex=digest_hex)
        if temp_png is not None:
            mime.setUrls([QUrl.fromLocalFile(str(temp_png))])
        return mime

    def start_content_drag(self) -> bool:
        """Start outward `QDrag` with `<= 256px` `0.8` opacity preview (`0x1400d9b40`)."""
        if self._closed or self._active_content_drag is not None:
            return False
        exported = self.export_image()
        if exported is None or exported.isNull():
            return False
        mime = self.build_drag_mime_data()
        preview = build_drag_preview_pixmap(exported)
        drag = QDrag(self)
        drag.setMimeData(mime)
        drag.setPixmap(preview)
        drag.setHotSpot(QPoint(preview.width() // 2, preview.height() // 2))
        self._active_content_drag = drag
        supported = Qt.DropAction.CopyAction | Qt.DropAction.MoveAction
        try:
            if callable(self.drag_exec_handler):
                self.drag_exec_handler(drag, supported)
            else:
                drag.exec(supported)
        finally:
            self._active_content_drag = None
        return True

    def _has_active_drag_binding(self, drag_code: int) -> bool:
        if (drag_code & 0xFFFF) == 0 or self.click_through:
            return False
        prefs = self.preferences
        drag_content = int(getattr(prefs, "pin_mouse_drag_content", 0x04000080))
        if (drag_content & 0xFFFF) != 0 and drag_code == drag_content:
            return True
        if self.is_lock_prohibited(PinLockType.DISABLE_MOVE):
            return False
        select_roi = int(getattr(prefs, "pin_select_roi_region", 0x100))
        move_roi = int(getattr(prefs, "pin_move_roi_region", 0x02000080))
        adjust_code = int(getattr(prefs, "pin_mouse_adjust", 0x80))
        adjust_no_ocr = int(getattr(prefs, "pin_mouse_adjust_ignore_ocr", 0x08000080))
        if (select_roi & 0xFFFF) != 0 and drag_code == select_roi:
            return True
        if self.thumbnail_mode and (move_roi & 0xFFFF) != 0 and drag_code == move_roi:
            return True
        if (adjust_no_ocr & 0xFFFF) != 0 and drag_code == adjust_no_ocr:
            return True
        if (adjust_code & 0xFFFF) != 0 and drag_code == adjust_code:
            return True
        return False

    def _apply_hover_cursor(self, local_pos: QPointF):
        if (
            self.is_markup_bar_visible()
            and not self.click_through
            and self.content_rect().contains(local_pos)
        ):
            src_pt = self._local_to_clamped_source_int(local_pos)
            sec_hit = self.hit_pin_secondary_edit_target(src_pt)
            if sec_hit is not None:
                self._hover_handle = None
                if sec_hit[1] in ("corner", "curve"):
                    self.setCursor(Qt.CursorShape.PointingHandCursor)
                    return
                sec_cur = cursor_for_secondary_handle(sec_hit[1])
                if sec_cur is not None:
                    self.setCursor(sec_cur)
                    return
            if self.active_mark_tool is not None:
                self._hover_handle = None
                if self.active_mark_tool == "pencil":
                    max_w = int(getattr(self.preferences, "max_pencil_width", 50))
                    pen_w = self.mark_style.effective_pencil_width(max_w) * self.zoom / max(0.1, self._dpr)
                    ctype = int(getattr(self.preferences, "pencil_cursor_type", 3))
                    self.setCursor(build_pencil_cursor(ctype, pen_w, self.mark_style.color))
                elif self.active_mark_tool == "text":
                    self.setCursor(
                        Qt.CursorShape.PointingHandCursor
                        if self.mark_style.text_mode == "watermark"
                        else Qt.CursorShape.IBeamCursor
                    )
                elif self.is_pin_auto_mosaic_active():
                    hit_am = hit_test_auto_mosaic_candidate(self.ensure_pin_auto_mosaic_ready(), src_pt)
                    if hit_am != self._hovered_pin_auto_mosaic_index:
                        self._hovered_pin_auto_mosaic_index = hit_am
                        self.update()
                    self.setCursor(
                        Qt.CursorShape.PointingHandCursor if hit_am is not None else Qt.CursorShape.ArrowCursor
                    )
                else:
                    self.setCursor(build_capture_cross_cursor(self._dpr))
                return
        if self.is_lock_prohibited(PinLockType.DISABLE_MOVE):
            self._hover_handle = None
            self.setCursor(Qt.CursorShape.ArrowCursor)
            return
        handle = (
            hit_test_pin_frame(local_pos, self.width(), self.height(), margin=self.MARGIN)
            if self.preferences.pin_border_resize
            else None
        )
        if handle != self._hover_handle:
            self._hover_handle = handle
        if handle is None and self.is_ocr_layer_active():
            src_pt = self._local_to_source_point(local_pos)
            if src_pt is not None and self.ocr_data.character_at(src_pt) >= 0:
                self.setCursor(Qt.CursorShape.IBeamCursor)
                return
        self.setCursor(_HANDLE_TO_CURSOR.get(handle, Qt.CursorShape.OpenHandCursor))

    def _begin_pin_secondary_edit_drag(self, sec_idx: int, sec_handle: str, src_pt: tuple[int, int], modifiers) -> None:
        if sec_idx != self._unblurred_pin_mark_index:
            self._blur_pin_new_annotation()
        orig_item = self.annotations.items[sec_idx]
        self._set_focused_pin_mark_index(sec_idx, sync_style=(sec_idx != self._focused_pin_mark_index))
        self._pin_secondary_drag_state = (sec_idx, sec_handle, src_pt, orig_item, self.annotations.items)
        self._pin_drag_preview_items = self.annotations.items
        self._mark_drawing = True
        self._mark_start_src = src_pt
        self._mark_current_src = src_pt
        self._mark_shift_held = bool(modifiers & Qt.KeyboardModifier.ShiftModifier)
        self.update()

    def mousePressEvent(self, event):
        if (
            self.is_markup_bar_visible()
            and not self.click_through
            and self.content_rect().contains(event.position())
        ):
            if self.active_mark_tool is not None:
                if event.button() == Qt.MouseButton.RightButton:
                    if self._mark_drawing:
                        self._cancel_mark_drawing()
                        self.update()
                    else:
                        self.set_active_mark_tool(None)
                    self._suppress_next_context_menu = True
                    event.accept()
                    return
                if event.button() == Qt.MouseButton.LeftButton:
                    src_pt = self._local_to_clamped_source_int(event.position())
                    tool = self.active_mark_tool
                    if tool == "text":
                        if self.mark_style.text_mode == "watermark":
                            self.open_pin_watermark_dialog()
                        elif not self.edit_pin_text_annotation_at(event.position(), src_pt):
                            self._blur_pin_new_annotation()
                            self._set_focused_pin_mark_index(None)
                            self._open_mark_text_editor(event.position(), src_pt)
                        event.accept()
                        return
                    self.commit_mark_text_editor()
                    if self.is_pin_auto_mosaic_active():
                        self.toggle_pin_auto_mosaic_at(src_pt)
                        event.accept()
                        return
                    sec_hit = self.hit_pin_secondary_edit_target(src_pt)
                    if sec_hit is not None and self.can_secondary_edit_pin_mark(sec_hit[0]):
                        self._begin_pin_secondary_edit_drag(sec_hit[0], sec_hit[1], src_pt, event.modifiers())
                        event.accept()
                        return
                    if tool == "eraser" and self.mark_style.eraser_mode == "brush":
                        self._blur_pin_new_annotation()
                        self._set_focused_pin_mark_index(None)
                        self._mark_drawing = True
                        self._mark_start_src = src_pt
                        self._mark_current_src = src_pt
                        auto_serial = bool(getattr(self.preferences, "serial_auto_update_on_delete", True))
                        if self.annotations.erase_at(
                            src_pt,
                            float(self.mark_style.eraser_radius),
                            auto_update_serial=auto_serial,
                        ):
                            self._sync_markup_bar()
                            self.update()
                            self.snapshot_changed.emit()
                            self.state_changed.emit()
                        event.accept()
                        return
                    self._blur_pin_new_annotation()
                    self._set_focused_pin_mark_index(None)
                    self._mark_drawing = True
                    self._mark_start_src = src_pt
                    self._mark_current_src = src_pt
                    self._mark_points_src = [src_pt]
                    self._mark_shift_held = bool(event.modifiers() & Qt.KeyboardModifier.ShiftModifier)
                    self.update()
                    event.accept()
                    return
            elif event.button() == Qt.MouseButton.LeftButton:
                self.commit_mark_text_editor()
                src_pt = self._local_to_clamped_source_int(event.position())
                sec_hit = self.hit_pin_secondary_edit_target(src_pt)
                if sec_hit is not None and self.can_secondary_edit_pin_mark(sec_hit[0]):
                    self._begin_pin_secondary_edit_drag(sec_hit[0], sec_hit[1], src_pt, event.modifiers())
                    event.accept()
                    return
                if self._focused_pin_mark_index is not None:
                    self._blur_pin_new_annotation()
                    self._set_focused_pin_mark_index(None)
                    self.update()

        self.commit_mark_text_editor()
        self._handled_click_on_press = False
        self._press_drag_moved = False
        self._content_drag_pending = False
        self._press_global_pos = QPointF(event.globalPosition())
        click_code = encode_click_event_code(event.button(), event.modifiers(), double_click=False)
        drag_code = encode_drag_event_code(event.button(), event.modifiers())
        self._press_click_code = click_code
        menu_code = int(getattr(self.preferences, "pin_mouse_menu", 0x4))
        defer_modal_menu = (menu_code & 0xFFFF) != 0 and click_code == menu_code
        drag_content = int(getattr(self.preferences, "pin_mouse_drag_content", 0x04000080))

        if not self.click_through and (drag_content & 0xFFFF) != 0 and drag_code == drag_content:
            self._content_drag_pending = True
            event.accept()
            return

        if self.is_lock_prohibited(PinLockType.DISABLE_MOVE):
            if event.button() == Qt.MouseButton.LeftButton:
                self._locked_press_global = QPointF(event.globalPosition())
                self._locked_drag_tip_shown = False
            if not defer_modal_menu and self._dispatch_click_mouse_action(click_code, event):
                self._handled_click_on_press = True
                if event.button() == Qt.MouseButton.RightButton:
                    self._suppress_next_context_menu = True
            event.accept()
            return

        if not self._has_active_drag_binding(drag_code):
            if not defer_modal_menu and self._dispatch_click_mouse_action(click_code, event):
                self._handled_click_on_press = True
                if event.button() == Qt.MouseButton.RightButton:
                    self._suppress_next_context_menu = True
                event.accept()
            return

        prefs = self.preferences
        select_roi = int(getattr(prefs, "pin_select_roi_region", 0x100))
        move_roi = int(getattr(prefs, "pin_move_roi_region", 0x02000080))
        adjust_code = int(getattr(prefs, "pin_mouse_adjust", 0x80))
        adjust_no_ocr = int(getattr(prefs, "pin_mouse_adjust_ignore_ocr", 0x08000080))

        if self.thumbnail_mode and (move_roi & 0xFFFF) != 0 and drag_code == move_roi:
            self._roi_pan_active = True
            self._roi_pan_start_global = QPointF(event.globalPosition())
            self._roi_pan_start_crop = QRectF(self._thumb_source_rect)
            self.setCursor(Qt.CursorShape.ClosedHandCursor)
            event.accept()
            return

        if (select_roi & 0xFFFF) != 0 and drag_code == select_roi:
            self._roi_select_active = True
            self._roi_select_start_local = QPointF(event.position())
            self._roi_select_current_local = QPointF(event.position())
            event.accept()
            return

        ignore_ocr = (adjust_no_ocr & 0xFFFF) != 0 and drag_code == adjust_no_ocr
        if ignore_ocr or ((adjust_code & 0xFFFF) != 0 and drag_code == adjust_code):
            handle = (
                hit_test_pin_frame(event.position(), self.width(), self.height(), margin=self.MARGIN)
                if self.preferences.pin_border_resize
                else None
            )
            if handle is not None:
                self._resize_handle = handle
                self._resize_start_global = event.globalPosition()
                self._resize_start_content = QRectF(self.content_global_rect())
                self._resize_start_crop = QRectF(self._thumb_source_rect)
                self.setCursor(_HANDLE_TO_CURSOR[handle])
            else:
                if not ignore_ocr and self.is_ocr_layer_active():
                    src_pt = self._local_to_source_point(event.position())
                    idx = self.ocr_data.character_at(src_pt) if src_pt is not None else -1
                    self.clear_ocr_selection()
                    if idx >= 0:
                        self._ocr_anchor = idx
                        self.setCursor(Qt.CursorShape.IBeamCursor)
                        event.accept()
                        return
                self.drag_offset = event.globalPosition().toPoint() - self.pos()
                self.multi_select_manager.start_group_drag(self, event.globalPosition())
                if self.preferences.pin_hide_on_shake:
                    self._shake.start(event.globalPosition().x(), time.monotonic_ns() // 1_000_000)
                self.setCursor(Qt.CursorShape.ClosedHandCursor)
            event.accept()

    def mouseDoubleClickEvent(self, event):
        if (
            self.is_markup_bar_visible()
            and not self.click_through
            and event.button() == Qt.MouseButton.LeftButton
            and self.content_rect().contains(event.position())
        ):
            src_pt = self._local_to_clamped_source_int(event.position())
            if self.edit_pin_text_annotation_at(event.position(), src_pt):
                self._cancel_mark_drawing()
                event.accept()
                return
        self._locked_press_global = None
        self._press_click_code = 0
        self._content_drag_pending = False
        self._roi_select_active = False
        self._roi_pan_active = False
        self.drag_offset = None
        self._resize_handle = None
        self._suppress_release_click = True
        self.multi_select_manager.restore_recent_click_clear_if_matching(self)
        dbl_code = encode_click_event_code(event.button(), event.modifiers(), double_click=True)
        if self._dispatch_click_mouse_action(dbl_code, event):
            if event.button() == Qt.MouseButton.RightButton:
                self._suppress_next_context_menu = True
            event.accept()

    def _drag_resize_thumbnail(self, delta: QPointF):
        handle = self._resize_handle or "se"
        start = self._resize_start_content
        max_w = max(24, round(self.image.width() * self.zoom / self._dpr))
        max_h = max(24, round(self.image.height() * self.zoom / self._dpr))
        min_side = min(24, max_w, max_h)

        dx, dy = float(delta.x()), float(delta.y())
        new_w = round(start.width() + (dx if "e" in handle else (-dx if "w" in handle else 0.0)))
        new_h = round(start.height() + (dy if "s" in handle else (-dy if "n" in handle else 0.0)))
        new_w = max(min_side, min(max_w, new_w))
        new_h = max(min_side, min(max_h, new_h))

        left = start.right() - new_w if "w" in handle else start.left()
        top = start.bottom() - new_h if "n" in handle else start.top()

        scale_to_src = self._dpr / max(0.01, self.zoom)
        crop_w = min(float(self.image.width()), new_w * scale_to_src)
        crop_h = min(float(self.image.height()), new_h * scale_to_src)
        if "w" in handle:
            crop_x = max(0.0, self._resize_start_crop.right() - crop_w)
        else:
            crop_x = min(self._resize_start_crop.left(), self.image.width() - crop_w)
        if "n" in handle:
            crop_y = max(0.0, self._resize_start_crop.bottom() - crop_h)
        else:
            crop_y = min(self._resize_start_crop.top(), self.image.height() - crop_h)

        self._thumb_size = QSize(new_w, new_h)
        self._thumb_source_rect = QRectF(max(0.0, crop_x), max(0.0, crop_y), crop_w, crop_h)
        self._thumb_moved = True
        self.resize(new_w + self.MARGIN * 2, new_h + self.MARGIN * 2)
        self.move(round(left) - self.MARGIN, round(top) - self.MARGIN)
        self.update_tooltip()
        self.update()
        self.state_changed.emit()

    def mouseMoveEvent(self, event):
        if self._mark_drawing:
            src_pt = self._local_to_clamped_source_int(event.position())
            self._mark_current_src = src_pt
            self._mark_shift_held = bool(event.modifiers() & Qt.KeyboardModifier.ShiftModifier)
            if self._pin_secondary_drag_state is not None:
                idx, handle, start_pt, orig_item, base_items = self._pin_secondary_drag_state
                if handle == "corner" and isinstance(orig_item, (GeometryAnnotation, SpotlightAnnotation)):
                    new_r = compute_dragged_corner_radius(orig_item.rect, src_pt)
                    transformed: AnnotationItem = replace(orig_item, corner_radius=new_r)
                elif handle == "curve" and isinstance(orig_item, LineAnnotation):
                    transformed = replace(orig_item, mid_control_point=src_pt)
                else:
                    transformed = apply_secondary_edit_drag(
                        orig_item,
                        handle,
                        start_pt,
                        src_pt,
                        self._pin_canvas_rect(),
                        shift_down=self._mark_shift_held,
                    )
                updated_list = list(base_items)
                updated_list[idx] = transformed
                self._pin_drag_preview_items = tuple(updated_list)
                self.update()
                event.accept()
                return
            tool = self.active_mark_tool
            if tool == "eraser" and self.mark_style.eraser_mode == "brush":
                auto_serial = bool(getattr(self.preferences, "serial_auto_update_on_delete", True))
                if self.annotations.erase_at(
                    src_pt,
                    float(self.mark_style.eraser_radius),
                    auto_update_serial=auto_serial,
                ):
                    self._sync_markup_bar()
                    self.snapshot_changed.emit()
                    self.state_changed.emit()
                self.update()
                event.accept()
                return
            if tool in ("pencil", "mosaic") and (not self._mark_points_src or self._mark_points_src[-1] != src_pt):
                self._mark_points_src.append(src_pt)
            self.update()
            event.accept()
            return
        if self._content_drag_pending:
            drag_delta = event.globalPosition() - self._press_global_pos
            threshold = max(4.0, float(QApplication.startDragDistance()))
            if math.hypot(drag_delta.x(), drag_delta.y()) >= threshold:
                self._content_drag_pending = False
                self._press_drag_moved = True
                self._press_click_code = 0
                self.start_content_drag()
            event.accept()
            return
        if self.is_lock_prohibited(PinLockType.DISABLE_MOVE):
            if (
                self._locked_press_global is not None
                and not self._locked_drag_tip_shown
                and (event.buttons() & Qt.MouseButton.LeftButton)
            ):
                cur = event.globalPosition()
                if drag_exceeds_lock_tip_threshold(
                    self._locked_press_global.x(),
                    self._locked_press_global.y(),
                    cur.x(),
                    cur.y(),
                ):
                    self._locked_drag_tip_shown = True
                    self.show_lock_tip()
            return
        if self._roi_pan_active:
            delta = event.globalPosition() - self._roi_pan_start_global
            if abs(delta.x()) >= 1.0 or abs(delta.y()) >= 1.0:
                self._press_drag_moved = True
                content = self.content_rect()
                crop = self._roi_pan_start_crop
                if not content.isEmpty() and not crop.isEmpty():
                    dx_src = -delta.x() * (crop.width() / content.width())
                    dy_src = -delta.y() * (crop.height() / content.height())
                    max_x = max(0.0, float(self.image.width()) - crop.width())
                    max_y = max(0.0, float(self.image.height()) - crop.height())
                    nx = max(0.0, min(max_x, crop.x() + dx_src))
                    ny = max(0.0, min(max_y, crop.y() + dy_src))
                    self._thumb_source_rect = QRectF(nx, ny, crop.width(), crop.height())
                    self._thumb_moved = True
                    self.update()
                    self.snapshot_changed.emit()
            event.accept()
            return
        if self._roi_select_active:
            self._roi_select_current_local = QPointF(event.position())
            drag_delta = event.globalPosition() - self._press_global_pos
            if abs(drag_delta.x()) >= 4.0 or abs(drag_delta.y()) >= 4.0:
                self._press_drag_moved = True
            if self._press_drag_moved:
                self.update()
            event.accept()
            return
        if self._resize_handle is not None:
            self._press_drag_moved = True
            delta = event.globalPosition() - self._resize_start_global
            if self.thumbnail_mode:
                self._drag_resize_thumbnail(delta)
            else:
                new_zoom, new_pos = resize_pin_zoom(
                    self._resize_start_content,
                    self._resize_handle,
                    delta,
                    self.image.size(),
                    self._dpr,
                    self.zoom_bounds(),
                    margin=self.MARGIN,
                )
                self.zoom = new_zoom
                self.resize(
                    max(1, round(self.image.width() * new_zoom / self._dpr)) + self.MARGIN * 2,
                    max(1, round(self.image.height() * new_zoom / self._dpr)) + self.MARGIN * 2,
                )
                self.move(new_pos)
                self.update_tooltip()
                self.update()
                self.state_changed.emit()
            return
        if self._ocr_anchor >= 0:
            self._press_drag_moved = True
            if not self.is_ocr_layer_active():
                self.clear_ocr_selection()
                return
            src_pt = self._local_to_source_point(event.position(), clamp=True)
            if src_pt is not None:
                self._ocr_first = self._ocr_anchor
                self._ocr_last = self.ocr_data.character_at(src_pt, nearest=True)
                self.update()
            event.accept()
            return
        if self.drag_offset is not None:
            new_pos = event.globalPosition().toPoint() - self.drag_offset
            if new_pos != self.pos():
                self._press_drag_moved = True
                if self.thumbnail_mode:
                    self._thumb_moved = True
                self.move(new_pos)
                self.multi_select_manager.update_group_drag(self, event.globalPosition())
                if (self.preferences.pin_hide_on_shake
                        and self._shake.update(event.globalPosition().x(),
                                               time.monotonic_ns() // 1_000_000, self._dpr)):
                    self.shake_requested.emit(self)
            return
        if event.buttons() == Qt.MouseButton.NoButton:
            self._apply_hover_cursor(event.position())

    def mouseReleaseEvent(self, event):
        if self._mark_drawing and event.button() == Qt.MouseButton.LeftButton:
            src_pt = self._local_to_clamped_source_int(event.position())
            self._mark_current_src = src_pt
            self._mark_shift_held = bool(event.modifiers() & Qt.KeyboardModifier.ShiftModifier)
            if self._pin_secondary_drag_state is not None:
                idx, handle, start_pt, orig_item, base_items = self._pin_secondary_drag_state
                if handle == "corner" and isinstance(orig_item, (GeometryAnnotation, SpotlightAnnotation)):
                    new_r = compute_dragged_corner_radius(orig_item.rect, src_pt)
                    transformed: AnnotationItem = replace(orig_item, corner_radius=new_r)
                elif handle == "curve" and isinstance(orig_item, LineAnnotation):
                    transformed = replace(orig_item, mid_control_point=src_pt)
                else:
                    transformed = apply_secondary_edit_drag(
                        orig_item,
                        handle,
                        start_pt,
                        src_pt,
                        self._pin_canvas_rect(),
                        shift_down=self._mark_shift_held,
                    )
                updated_list = list(base_items)
                updated_list[idx] = transformed
                self._cancel_mark_drawing()
                if self.annotations.commit_snapshot(updated_list):
                    self.snapshot_changed.emit()
                    self.state_changed.emit()
                self._set_focused_pin_mark_index(idx, sync_style=False)
                self._sync_markup_bar()
                self.update()
                self._apply_hover_cursor(event.position())
                event.accept()
                return
            if self.active_mark_tool in ("pencil", "mosaic") and (
                not self._mark_points_src or self._mark_points_src[-1] != src_pt
            ):
                self._mark_points_src.append(src_pt)
            item = self._build_mark_item_from_drag()
            self._cancel_mark_drawing()
            if item is not None and self.annotations.add(item):
                if isinstance(item, SerialAnnotation) and bool(
                    getattr(self.preferences, "serial_global_counting", False)
                ):
                    save_global_serial_index(item.number + 1)
                if not isinstance(item, EraserRectAnnotation):
                    self._record_new_pin_annotation(len(self.annotations.items) - 1)
                self._sync_markup_bar()
                self.snapshot_changed.emit()
                self.state_changed.emit()
            self.update()
            self._apply_hover_cursor(event.position())
            event.accept()
            return

        was_roi_select = self._roi_select_active
        was_roi_pan = self._roi_pan_active
        was_drag_moved = self._press_drag_moved
        pending_click = self._press_click_code
        handled_on_press = self._handled_click_on_press
        suppress_dbl = self._suppress_release_click

        self._content_drag_pending = False
        self._roi_select_active = False
        self._roi_pan_active = False
        self._press_click_code = 0
        self._handled_click_on_press = False
        self._suppress_release_click = False
        self._press_drag_moved = False
        self.multi_select_manager.end_group_drag()

        if self._ocr_anchor >= 0:
            if self._ocr_last < 0:
                self.clear_ocr_selection()
            self._ocr_anchor = -1
        self.drag_offset = None
        self._resize_handle = None
        self._locked_press_global = None
        self._locked_drag_tip_shown = False

        multi_code = int(getattr(self.preferences, "pin_mouse_multi_select", 0x04000001))
        multi_mod = multi_code & 0xFFFF0000
        cur_mod = encode_qt_modifiers(event.modifiers())
        holding_multi_mod = multi_mod != 0 and (cur_mod & multi_mod) == multi_mod
        is_multi_click = (multi_code & 0xFFFF) != 0 and pending_click == multi_code
        if not holding_multi_mod and not is_multi_click and not suppress_dbl:
            if self.multi_select_manager.count() > 0:
                if not self.multi_select_manager.is_selected(self):
                    self.multi_select_manager.clear_selection()
                elif event.button() == Qt.MouseButton.LeftButton and not was_drag_moved:
                    self.multi_select_manager.clear_selection_from_single_click(self)
            if self.multi_select_manager.count() == 0 and not self._closed:
                self.multi_select_manager.record_active_pin(self, holding_multi_modifier=False)

        if was_roi_select:
            if was_drag_moved:
                sel = QRectF(self._roi_select_start_local, QPointF(event.position()))
                self.set_thumbnail_region_from_local_rect(sel)
                self.update()
                if event.button() == Qt.MouseButton.RightButton:
                    self._suppress_next_context_menu = True
                self._apply_hover_cursor(event.position())
                return
            self.update()

        if was_roi_pan and was_drag_moved:
            if event.button() == Qt.MouseButton.RightButton:
                self._suppress_next_context_menu = True
            self._apply_hover_cursor(event.position())
            return

        if not was_drag_moved and not handled_on_press and not suppress_dbl and pending_click != 0:
            if self._dispatch_click_mouse_action(pending_click, event):
                if event.button() == Qt.MouseButton.RightButton:
                    self._suppress_next_context_menu = True

        if not self._closed:
            self._apply_hover_cursor(event.position())

    def _extract_dropped_image(self, mime_data) -> QImage | None:
        return extract_replaceable_image(mime_data, int(self.preferences.pin_supported_types))

    def close_as_replaced_source(self, *, destroy: bool) -> bool:
        """Close or permanently destroy source pin after replacement (`0x1400c0cd0` / `0x1400c0e40`)."""
        if self._closed:
            return False
        self.record_close_history = not bool(destroy)
        return bool(self.close())

    def replace_from_mime_data(self, mime_data) -> bool:
        """Replace pin content from `QMimeData` (`0x1400c66d0`)."""
        if self.replace_handler is not None:
            return self.replace_handler(self, mime_data) is not None
        dropped = self._extract_dropped_image(mime_data)
        if dropped is None:
            return False
        self.replace_image(dropped)
        return True

    def replace_from_clipboard(self) -> bool:
        """Replace pin content from system clipboard (`0x140215950` case 5 -> `0x1400c66d0`)."""
        if self.is_lock_prohibited(PinLockType.DISABLE_ACCEPT_DRAG):
            self.show_lock_tip()
            return False
        return self.replace_from_mime_data(QApplication.clipboard().mimeData())

    def replace_image(self, image: QImage):
        if image is None or image.isNull():
            raise ValueError("无法替换为无效图片")
        translation = getattr(self, "translation", None)
        if translation is not None:
            translation.close()
            self.translation = None
            self.set_translation_status("")
        self.commit_mark_text_editor()
        self._cancel_mark_drawing()
        self.annotations.reset()
        self._pin_mosaic_cache.clear()
        self.hide_annotations = False
        self.image = image.copy()
        self.image_digest = compute_pin_image_digest(self.image)
        self._display_image = None
        self.set_ocr_result(None)
        self._thumb_source_rect = QRectF(0, 0, self.image.width(), self.image.height())
        if self.thumbnail_mode:
            self.set_thumbnail_mode(False)
        self.set_zoom(self.zoom)
        self._sync_markup_bar()
        self._backdrop_cache = None
        self.update_tooltip()
        self.update()
        self.snapshot_changed.emit()

    def dragEnterEvent(self, event):
        mime = event.mimeData()
        mask = int(self.preferences.pin_supported_types)
        can_accept = mime is not None and (
            (mime.hasImage() and bool(mask & 1))
            or (mime.hasUrls() and bool(mask & 4))
            or (mime.hasText() and bool(mask & (2 | 8 | 16)) and bool((mime.text() or "").strip()))
        )
        if can_accept:
            event.acceptProposedAction()
        else:
            event.ignore()

    def dropEvent(self, event):
        if self.is_lock_prohibited(PinLockType.DISABLE_ACCEPT_DRAG):
            self.show_lock_tip()
            event.ignore()
            return
        source = event.source()
        if isinstance(source, QWidget) and source.window() is self:
            event.ignore()
            return
        if not self.replace_from_mime_data(event.mimeData()):
            event.ignore()
            return
        event.acceptProposedAction()

    def build_context_menu(self, global_pos: QPoint | None = None):
        menu = QMenu(self)
        show_shortcuts = bool(self.preferences.pin_show_menu_shortcut)

        def _bind_shortcut(action, sequence: str):
            action.setShortcut(QKeySequence(sequence))
            action.setShortcutVisibleInContextMenu(show_shortcuts)
            return action

        if self.window_roi_session is not None:
            menu.addAction("转换为图片贴图", self.convert_to_image_pin)
            menu.addSeparator()

        if self.selected_ocr_text():
            _bind_shortcut(menu.addAction("复制选定文本", self.copy_selected_text), "Ctrl+C")
            if self.all_ocr_text():
                menu.addAction("复制所有文本", self.copy_all_text)
            menu.addAction("复制图像", self.copy_image)
        else:
            _bind_shortcut(menu.addAction("复制图像", self.copy_image), "Ctrl+C")
            if self.all_ocr_text():
                menu.addAction("复制所有文本", self.copy_all_text)
        if self.is_ocr_layer_active():
            menu.addAction("全选识别文本", self.select_all_ocr_text)
        selectable_action = menu.addAction("可选择文字")
        selectable_action.setCheckable(True)
        selectable_action.setChecked(self.text_selectable)
        selectable_action.triggered.connect(self.set_text_selectable)
        menu.addAction("识别文字", lambda: self.start_ocr(make_selectable=True))
        if self.ai_recognize_handler is not None:
            ai_menu = menu.addMenu("高级识别")
            ai_menu.addAction("文档识别", lambda: self.ai_recognize_handler(self, "document"))
            ai_menu.addAction("表格识别", lambda: self.ai_recognize_handler(self, "table"))
            ai_menu.addAction("公式识别", lambda: self.ai_recognize_handler(self, "formula"))
        replace_action = _bind_shortcut(
            menu.addAction("替换内容", self.replace_from_clipboard),
            "Ctrl+V",
        )
        replace_action.setEnabled(not self.is_lock_prohibited(PinLockType.DISABLE_ACCEPT_DRAG))
        _bind_shortcut(
            menu.addAction("保存图像", lambda: self.save_requested.emit(self.export_image())),
            "Ctrl+S",
        )
        if self.image_edit_handler is not None:
            menu.addAction("图像编辑", lambda: self.image_edit_handler(self))
        if self.print_handler is not None:
            menu.addAction("打印图像", lambda: self.print_handler(self))
        move_locked = self.is_lock_prohibited(PinLockType.DISABLE_MOVE)
        for title, current, values, setter in [
            ("缩放", self.zoom, (0.25, 0.5, 1.0, 2.0, 4.0), self.set_zoom),
            ("透明度", self.opacity, (1.0, 0.8, 0.6, 0.4, 0.2), self.set_opacity),
        ]:
            sub = menu.addMenu(f"{title}  {current:.0%}")
            sub.setEnabled(not move_locked)
            for value in values:
                action = sub.addAction(f"{value:.0%}")
                action.setCheckable(True)
                action.setChecked(abs(current - value) < 0.005)
                action.triggered.connect(
                    lambda checked=False, target=value, function=setter: function(target)
                )
            if title == "缩放":
                sub.addAction("适合当前屏幕", self.fit_to_screen)
        menu.addSeparator()

        through = _bind_shortcut(menu.addAction("鼠标穿透"), "Ctrl+T")
        through.setCheckable(True)
        through.setChecked(self.click_through)
        through.triggered.connect(self.set_click_through)

        topmost = menu.addAction("置顶显示")
        topmost.setCheckable(True)
        topmost.setChecked(self.always_on_top)
        topmost.triggered.connect(
            lambda checked: self.set_always_on_top(checked, interactive=True)
        )

        lock_action = _bind_shortcut(menu.addAction("锁定"), "Ctrl+L")
        lock_action.setCheckable(True)
        lock_action.setChecked(self.locked)
        lock_action.triggered.connect(self.set_locked)

        thumb_title = "缩略图模式\tShift+双击" if show_shortcuts else "缩略图模式"
        thumb_action = menu.addAction(thumb_title)
        thumb_action.setCheckable(True)
        thumb_action.setChecked(self.thumbnail_mode)
        thumb_action.setEnabled(not move_locked)
        thumb_action.triggered.connect(
            lambda checked: self.set_thumbnail_mode(checked, global_pos if checked else None)
        )
        title_action = menu.addAction("设置标题", self.start_title_edit)
        title_action.setEnabled(not move_locked)

        markup_action = menu.addAction("标注工具栏")
        markup_action.setCheckable(True)
        markup_action.setChecked(self.is_markup_bar_visible())
        markup_action.setEnabled(not self.click_through)
        markup_action.triggered.connect(self.set_markup_bar_visible)

        if self.annotations.items:
            hide_mark_action = menu.addAction("隐藏标注")
            hide_mark_action.setCheckable(True)
            hide_mark_action.setChecked(self.hide_annotations)
            hide_mark_action.triggered.connect(self.set_hide_annotations)

        menu.addSeparator()
        close_action = _bind_shortcut(
            menu.addAction("关闭", lambda checked=False: self.request_close(source="click")),
            "Esc",
        )
        close_action.setEnabled(not self.is_lock_prohibited(PinLockType.DISABLE_CLOSE_BY_CLICK))
        destroy_action = menu.addAction(
            "销毁",
            lambda checked=False: self.destroy_pin(source="click"),
        )
        destroy_action.setEnabled(not self.is_lock_prohibited(PinLockType.DISABLE_CLOSE_BY_CLICK))
        return menu

    def copy_image(self):
        image=self.export_image()
        if self.copy_handler is not None:
            self.copy_handler(image)
        else:
            QApplication.clipboard().setImage(image)

    def exec_context_menu(self, menu: QMenu, global_pos: QPoint):
        attr = Qt.ApplicationAttribute.AA_DontShowShortcutsInContextMenus
        prev = QCoreApplication.testAttribute(attr)
        QCoreApplication.setAttribute(attr, not bool(self.preferences.pin_show_menu_shortcut))
        try:
            return menu.exec(global_pos)
        finally:
            QCoreApplication.setAttribute(attr, prev)

    def contextMenuEvent(self, event):
        if self._suppress_next_context_menu:
            self._suppress_next_context_menu = False
            event.accept()
            return
        if event.reason() == event.Reason.Mouse:
            menu_code = int(getattr(self.preferences, "pin_mouse_menu", 0x4))
            if menu_code != 0x4:
                event.ignore()
                return
        self.open_context_menu_at(event.globalPos())

    def _dispatch_pin_builtin_shortcut(self, action_id: str | None) -> bool:
        if not action_id:
            return False
        if action_id == "pin.copy":
            if not self.copy_selected_text():
                self.copy_image()
            return True
        if action_id == "pin.save":
            self.save_requested.emit(self.export_image())
            return True
        if action_id == "pin.replace":
            self.replace_from_clipboard()
            return True
        if action_id == "pin.penetration":
            self.set_click_through(not self.click_through)
            return True
        if action_id == "pin.lock":
            self.set_locked(not self.locked)
            return True
        if action_id == "pin.destroy":
            self.destroy_pin(source="key")
            return True
        if action_id == "pin.topmost":
            self.set_always_on_top(not self.always_on_top)
            return True
        if action_id == "pin.mark_bar":
            self.set_markup_bar_visible(not self.is_markup_bar_visible())
            return True
        if action_id == "pin.thumbnail":
            if not self.is_lock_prohibited(PinLockType.DISABLE_MOVE):
                self.set_thumbnail_mode(not self.thumbnail_mode)
            return True
        if action_id == "pin.title":
            self.start_title_edit()
            return True
        if action_id == "pin.hide_marks":
            self.set_hide_annotations(not self.hide_annotations)
            return True
        if action_id == "pin.text_selection":
            self.set_text_selectable(not self.is_text_selectable())
            return True
        if action_id == "pin.select_all_text":
            self.select_all_ocr_text()
            return True
        if action_id == "marks.undo":
            self.undo_pin_annotation()
            return True
        if action_id == "marks.redo":
            self.redo_pin_annotation()
            return True
        if action_id == "marks.clear":
            self.clear_pin_annotations()
            return True
        if action_id.startswith("pin.move_") and not self.is_lock_prohibited(PinLockType.DISABLE_MOVE):
            delta = {"left": (-1, 0), "right": (1, 0), "up": (0, -1), "down": (0, 1)}.get(
                action_id[len("pin.move_"):]
            )
            if delta is not None:
                if self.thumbnail_mode:
                    self._thumb_moved = True
                self.move(self.x() + delta[0], self.y() + delta[1])
                return True
        return False

    def keyPressEvent(self, event):
        from core.builtin_shortcuts import BUILTIN_BY_ID, match_builtin_shortcut
        from core.shortcut_policies import normalize_builtin_key_event, portable_shortcut_from_event

        mix_keypad = bool(getattr(self.preferences, "shortcuts_mix_keypad", True))
        key, mods, blocked_keypad = normalize_builtin_key_event(
            event.key(),
            event.modifiers(),
            mix_keypad=mix_keypad,
        )
        if blocked_keypad:
            super().keyPressEvent(event)
            return
        if key == Qt.Key.Key_Escape:
            if self._mark_text_editor is not None:
                self.commit_mark_text_editor()
                return
            if self._mark_drawing:
                self._cancel_mark_drawing()
                self.update()
                return
            if self.is_markup_bar_visible():
                if self.active_mark_tool is not None:
                    self.set_active_mark_tool(None)
                else:
                    self.set_markup_bar_visible(False)
                return
            self.request_close(source="key")
            return
        if (
            self.is_markup_bar_visible()
            and self._mark_text_editor is None
            and (mods & Qt.KeyboardModifier.ShiftModifier)
            and not (mods & (Qt.KeyboardModifier.ControlModifier | Qt.KeyboardModifier.AltModifier))
        ):
            shift_symbol_map = {
                Qt.Key.Key_1: 1,
                Qt.Key.Key_Exclam: 1,
                Qt.Key.Key_2: 2,
                Qt.Key.Key_At: 2,
                Qt.Key.Key_3: 3,
                Qt.Key.Key_NumberSign: 3,
                Qt.Key.Key_4: 4,
                Qt.Key.Key_Dollar: 4,
                Qt.Key.Key_5: 5,
                Qt.Key.Key_Percent: 5,
                Qt.Key.Key_6: 6,
                Qt.Key.Key_AsciiCircum: 6,
                Qt.Key.Key_7: 7,
                Qt.Key.Key_Ampersand: 7,
                Qt.Key.Key_8: 8,
                Qt.Key.Key_Asterisk: 8,
                Qt.Key.Key_9: 9,
                Qt.Key.Key_ParenLeft: 9,
            }
            if key == Qt.Key.Key_J:
                self.set_mark_style(replace(self.mark_style, text_mode="watermark"))
                self.set_active_mark_tool("text")
                return
            if key == Qt.Key.Key_S:
                self.set_mark_style(replace(self.mark_style, mosaic_draw_mode="auto"))
                self.set_active_mark_tool("mosaic")
                return
            digit = shift_symbol_map.get(key)
            if digit in SHIFT_DIGIT_BINDINGS:
                slot, submode = SHIFT_DIGIT_BINDINGS[digit]
                if slot == "text":
                    self.set_mark_style(replace(self.mark_style, text_mode="text"))
                elif slot == "mosaic" and self.mark_style.mosaic_draw_mode == "auto":
                    self.set_mark_style(replace(self.mark_style, mosaic_draw_mode="rect"))
                elif submode is not None:
                    if slot == "arrow":
                        self.set_mark_style(replace(self.mark_style, arrow_mode=submode))
                    elif slot == "pencil":
                        self.set_mark_style(replace(self.mark_style, pencil_mode=submode))
                self.set_active_mark_tool(slot)
                return
        if (
            self.is_markup_bar_visible()
            and self._mark_text_editor is None
            and not mods
            and key in (Qt.Key.Key_Delete, Qt.Key.Key_Backspace)
        ):
            if self.delete_focused_pin_annotation():
                event.accept()
                return
        raw_overrides = str(getattr(self.preferences, "builtin_shortcut_overrides", ""))
        if raw_overrides.strip() and self._mark_text_editor is None:
            matched_id = match_builtin_shortcut("pin", event.key(), event.modifiers(), self.preferences)
            if self._dispatch_pin_builtin_shortcut(matched_id):
                event.accept()
                return
            if matched_id is None:
                portable = portable_shortcut_from_event(event.key(), event.modifiers(), mix_keypad=mix_keypad)
                if portable and any(
                    item.default == portable and "pin" in item.windows
                    for item in BUILTIN_BY_ID.values()
                ):
                    event.accept()
                    return
        if (
            not self.is_lock_prohibited(PinLockType.DISABLE_MOVE)
            and not mods
            and key in (Qt.Key.Key_Left, Qt.Key.Key_Right, Qt.Key.Key_Up, Qt.Key.Key_Down)
        ):
            dx, dy = {
                Qt.Key.Key_Left: (-1, 0),
                Qt.Key.Key_Right: (1, 0),
                Qt.Key.Key_Up: (0, -1),
                Qt.Key.Key_Down: (0, 1),
            }[key]
            if self.thumbnail_mode:
                self._thumb_moved = True
            self.move(self.x() + dx, self.y() + dy)
        elif mods & Qt.KeyboardModifier.ControlModifier:
            if key == Qt.Key.Key_Z:
                self.undo_pin_annotation()
            elif key == Qt.Key.Key_Y:
                self.redo_pin_annotation()
            elif key == Qt.Key.Key_C:
                if not self.copy_selected_text():
                    self.copy_image()
            elif key == Qt.Key.Key_V:
                self.replace_from_clipboard()
            elif key == Qt.Key.Key_S:
                self.save_requested.emit(self.export_image())
            elif key == Qt.Key.Key_T:
                self.set_click_through(not self.click_through)
            elif key == Qt.Key.Key_L:
                self.set_locked(not self.locked)
        else:
            super().keyPressEvent(event)

    def play_attention_shake(self) -> bool:
        """Play 200ms x 2 loop position micro-shake when repeating pin (0x1400beab0)."""
        if self._closed or self._attention_shake_anim is not None:
            return False
        origin = QPoint(self.pos())
        anim = QPropertyAnimation(self, b"pos", self)
        anim.setDuration(REPEAT_SHAKE_DURATION_MS)
        anim.setLoopCount(REPEAT_SHAKE_LOOPS)
        for step, dx, dy in REPEAT_SHAKE_KEYFRAMES:
            anim.setKeyValueAt(step, QPoint(origin.x() + dx, origin.y() + dy))
        anim.setEndValue(origin)

        def _cleanup():
            if self._attention_shake_anim is anim:
                self._attention_shake_anim = None
            anim.deleteLater()

        anim.finished.connect(_cleanup)
        self._attention_shake_anim = anim
        self.attention_shake_count += 1
        anim.start()
        return True

    def showEvent(self, event):
        super().showEvent(event)
        if self._shadow_frame is None:
            self._shadow_frame = 0
            self._shadow_timer.start()
        apply_window_topmost(
            self,
            self.always_on_top,
            activate=False,
            native_executor=self._native_topmost_executor,
        )
        self._sync_taskbar_icon()
        self._sync_penetration_bar()
        self._sync_title_bar()
        self._sync_markup_bar()

    def closeEvent(self, event):
        self._shadow_timer.stop()
        if self._attention_shake_anim is not None:
            anim = self._attention_shake_anim
            self._attention_shake_anim = None
            anim.stop()
            anim.deleteLater()
        if self.penetration_bar is not None:
            self.penetration_bar.hide()
            self.penetration_bar.close()
            self.penetration_bar.deleteLater()
            self.penetration_bar = None
        self._destroy_title_bar()
        self._destroy_markup_bar()
        self.multi_select_manager.remove_pin(self)
        if self.lock_tip_toast is not None:
            self.lock_tip_toast.hide()
            self.lock_tip_toast.close()
            self.lock_tip_toast.deleteLater()
            self.lock_tip_toast = None
        if self.confirm_dialog is not None:
            dlg = self.confirm_dialog
            self.confirm_dialog = None
            dlg.close()
            dlg.deleteLater()
        if self.taskbar_prompt_dialog is not None:
            prompt = self.taskbar_prompt_dialog
            self.taskbar_prompt_dialog = None
            prompt.close()
            prompt.deleteLater()
        if self._ocr_runner is not None:
            runner = self._ocr_runner
            self._ocr_runner = None
            runner.shutdown()
        if self.window_roi_session is not None:
            w_sess = self.window_roi_session
            self.window_roi_session = None
            w_sess.stop()
        if not self._closed:
            self._closed = True
            self.closed.emit(self)
        event.accept()
