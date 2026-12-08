from dataclasses import is_dataclass, replace
import math
import time

from PySide6.QtCore import QObject, QPoint, QPointF, QRectF, QTimer, Qt, Signal
from PySide6.QtGui import QColor, QFontMetricsF, QImage, QPainter, QPainterPath, QPen, QPixmap, QTextCursor, QTransform
from PySide6.QtWidgets import (
    QApplication,
    QCheckBox,
    QDialog,
    QFrame,
    QGraphicsDropShadowEffect,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QPlainTextEdit,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

from core.annotations import (
    COLOR_TOOL_SLOTS,
    DEFAULT_MARK_TOOLBAR_BUTTONS,
    MAX_TEXT_FONT_SIZE,
    MIN_TEXT_FONT_SIZE,
    PENCIL_SHIFT_DEGREE_STEPS,
    SHIFT_DIGIT_BINDINGS,
    STROKE_WIDTHS,
    TOOL_SLOTS,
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
    clamp_point_to_selection,
    compute_arrow_mid_control_point,
    compute_dragged_corner_radius,
    compute_rect_corner_control_points,
    cursor_for_secondary_handle,
    delete_annotation_at_index,
    erase_items_at,
    hit_test_annotation,
    hit_test_secondary_edit_handle,
    load_global_serial_index,
    load_mark_state,
    paint_annotation_items,
    paint_arrow_curve_handle,
    paint_eraser_rect_handles,
    paint_focused_annotation_handles,
    paint_geometry_corner_handles,
    parse_mark_toolbar_buttons,
    render_annotations_on_image,
    save_global_serial_index,
    save_mark_state,
    snap_point_to_angle_step,
    sync_style_from_annotation,
)
from core.capture import compose_selection
from core.capture_detection import UIDetectionMode, apply_detection_padding
from core.capture_guides import (
    AuxiliaryItem,
    can_toggle_auxiliary,
    initial_show_auxiliary,
    should_enable_magnifier,
)
from core.geometry import PixelRect
from core.magnifier import (
    MagnifierContent,
    MagnifierOptions,
    can_use_relative_coordinates,
    format_color_value,
    magnifier_coordinate,
    magnifier_dimensions,
    magnifier_position,
    next_color_format,
)
from core.measurements import MeasurementOptions, measurement_text
from core.polygon_capture import (
    CLOSE_FIRST_VERTEX_RADIUS_PX,
    build_rounded_polygon_path,
    clip_image_to_local_path,
    finalize_polygon_selection,
    world_polygon_path_from_local,
)
from core.presets import PresetStore
from core.qrcode_detector import (
    DetectedQRCode,
    QRCodeDetectMode,
    detect_qrcodes_in_image,
    initial_qrcode_layer_enabled,
    paint_qrcode_overlay_item,
    qrcode_card_rect,
    qrcode_marker_rect,
)
from core.selection import (
    drag_rect,
    handle_at,
    move_rect,
    nudge_rect,
    outside_expand_target,
    resize_rect,
    stays_in_hover_preselection,
    wheel_resize_rect,
)
from core.shortcut_policies import normalize_builtin_key_event, portable_shortcut_from_event
from core.builtin_shortcuts import BUILTIN_BY_ID, match_builtin_shortcut
from core.shortcut_tips import shortcut_tip_rows
from core.toolbar_layout import toolbar_position
from core.auto_mosaic import (
    AutoMosaicCandidate,
    AutoMosaicState,
    detect_auto_mosaic_candidates,
    hit_test_auto_mosaic_candidate,
    initial_masked_rects,
    load_auto_mosaic_state,
    paint_auto_mosaic_guides,
    save_auto_mosaic_state,
    toggle_auto_mosaic_candidate,
)
from core.watermark import (
    MAX_WATERMARK_FONT_SIZE,
    MIN_WATERMARK_FONT_SIZE,
    WatermarkState,
    load_watermark_state,
    save_watermark_state,
)
from core.global_mouse import is_mouse_button_currently_pressed
from core.windows import cursor_position, left_button_down, qt_screen_for_mapping
from ui.capture_guides import paint_capture_guides
from ui.capture_toolbar import CaptureToolbar
from ui.capture_selection_frame import paint_selection_frame
from ui.capture_hover_transition import HoverTransition
from ui.information_options import InformationOptionsPanel
from ui.magnifier import MagnifierWidget
from ui.selection_info import SELECTION_BLUE, SelectionEditor, _card_dialog_stylesheet
from ui.shortcut_tips import ShortcutTipsWidget
from ui.theme import label_font
from ui.watermark_dialog import WatermarkInputDialog

_SHIFTED_SYMBOL_DIGITS = {
    Qt.Key.Key_ParenRight: 0,
    Qt.Key.Key_Exclam: 1,
    Qt.Key.Key_At: 2,
    Qt.Key.Key_NumberSign: 3,
    Qt.Key.Key_Dollar: 4,
    Qt.Key.Key_Percent: 5,
    Qt.Key.Key_AsciiCircum: 6,
    Qt.Key.Key_Ampersand: 7,
    Qt.Key.Key_Asterisk: 8,
    Qt.Key.Key_ParenLeft: 9,
}


def _shift_digit_from_event(event) -> int | None:
    modifiers = event.modifiers()
    if modifiers & (Qt.KeyboardModifier.ControlModifier | Qt.KeyboardModifier.AltModifier):
        return None
    key = event.key()
    if key in _SHIFTED_SYMBOL_DIGITS:
        return _SHIFTED_SYMBOL_DIGITS[key]
    if (modifiers & Qt.KeyboardModifier.ShiftModifier) and Qt.Key.Key_0 <= key <= Qt.Key.Key_9:
        return int(key) - int(Qt.Key.Key_0)
    return None


def _snap_line_end(start: tuple[int, int], end: tuple[int, int], selection: PixelRect) -> tuple[int, int]:
    dx = end[0] - start[0]
    dy = end[1] - start[1]
    dist = math.hypot(dx, dy)
    if dist < 1.0:
        return end
    angle = round(math.atan2(dy, dx) / (math.pi / 4.0)) * (math.pi / 4.0)
    snapped = (round(start[0] + math.cos(angle) * dist), round(start[1] + math.sin(angle) * dist))
    return clamp_point_to_selection(snapped, selection)


class _InlineAnnotationEditor(QPlainTextEdit):
    def __init__(self, session: "CaptureSession", parent: "ScreenOverlay") -> None:
        super().__init__(parent)
        self.session = session
        self.setObjectName("inlineAnnotationEditor")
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

    def apply_style(self, style: AnnotationStyle, dpr_scale: float) -> None:
        logical_px = max(8, round(style.font_size * dpr_scale))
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
            f"QPlainTextEdit#inlineAnnotationEditor {{"
            f' font-family: "{safe_fam}";'
            f" font-size: {logical_px}px;"
            f" font-weight: {weight_css};"
            f" font-style: {italic_css};"
            f" background: {bg_css};"
            f" color: {style.color};"
            f" border: 1px dashed {SELECTION_BLUE};"
            f" border-radius: 4px;"
            f" padding: 2px 5px;"
            f" selection-background-color: rgba(51, 136, 255, 96);"
            f"}}"
        )
        self.setFont(font)
        self.document().setDefaultFont(font)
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
        parent = self.parentWidget()
        max_w = max(80, (parent.width() - self.x() - 8) if parent is not None else 420)
        max_h = max(36, (parent.height() - self.y() - 8) if parent is not None else 320)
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
                self.session.commit_text_editor()
            event.accept()
            return
        if key == Qt.Key.Key_Escape:
            self.session.cancel_text_editor()
            event.accept()
            return
        super().keyPressEvent(event)


class CloseConfirmDialog(QDialog):
    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(
            parent,
            Qt.WindowType.Dialog | Qt.WindowType.FramelessWindowHint | Qt.WindowType.WindowStaysOnTopHint,
        )
        self.setObjectName("closeConfirmDialog")
        self.setWindowTitle("关闭确认")
        self.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        self.setFixedWidth(320)
        self.setStyleSheet(_card_dialog_stylesheet("closeConfirmDialog"))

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

        self.message_label = QLabel("确认退出截图吗？")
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


class CaptureSession(QObject):
    completed = Signal(object, object, str)
    cancelled = Signal()
    failed = Signal(str)
    measurement_options_changed = Signal(object)
    magnifier_options_changed = Signal(object)
    confirm_close_changed = Signal(bool)
    function_buttons_changed = Signal(str)
    qrcode_copied = Signal(str)

    def __init__(self, app, frames, maximum_pixels, detector=None, measurement_options=None, magnifier_options=None,
                 last_selection=None, preset_store=None, auto_commit_action: str | None = None, preferences=None,
                 history_areas: tuple[PixelRect, ...] | list[PixelRect] | None = None,
                 screenshot_history=None, initial_polygon_mode: bool = False,
                 show_capture_mask: bool = True):
        super().__init__(app)
        from utils.settings import Settings
        self.preferences=preferences or Settings()
        self.frames = list(frames)
        self._live_frames = list(frames)
        self.screenshot_history = screenshot_history
        self.history_screenshot_cursor = 0
        self.maximum_pixels = maximum_pixels
        self.auto_commit_action = auto_commit_action
        self.show_capture_mask: bool = bool(show_capture_mask)
        self._active_drag_button: Qt.MouseButton = Qt.MouseButton.LeftButton
        self._external_drag_release = False
        self.cursor = cursor_position()
        self.start = None
        self.last_drag_point = None
        self.selection = None
        self.polygon_mode: bool = bool(initial_polygon_mode)
        self.polygon_points: list[tuple[int, int]] = []
        self._polygon_corner_radius: float = float(
            getattr(self.preferences, "capture_polygon_corner_radius", 5)
        )
        self.selection_clip_path: QPainterPath | None = None
        self.locked_aspect_ratio = None
        self.shift_down = False
        self.alt_down = False
        self.space_down = False
        self._space_panned = False
        area_limit = int(getattr(self.preferences, "capture_history_areas_limit", 100))
        if area_limit <= 0:
            self.history_areas: tuple[PixelRect, ...] = ()
            self.last_selection = None
        else:
            if history_areas is not None:
                self.history_areas = tuple(history_areas)[-area_limit:]
            elif last_selection is not None:
                self.history_areas = (last_selection,)
            else:
                self.history_areas = ()
            self.last_selection = last_selection if last_selection is not None else (
                self.history_areas[-1] if self.history_areas else None
            )
        self.history_area_cursor = 0
        self.preset_store = preset_store or PresetStore()
        self.detector = detector if self.preferences.element_detection > UIDetectionMode.NONE else None
        self.hover = None
        self._hover_raw_rect: PixelRect | None = None
        self.click_candidate = None
        self._hover_click_pending = False
        self._frozen_selection_visual = None
        self.drag_operation = "new"
        self.original_selection = None
        self._toolbar_hidden_reasons = set()
        self.measurement_editor = None
        self.close_confirm_dialog: CloseConfirmDialog | None = None
        self.watermark_dialog: WatermarkInputDialog | None = None
        self.function_buttons_dialog = None
        self._confirm_close_cooldown_until = 0.0
        self.measurement_options = measurement_options or MeasurementOptions()
        self.magnifier_options = magnifier_options or MagnifierOptions()
        self.show_auxiliary = initial_show_auxiliary(self.preferences.capture_auxiliary_timing)
        self._alt_ignore_until = 0.0
        self._shift_tap_armed = False
        self.manual_toolbar_owner = None
        mark_state = load_mark_state()
        self._shared_mark_color: str = str(mark_state["shared_color"])
        self._tool_mark_colors: dict[str, str] = dict(mark_state["tool_colors"])  # type: ignore[arg-type]
        self._last_screenshot_tool: str | None = (
            mark_state["last_screenshot_tool"] if isinstance(mark_state["last_screenshot_tool"], str) else None
        )
        self._initial_tool_restored: bool = False
        self._auto_watermark_applied: bool = False
        self.watermark_state: WatermarkState = load_watermark_state()
        self.auto_mosaic_state: AutoMosaicState = load_auto_mosaic_state()
        self.auto_mosaic_ocr_detector = None
        self._auto_mosaic_cache: tuple[object, tuple[AutoMosaicCandidate, ...]] | None = None
        self._auto_mosaic_initialized_key: object | None = None
        self._hovered_auto_mosaic_index: int | None = None
        self._quick_mark_hover_rect: PixelRect | None = None
        self.annotations = AnnotationStack()
        subtool_kwargs: dict[str, object] = {
            "eraser_rect_round_radius": float(mark_state.get("eraser_rect_round_radius", 0.0) or 0.0)
        }
        raw_txt_style = mark_state.get("text_style")
        if isinstance(raw_txt_style, dict):
            subtool_kwargs.update(raw_txt_style)
        if bool(getattr(self.preferences, "mark_remember_toolbar_selection", False)):
            raw_sub = mark_state.get("subtool_selections")
            if isinstance(raw_sub, dict):
                subtool_kwargs.update(raw_sub)
        self.annotation_style = AnnotationStyle(color=self._shared_mark_color, **subtool_kwargs).normalized()
        self.active_tool: str | None = None
        self.annotation_dragging = False
        self._annotation_start: tuple[int, int] | None = None
        self._annotation_points: list[tuple[int, int]] = []
        self._stroke_line_mode_active: bool = False
        self._stroke_line_anchor: tuple[int, int] | None = None
        self._stroke_committed_prefix: list[tuple[int, int]] = []
        self._polyline_points: list[tuple[int, int]] = []
        self._serial_drag_state: tuple[tuple[object, ...], SerialAnnotation] | None = None
        self._focused_item_index: int | None = None
        self._secondary_drag_state: tuple[int, str, tuple[int, int], object, tuple[object, ...]] | None = None
        self._syncing_style_from_focus: bool = False
        self._focused_geometry_index: int | None = None
        self._corner_drag_state: tuple[int, GeometryAnnotation | SpotlightAnnotation, tuple[object, ...]] | None = None
        self._corner_drag_preview_items: tuple[object, ...] | None = None
        self._last_focused_rect_hovered: bool = False
        self._focused_arrow_index: int | None = None
        self._hovered_arrow_index: int | None = None
        self._arrow_curve_drag_state: tuple[int, LineAnnotation, tuple[object, ...]] | None = None
        self._editing_arrow_comment_index: int | None = None
        self._editing_text_index: int | None = None
        self._unblurred_new_index: int | None = None
        self._focused_eraser_index: int | None = None
        self._eraser_edit_state: tuple[int, str, tuple[int, int], PixelRect, tuple[object, ...]] | None = None
        self._annotation_preview = None
        self._eraser_working_items = None
        self.text_editor: _InlineAnnotationEditor | None = None
        self._text_editor_owner = None
        self._text_editor_pos: tuple[int, int] | None = None
        self._text_grabber = None
        self._clean_selection_cache: tuple[object, QImage] | None = None
        self._mosaic_cache: dict[tuple[object, str, int], QImage] = {}
        self.qrcode_layer_enabled: bool = initial_qrcode_layer_enabled(
            int(getattr(self.preferences, "capture_qrcode_detect", 2))
        )
        self._qrcode_cache: tuple[object, tuple[DetectedQRCode, ...]] | None = None
        self.detected_qrcodes: tuple[DetectedQRCode, ...] = ()
        self._hovered_qrcode_index: int | None = None
        self.bounds = PixelRect.union(frame.mapping.physical for frame in frames)
        self.dragging = False
        self.active = True
        self.windows = [ScreenOverlay(self, frame) for frame in frames]
        self.hover_transition=HoverTransition(self)
        self.hover_transition.changed.connect(self.repaint_hover)
        self.timer = QTimer(self)
        self.timer.setInterval(16)
        self.timer.timeout.connect(self.tick)
        if detector:
            detector.changed.connect(self.detection_changed)

    @property
    def modal_open(self) -> bool:
        return bool(
            self.measurement_editor or self.close_confirm_dialog
            or self.watermark_dialog or self.function_buttons_dialog
        )

    def effective_aspect_ratio(self):
        return 1.0 if self.shift_down else self.locked_aspect_ratio

    def sync_modifiers(self, modifiers):
        self.shift_down = bool(modifiers & Qt.KeyboardModifier.ShiftModifier)
        self.alt_down = bool(modifiers & Qt.KeyboardModifier.AltModifier)

    def reset_modifiers(self):
        self.shift_down = False
        self.alt_down = False
        self.space_down = False

    def set_modifier(self, name, pressed):
        attr = {"shift": "shift_down", "alt": "alt_down", "space": "space_down"}.get(name)
        if attr is None:
            return
        pressed = bool(pressed)
        if getattr(self, attr) == pressed:
            return
        setattr(self, attr, pressed)
        if name == "space" and pressed and self.dragging:
            self._space_panned = True
            self.click_candidate = None
        if self.active and self.dragging:
            self.update_drag(self.cursor)
            for window in self.windows:
                window.place_magnifier()
                window.update()
        elif self.active and self.annotation_dragging:
            self.update_annotation(self.cursor)

    def show(self):
        for window in self.windows:
            window.show()
            window.raise_()
            window.place_magnifier()
        active = next((window for window in self.windows
                       if window.frame.mapping.physical.contains(self.cursor)), self.windows[0])
        active.activateWindow()
        active.setFocus()
        active.grabKeyboard()
        if self.detector:
            self.detector.mode = int(self.preferences.element_detection)
            self.detector.begin_session(exclude=[int(window.winId()) for window in self.windows])
            if self.polygon_mode:
                self.detector.pause()
            else:
                self.detector.request(self.cursor)
        if "ALT" in self.preferences.capture_hotkey.upper():
            self._alt_ignore_until = time.monotonic() + 0.3
        self.timer.start()

    def refresh_magnifiers(self):
        for window in self.windows:
            window.place_magnifier()

    def auxiliary_mouse_line_visible(self) -> bool:
        return bool(
            self.active
            and self.show_auxiliary
            and (self.preferences.capture_auxiliary_lines & AuxiliaryItem.MOUSE_LINE)
        )

    def set_show_auxiliary(self, visible: bool) -> bool:
        visible = bool(visible)
        if not self.active or self.show_auxiliary == visible:
            return False
        self.show_auxiliary = visible
        for window in self.windows:
            window.place_magnifier()
            window.update()
        return True

    def toggle_auxiliary(self) -> bool:
        if not self.active or self.modal_open or self.text_editor is not None:
            return False
        if not can_toggle_auxiliary(self.preferences.capture_auxiliary_timing):
            return False
        return self.set_show_auxiliary(not self.show_auxiliary)

    def sync_toolbars(self, reposition=False):
        for window in self.windows:
            window.toolbar.sync_watermark_state(self.watermark_state)
            window.toolbar.sync_auto_mosaic_state(self.auto_mosaic_state)
            window.toolbar.sync_annotation_state(
                self.active_tool,
                self.annotation_style,
                self.annotations.can_undo,
            )
        if reposition:
            self.show_selection_tools()
        else:
            for window in self.windows:
                window.update()

    def _same_color_for_all(self) -> bool:
        return bool(getattr(self.preferences, "mark_same_color_for_all", True))

    def _limit_annotation_to_selection(self) -> bool:
        return bool(getattr(self.preferences, "mark_limit_to_selection", True))

    def _annotation_canvas_rect(self) -> PixelRect | None:
        if self.selection is None:
            return None
        return self.selection if self._limit_annotation_to_selection() else self.bounds

    def _sync_color_for_tool(self, slot: str | None) -> None:
        if slot not in COLOR_TOOL_SLOTS:
            return
        if self._same_color_for_all():
            target_color = self._shared_mark_color
        elif slot == "text" and self.annotation_style.text_mode == "watermark":
            target_color = self.watermark_state.color
        else:
            target_color = self._tool_mark_colors.get(slot, self.annotation_style.color)
        if target_color.casefold() != self.annotation_style.color.casefold():
            self.annotation_style = replace(self.annotation_style, color=target_color).normalized()

    def _effective_watermark_color(self) -> str:
        return self._shared_mark_color if self._same_color_for_all() else self.watermark_state.color

    def _build_watermark_annotation(self, created_at_ms: int | None = None) -> WatermarkAnnotation:
        ts = int(created_at_ms) if created_at_ms is not None and int(created_at_ms) > 0 else int(time.time() * 1000)
        return WatermarkAnnotation(
            text=self.watermark_state.text,
            color=self._effective_watermark_color(),
            font_family=self.watermark_state.font_family,
            font_size=self.watermark_state.font_size,
            opacity=self.watermark_state.opacity,
            angle=self.watermark_state.angle,
            gap=self.watermark_state.gap,
            position=self.watermark_state.position,
            outline=self.watermark_state.outline,
            created_at_ms=ts,
        )

    def _sync_canvas_watermark(self, *, ensure_present: bool = False) -> bool:
        items = list(self.annotations.items)
        wm_indices = [idx for idx, it in enumerate(items) if isinstance(it, WatermarkAnnotation)]
        if not self.watermark_state.text.strip():
            if wm_indices:
                remaining = [it for it in items if not isinstance(it, WatermarkAnnotation)]
                return self.annotations.commit_snapshot(remaining)
            return False
        if wm_indices:
            first_idx = wm_indices[0]
            prev_wm = items[first_idx]
            assert isinstance(prev_wm, WatermarkAnnotation)
            updated_wm = self._build_watermark_annotation(created_at_ms=prev_wm.created_at_ms)
            rebuilt = [
                updated_wm if idx == first_idx else it
                for idx, it in enumerate(items)
                if idx == first_idx or not isinstance(it, WatermarkAnnotation)
            ]
            return self.annotations.commit_snapshot(rebuilt)
        if ensure_present:
            return self.annotations.add(self._build_watermark_annotation())
        return False

    def _maybe_apply_auto_watermark_on_selection_ready(self) -> None:
        if self._auto_watermark_applied or self.selection is None:
            return
        self._auto_watermark_applied = True
        if not bool(getattr(self.preferences, "watermark_auto_add_screenshot", False)):
            return
        self.watermark_state = load_watermark_state()
        if self.watermark_state.text.strip():
            self._sync_canvas_watermark(ensure_present=True)

    def set_watermark_state(self, state: WatermarkState) -> None:
        if not self.active:
            return
        self.watermark_state = save_watermark_state(state)
        is_wm_active = self.active_tool == "text" and self.annotation_style.text_mode == "watermark"
        self._sync_canvas_watermark(ensure_present=is_wm_active and bool(self.watermark_state.text.strip()))
        self.sync_toolbars(reposition=False)
        self.refresh_magnifiers()

    def set_watermark_text(self, text: str) -> None:
        self.set_watermark_state(replace(self.watermark_state, text=str(text)))

    def is_auto_mosaic_active(self) -> bool:
        return self.active_tool == "mosaic" and self.annotation_style.mosaic_draw_mode == "auto"

    def current_auto_mosaic_masked_rects(self) -> tuple[PixelRect, ...]:
        for it in self.annotations.items:
            if isinstance(it, AutoMosaicAnnotation):
                return it.rects
        return ()

    def _sync_canvas_auto_mosaic(self, rects: tuple[PixelRect, ...] | list[PixelRect] | None = None) -> bool:
        items = list(self.annotations.items)
        am_indices = [idx for idx, it in enumerate(items) if isinstance(it, AutoMosaicAnnotation)]
        target_rects = tuple(rects) if rects is not None else self.current_auto_mosaic_masked_rects()
        if not target_rects:
            if am_indices:
                remaining = [it for it in items if not isinstance(it, AutoMosaicAnnotation)]
                return self.annotations.commit_snapshot(remaining)
            return False
        updated_am = AutoMosaicAnnotation(
            mode=self.auto_mosaic_state.mode,
            strength=self.auto_mosaic_state.active_strength,
            rects=target_rects,
        )
        if am_indices:
            first_idx = am_indices[0]
            rebuilt = [
                updated_am if idx == first_idx else it
                for idx, it in enumerate(items)
                if idx == first_idx or not isinstance(it, AutoMosaicAnnotation)
            ]
            return self.annotations.commit_snapshot(rebuilt)
        return self.annotations.add(updated_am)

    def ensure_auto_mosaic_ready(self) -> tuple[AutoMosaicCandidate, ...]:
        if self.selection is None:
            return ()
        key = (self.selection, self.history_screenshot_cursor)
        if self._auto_mosaic_cache is not None and self._auto_mosaic_cache[0] == key:
            cands = self._auto_mosaic_cache[1]
        else:
            clean = self._clean_selection_image()
            if clean is None or clean.isNull():
                return ()
            cands = detect_auto_mosaic_candidates(
                clean,
                self.selection,
                ocr_detector=self.auto_mosaic_ocr_detector,
            )
            self._auto_mosaic_cache = (key, cands)
            self._hovered_auto_mosaic_index = None
        if self._auto_mosaic_initialized_key != key:
            self._auto_mosaic_initialized_key = key
            has_existing = any(isinstance(it, AutoMosaicAnnotation) for it in self.annotations.items)
            if not has_existing:
                init_rects = initial_masked_rects(
                    cands,
                    auto_process_privacy=bool(getattr(self.preferences, "auto_process_privacy_mosaic", True)),
                )
                if init_rects:
                    self._sync_canvas_auto_mosaic(init_rects)
        return cands

    def set_auto_mosaic_state(self, state: AutoMosaicState) -> None:
        if not self.active:
            return
        self.auto_mosaic_state = save_auto_mosaic_state(state)
        self._sync_canvas_auto_mosaic(None)
        self.sync_toolbars(reposition=False)
        self.refresh_magnifiers()

    def toggle_auto_mosaic_at(self, point: tuple[int, int]) -> bool:
        cands = self.ensure_auto_mosaic_ready()
        hit_idx = hit_test_auto_mosaic_candidate(cands, point)
        if hit_idx is None:
            return False
        new_rects = toggle_auto_mosaic_candidate(
            cands,
            self.current_auto_mosaic_masked_rects(),
            hit_idx,
            sync_enabled=self.auto_mosaic_state.sync_enabled,
        )
        self._blur_current_new_annotation()
        self._sync_canvas_auto_mosaic(new_rects)
        self.sync_toolbars(reposition=False)
        self.refresh_magnifiers()
        return True

    def has_active_annotation_guides(self) -> bool:
        return (
            self.is_auto_mosaic_active()
            or self._annotation_preview is not None
            or bool(self._polyline_points)
            or self.focused_annotation() is not None
            or self.focused_rect_annotation() is not None
            or self.focused_arrow_annotation() is not None
            or self.focused_eraser_annotation() is not None
        )

    def open_watermark_dialog(self, owner: "ScreenOverlay | None" = None) -> None:
        if not self.active or self.modal_open:
            return
        if self.text_editor is not None:
            self.commit_text_editor()
        self._shift_tap_armed = False
        self.reset_modifiers()
        for window in self.windows:
            window.information_options.hide()
        target = owner if owner in self.windows else (
            self.information_owner(self.selection) if self.selection is not None else None
        )
        if target is None and self.windows:
            target = self.windows[0]
        dlg = WatermarkInputDialog(self.watermark_state.text, target)
        self.watermark_dialog = dlg
        self.refresh_magnifiers()
        for window in self.windows:
            window.update()
        grabber = QWidget.keyboardGrabber()
        if grabber in self.windows:
            grabber.releaseKeyboard()

        def finished(result: int) -> None:
            if self.watermark_dialog is not dlg:
                return
            new_text = dlg.watermark_text()
            self.watermark_dialog = None
            if not self.active:
                return
            if result == QDialog.DialogCode.Accepted:
                self.set_watermark_text(new_text)
            self.show_selection_tools()
            if target is not None and target in self.windows:
                target.activateWindow()
                target.setFocus()
            if grabber in self.windows:
                grabber.grabKeyboard()
            for window in self.windows:
                window.update()

        dlg.finished.connect(finished)
        dlg.adjustSize()
        if target is not None:
            center = target.geometry().center()
            dlg.move(center.x() - dlg.width() // 2, center.y() - dlg.height() // 2)
        dlg.open()
        dlg.editor.setFocus()

    def raw_mark_toolbar_buttons(self) -> str:
        return str(getattr(self.preferences, "mark_toolbar_buttons", DEFAULT_MARK_TOOLBAR_BUTTONS))

    def visible_mark_slots(self) -> tuple[str, ...]:
        return parse_mark_toolbar_buttons(self.raw_mark_toolbar_buttons())

    def _secondary_editing_mode(self) -> int:
        return int(getattr(self.preferences, "mark_secondary_editing", 1))

    def can_secondary_edit_at_index(self, index: int) -> bool:
        items = self.annotations.items
        if index < 0 or index >= len(items):
            return False
        return can_secondary_edit_annotation(
            self._secondary_editing_mode(),
            items[index],
            is_current_unblurred=(index == self._unblurred_new_index),
        )

    def _set_focused_item_index(self, index: int | None, *, sync_style: bool = False) -> None:
        items = self.annotations.items
        if index is None or index < 0 or index >= len(items) or not self.can_secondary_edit_at_index(index):
            self._focused_item_index = None
            self._focused_geometry_index = None
            self._focused_arrow_index = None
            return
        item = items[index]
        self._focused_item_index = index
        self._focused_geometry_index = (
            index if isinstance(item, (GeometryAnnotation, SpotlightAnnotation)) and item.shape == "rect" else None
        )
        self._focused_arrow_index = (
            index if isinstance(item, LineAnnotation) and item.mode == "arrow" else None
        )
        if sync_style:
            _slot, synced = sync_style_from_annotation(self.annotation_style, item)
            self._syncing_style_from_focus = True
            try:
                self.annotation_style = synced
            finally:
                self._syncing_style_from_focus = False

    def _blur_current_new_annotation(self) -> None:
        if self._unblurred_new_index is None:
            return
        self._unblurred_new_index = None
        if self._focused_item_index is not None and not self.can_secondary_edit_at_index(self._focused_item_index):
            self._focused_item_index = None
        if self._focused_geometry_index is not None and not self.can_secondary_edit_at_index(self._focused_geometry_index):
            self._focused_geometry_index = None
        if self._focused_arrow_index is not None and not self.can_secondary_edit_at_index(self._focused_arrow_index):
            self._focused_arrow_index = None
        if self._hovered_arrow_index is not None and not self.can_secondary_edit_at_index(self._hovered_arrow_index):
            self._hovered_arrow_index = None

    def _record_newly_created_annotation(self, index: int) -> None:
        if self._secondary_editing_mode() == 2:
            self._unblurred_new_index = None
            self._focused_item_index = None
            self._focused_geometry_index = None
            self._focused_arrow_index = None
            self._hovered_arrow_index = None
            self._focused_eraser_index = None
        else:
            self._unblurred_new_index = index

    def _maybe_restore_last_tool_on_selection_ready(self) -> None:
        self._maybe_apply_auto_watermark_on_selection_ready()
        if self._initial_tool_restored or self.selection is None:
            return
        self._initial_tool_restored = True
        if self.auto_commit_action or self.active_tool is not None:
            return
        if not bool(getattr(self.preferences, "mark_remember_last_tool_screenshot", False)):
            return
        allowed_slots = self.visible_mark_slots()
        if self._last_screenshot_tool in allowed_slots:
            self.active_tool = self._last_screenshot_tool
            self._sync_color_for_tool(self.active_tool)
            raw_slots = self.raw_mark_toolbar_buttons()
            for window in self.windows:
                window.toolbar.set_visible_tool_slots(raw_slots)
                window.toolbar.sync_annotation_state(
                    self.active_tool,
                    self.annotation_style,
                    self.annotations.can_undo,
                )

    def set_active_tool(self, tool: str | None):
        if not self.active or self.modal_open:
            return
        allowed_slots = self.visible_mark_slots()
        normalized = tool if tool in allowed_slots else None
        if self.text_editor is not None and normalized != "text":
            self.commit_text_editor()
        if self.active_tool == normalized:
            return
        if self.annotation_dragging:
            if self._polyline_points:
                self.finish_polyline()
            else:
                self.cancel_annotation_drag()
        self._blur_current_new_annotation()
        self._set_focused_item_index(None)
        self._focused_eraser_index = None
        self.active_tool = normalized
        self._sync_color_for_tool(normalized)
        is_watermark = normalized == "text" and self.annotation_style.text_mode == "watermark"
        is_auto_mosaic = normalized == "mosaic" and self.annotation_style.mosaic_draw_mode == "auto"
        if is_watermark:
            self._sync_canvas_watermark(ensure_present=bool(self.watermark_state.text.strip()))
        elif is_auto_mosaic:
            self.ensure_auto_mosaic_ready()
        else:
            self._hovered_auto_mosaic_index = None
            self._last_screenshot_tool = normalized
            save_mark_state(last_screenshot_tool=normalized)
        self.sync_toolbars(reposition=True)

    def set_mark_toolbar_buttons(self, raw: str) -> None:
        if is_dataclass(self.preferences) and hasattr(self.preferences, "mark_toolbar_buttons"):
            self.preferences = replace(self.preferences, mark_toolbar_buttons=raw)
        allowed = self.visible_mark_slots()
        if self.active_tool is not None and self.active_tool not in allowed:
            self.set_active_tool(None)
        raw_slots = self.raw_mark_toolbar_buttons()
        for window in self.windows:
            window.toolbar.set_visible_tool_slots(raw_slots)
        if self.active:
            self.show_selection_tools()

    def function_buttons_config(self) -> tuple[str, bool]:
        from core.capture_function_buttons import DEFAULT_CAPTURE_FUNCTION_BUTTONS

        raw = str(getattr(self.preferences, "capture_function_buttons", DEFAULT_CAPTURE_FUNCTION_BUTTONS))
        display_sec = bool(getattr(self.preferences, "capture_display_secondary_buttons", True))
        return raw, display_sec

    def open_function_buttons_editor(self, owner: "ScreenOverlay", action: str) -> None:
        if not self.active or self.modal_open or owner not in self.windows:
            return
        from ui.function_buttons_dialog import FunctionButtonsEditorDialog

        if self.text_editor is not None:
            self.commit_text_editor()
        self._shift_tap_armed = False
        self.reset_modifiers()
        raw, _ = self.function_buttons_config()
        editor = FunctionButtonsEditorDialog(
            raw, owner, effect=self.preferences.glass_effect,
            theme_color=self.preferences.theme_color, confirm_changes=True,
        )
        editor.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        initial_value = editor.value()
        self.function_buttons_dialog = editor
        owner.toolbar.close_secondary_bar()
        self.set_toolbar_hidden("function-buttons-editor", True)
        grabber = QWidget.keyboardGrabber()
        if grabber in self.windows:
            grabber.releaseKeyboard()

        def finished(result: int) -> None:
            if self.function_buttons_dialog is not editor:
                return
            self.function_buttons_dialog = None
            if not self.active:
                return
            if result == QDialog.DialogCode.Accepted:
                updated = editor.value()
                if updated != initial_value:
                    self.set_function_toolbar_buttons(updated)
                    self.function_buttons_changed.emit(updated)
            self.set_toolbar_hidden("function-buttons-editor", False)
            owner.activateWindow()
            owner.setFocus()
            if grabber in self.windows:
                grabber.grabKeyboard()

        editor.finished.connect(finished)
        screen = owner.screen()
        if screen is not None:
            center = screen.availableGeometry().center()
            editor.move(center.x() - editor.width() // 2, center.y() - editor.height() // 2)
        editor.open()
        editor.focus_action(action)

    def set_function_toolbar_buttons(
        self,
        raw: str | None = None,
        *,
        display_secondary: bool | None = None,
    ) -> None:
        updates = {}
        if raw is not None and hasattr(self.preferences, "capture_function_buttons"):
            updates["capture_function_buttons"] = str(raw)
        if display_secondary is not None and hasattr(self.preferences, "capture_display_secondary_buttons"):
            updates["capture_display_secondary_buttons"] = bool(display_secondary)
        if updates and is_dataclass(self.preferences):
            self.preferences = replace(self.preferences, **updates)
        cfg_raw, cfg_sec = self.function_buttons_config()
        for window in self.windows:
            window.toolbar.set_function_buttons_config(cfg_raw, display_secondary=cfg_sec)
        if self.active:
            self.show_selection_tools()

    def _persist_subtool_selections_if_enabled(self, style: AnnotationStyle) -> None:
        if not bool(getattr(self.preferences, "mark_remember_toolbar_selection", False)):
            return
        save_mark_state(
            eraser_rect_round_radius=style.eraser_rect_round_radius,
            subtool_selections={
                "geometry_shape": style.geometry_shape,
                "geometry_filled": style.geometry_filled,
                "pencil_mode": style.pencil_mode,
                "arrow_mode": style.arrow_mode,
                "mosaic_mode": style.mosaic_mode,
                "mosaic_draw_mode": style.mosaic_draw_mode,
                "eraser_mode": style.eraser_mode,
                "eraser_rect_round_radius": style.eraser_rect_round_radius,
                "spotlight_mode": style.spotlight_mode,
                "spotlight_shape": style.spotlight_shape,
                "spotlight_magnification": style.spotlight_magnification,
                "spotlight_shadow": style.spotlight_shadow,
                "spotlight_erase_mark": style.spotlight_erase_mark,
                "spotlight_round_radius": style.spotlight_round_radius,
            },
        )

    def set_annotation_style(self, style: AnnotationStyle):
        if not self.active:
            return
        prev = self.annotation_style
        normalized = style.normalized()
        if normalized == prev:
            return
        if self._polyline_points and normalized.arrow_mode != "polyline":
            self.finish_polyline()
        self.annotation_style = normalized
        if normalized.text_mode != prev.text_mode and self.active_tool == "text":
            if self.text_editor is not None and normalized.text_mode != "text":
                self.commit_text_editor()
            self._sync_color_for_tool("text")
            normalized = self.annotation_style
            if normalized.text_mode == "watermark":
                self._sync_canvas_watermark(ensure_present=bool(self.watermark_state.text.strip()))
            else:
                self._last_screenshot_tool = "text"
                save_mark_state(last_screenshot_tool="text")
        elif normalized.mosaic_draw_mode != prev.mosaic_draw_mode and self.active_tool == "mosaic":
            if normalized.mosaic_draw_mode == "auto":
                self.ensure_auto_mosaic_ready()
            else:
                self._hovered_auto_mosaic_index = None
                self._last_screenshot_tool = "mosaic"
                save_mark_state(last_screenshot_tool="mosaic")
        elif normalized.color.casefold() != prev.color.casefold():
            if self._same_color_for_all() or self.active_tool not in COLOR_TOOL_SLOTS:
                self._shared_mark_color = normalized.color
                save_mark_state(shared_color=normalized.color)
            elif self.active_tool == "text" and normalized.text_mode == "watermark":
                self.watermark_state = save_watermark_state(self.watermark_state, color=normalized.color)
            else:
                self._tool_mark_colors[self.active_tool] = normalized.color
                save_mark_state(tool_colors=self._tool_mark_colors)
            self._sync_canvas_watermark(ensure_present=False)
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
        if (
            normalized.geometry_shape != prev.geometry_shape
            or normalized.geometry_filled != prev.geometry_filled
            or normalized.pencil_mode != prev.pencil_mode
            or normalized.arrow_mode != prev.arrow_mode
            or normalized.mosaic_mode != prev.mosaic_mode
            or normalized.mosaic_draw_mode != prev.mosaic_draw_mode
            or normalized.eraser_mode != prev.eraser_mode
            or normalized.spotlight_mode != prev.spotlight_mode
            or normalized.spotlight_shape != prev.spotlight_shape
            or normalized.spotlight_magnification != prev.spotlight_magnification
            or normalized.spotlight_shadow != prev.spotlight_shadow
            or normalized.spotlight_erase_mark != prev.spotlight_erase_mark
            or normalized.spotlight_round_radius != prev.spotlight_round_radius
        ):
            self._persist_subtool_selections_if_enabled(normalized)
        if self.text_editor is not None and self._text_editor_owner is not None:
            mapping = self._text_editor_owner.frame.mapping
            scale = mapping.logical.height / mapping.physical.height
            self.text_editor.apply_style(normalized, scale)
        if not self._syncing_style_from_focus:
            self._sync_focused_geometry_index()
            f_idx = self._focused_item_index
            if (
                f_idx is not None
                and 0 <= f_idx < len(self.annotations.items)
                and not (self.active_tool == "text" and normalized.text_mode == "watermark")
                and not (self.active_tool == "mosaic" and normalized.mosaic_draw_mode == "auto")
            ):
                f_item = self.annotations.items[f_idx]
                max_pw = int(getattr(self.preferences, "max_pencil_width", 50))
                updated_item = apply_style_to_annotation(f_item, prev, normalized, max_pencil_width=max_pw)
                if updated_item != f_item:
                    updated_items = list(self.annotations.items)
                    updated_items[f_idx] = updated_item
                    self.annotations.commit_snapshot(updated_items)
                    self._set_focused_item_index(f_idx, sync_style=False)
                    self.refresh_magnifiers()
                    for window in self.windows:
                        window.update()
        self.sync_toolbars(reposition=True)

    def trigger_tool_shortcut(self, digit: int) -> bool:
        if not self.active or self.selection is None or self.dragging or self.modal_open:
            return False
        binding = SHIFT_DIGIT_BINDINGS.get(digit)
        if binding is None:
            return False
        slot, submode = binding
        if slot not in self.visible_mark_slots():
            return False
        if self.text_editor is not None and slot != "text":
            self.commit_text_editor()
        if self.active_tool != slot:
            self._blur_current_new_annotation()
            self._set_focused_item_index(None)
        style = self.annotation_style
        if slot == "arrow" and submode in ("arrow", "line"):
            style = replace(style, arrow_mode=submode)
        elif slot == "pencil" and submode in ("pencil", "marker"):
            style = replace(style, pencil_mode=submode)
        elif slot == "text":
            style = replace(style, text_mode="text")
        elif slot == "mosaic" and style.mosaic_draw_mode == "auto":
            style = replace(style, mosaic_draw_mode="rect")
        if style != self.annotation_style:
            self.annotation_style = style.normalized()
            self._persist_subtool_selections_if_enabled(self.annotation_style)
        self.active_tool = slot
        self._sync_color_for_tool(slot)
        self._last_screenshot_tool = slot
        save_mark_state(last_screenshot_tool=slot)
        self.sync_toolbars(reposition=True)
        return True

    def trigger_watermark_shortcut(self) -> bool:
        """Activate `Watermark` tool via `Shift+J` (`0x1401949d0` `0x4a`, excluded from `EditTypeName` per `0x1401d0c20`)."""
        if not self.active or self.selection is None or self.dragging or self.modal_open:
            return False
        if "text" not in self.visible_mark_slots():
            return False
        if self.text_editor is not None:
            self.commit_text_editor()
        if self.active_tool != "text":
            self._blur_current_new_annotation()
            self._set_focused_item_index(None)
        self.annotation_style = replace(self.annotation_style, text_mode="watermark").normalized()
        self.active_tool = "text"
        self._sync_color_for_tool("text")
        self._sync_canvas_watermark(ensure_present=bool(self.watermark_state.text.strip()))
        self.sync_toolbars(reposition=True)
        return True

    def trigger_auto_mosaic_shortcut(self) -> bool:
        """Activate `AutoMosaic` tool via `Shift+S` (`0x1401949d0` `0x53`)."""
        if not self.active or self.selection is None or self.dragging or self.modal_open:
            return False
        if "mosaic" not in self.visible_mark_slots():
            return False
        if self.text_editor is not None:
            self.commit_text_editor()
        if self.active_tool != "mosaic":
            self._blur_current_new_annotation()
            self._set_focused_item_index(None)
        self.annotation_style = replace(self.annotation_style, mosaic_draw_mode="auto").normalized()
        self.active_tool = "mosaic"
        self._hovered_auto_mosaic_index = None
        self.ensure_auto_mosaic_ready()
        self.sync_toolbars(reposition=True)
        self.refresh_magnifiers()
        return True

    def _sync_focused_geometry_index(self) -> None:
        items = self.annotations.items
        if self._unblurred_new_index is not None and (
            self._unblurred_new_index < 0 or self._unblurred_new_index >= len(items)
        ):
            self._unblurred_new_index = None
        f_idx = self._focused_item_index
        if f_idx is None or f_idx < 0 or f_idx >= len(items) or not self.can_secondary_edit_at_index(f_idx):
            self._focused_item_index = None
        idx = self._focused_geometry_index
        if idx is None or idx < 0 or idx >= len(items) or not self.can_secondary_edit_at_index(idx):
            self._focused_geometry_index = None
        else:
            item = items[idx]
            if not isinstance(item, (GeometryAnnotation, SpotlightAnnotation)) or item.shape != "rect":
                self._focused_geometry_index = None

        a_idx = self._focused_arrow_index
        if a_idx is None or a_idx < 0 or a_idx >= len(items) or not self.can_secondary_edit_at_index(a_idx):
            self._focused_arrow_index = None
        else:
            a_item = items[a_idx]
            if not isinstance(a_item, LineAnnotation) or a_item.mode != "arrow":
                self._focused_arrow_index = None

        e_idx = self._focused_eraser_index
        if e_idx is None or e_idx < 0 or e_idx >= len(items) or self._secondary_editing_mode() == 2:
            self._focused_eraser_index = None
        elif not isinstance(items[e_idx], EraserRectAnnotation):
            self._focused_eraser_index = None

    def focused_arrow_annotation(self) -> LineAnnotation | None:
        self._sync_focused_geometry_index()
        idx = self._focused_arrow_index
        if idx is None:
            return None
        source = self._corner_drag_preview_items if self._corner_drag_preview_items is not None else self.annotations.items
        if idx < 0 or idx >= len(source):
            return None
        item = source[idx]
        return item if isinstance(item, LineAnnotation) and item.mode == "arrow" else None

    def focused_eraser_annotation(self) -> EraserRectAnnotation | None:
        self._sync_focused_geometry_index()
        if not bool(getattr(self.preferences, "eraser_re_editing", False)):
            return None
        idx = self._focused_eraser_index
        if idx is None:
            return None
        source = self._corner_drag_preview_items if self._corner_drag_preview_items is not None else self.annotations.items
        if idx < 0 or idx >= len(source):
            return None
        item = source[idx]
        return item if isinstance(item, EraserRectAnnotation) else None

    def hovered_arrow_index_at(self, point: tuple[int, int]) -> int | None:
        items = self.annotations.items
        for idx in range(len(items) - 1, -1, -1):
            if not self.can_secondary_edit_at_index(idx):
                continue
            cand = items[idx]
            if isinstance(cand, LineAnnotation) and cand.mode == "arrow" and hit_test_annotation(cand, point, radius=8.0):
                return idx
        return None

    def hit_arrow_curve_control_point(self, point: tuple[int, int], *, for_drag: bool = False) -> int | None:
        if bool(getattr(self.preferences, "arrow_disable_curve_control_point", False)):
            return None
        drawing = for_drag and self.active_tool is not None and not self.alt_down
        if drawing and self.active_tool != "arrow":
            return None
        items = self.annotations.items
        candidates: list[int] = []
        if self._focused_arrow_index is not None and self.can_secondary_edit_at_index(self._focused_arrow_index):
            candidates.append(self._focused_arrow_index)
        for idx in range(len(items) - 1, -1, -1):
            if (
                idx not in candidates
                and self.can_secondary_edit_at_index(idx)
                and isinstance(items[idx], LineAnnotation)
                and items[idx].mode == "arrow"
            ):
                candidates.append(idx)
        for idx in candidates:
            if 0 <= idx < len(items):
                item = items[idx]
                if isinstance(item, LineAnnotation) and item.mode == "arrow":
                    if drawing and point in (item.start, item.end):
                        continue
                    is_active = (idx == self._focused_arrow_index) or (idx == self._hovered_arrow_index) or hit_test_annotation(item, point, radius=10.0)
                    if is_active:
                        mx, my = compute_arrow_mid_control_point(item)
                        if math.hypot(point[0] - mx, point[1] - my) <= 8.0:
                            return idx
        return None

    def reset_arrow_curve_at(self, point: tuple[int, int]) -> bool:
        """Right-clicking an arrow's MidCtrlPoint removes curvature (REA 0x1401650f0 MVar3 == 2)."""
        idx = self.hit_arrow_curve_control_point(point)
        if idx is None or idx < 0 or idx >= len(self.annotations.items):
            return False
        item = self.annotations.items[idx]
        if not isinstance(item, LineAnnotation) or item.mode != "arrow" or item.mid_control_point is None:
            return False
        updated = list(self.annotations.items)
        updated[idx] = replace(item, mid_control_point=None)
        self.annotations.commit_snapshot(updated)
        self._focused_arrow_index = idx
        self.sync_toolbars(reposition=False)
        for window in self.windows:
            window.place_magnifier()
            window.update()
        return True

    def edit_arrow_comment_at(self, point: tuple[int, int], owner: "ScreenOverlay | None" = None) -> bool:
        """Double-clicking a finished arrow opens inline comment editor unless disabled (REA 0x140188840)."""
        if bool(getattr(self.preferences, "arrow_disable_double_click_comment", False)):
            return False
        items = self.annotations.items
        for idx in range(len(items) - 1, -1, -1):
            if not self.can_secondary_edit_at_index(idx):
                continue
            cand = items[idx]
            if isinstance(cand, LineAnnotation) and cand.mode == "arrow" and hit_test_annotation(cand, point, radius=8.0):
                self._focused_arrow_index = idx
                self._editing_arrow_comment_index = idx
                self.open_text_editor(cand.start, owner=owner, initial_text=cand.comment)
                return True
        return False

    def edit_text_annotation_at(self, point: tuple[int, int], owner: "ScreenOverlay | None" = None) -> bool:
        """Re-open inline editor for an existing `TextAnnotation` when permitted by `MarkSecondaryEditing` (`0x1401caee0`)."""
        items = self.annotations.items
        for idx in range(len(items) - 1, -1, -1):
            cand = items[idx]
            if not isinstance(cand, TextAnnotation):
                continue
            if not hit_test_annotation(cand, point, radius=4.0):
                continue
            if not self.can_secondary_edit_at_index(idx):
                return False
            self._editing_text_index = idx
            self._set_focused_item_index(idx, sync_style=True)
            self.open_text_editor(cand.pos, owner=owner, initial_text=cand.text)
            return True
        return False

    def hit_eraser_re_edit(self, point: tuple[int, int]) -> tuple[int, str] | None:
        """Hit-test secondary editing handles/body for rectangular eraser when `eraserReEditing` is True (REA 0x14017eea0)."""
        if not bool(getattr(self.preferences, "eraser_re_editing", False)) or self._secondary_editing_mode() == 2:
            return None
        items = self.annotations.items
        if self._focused_eraser_index is not None and 0 <= self._focused_eraser_index < len(items):
            f_item = items[self._focused_eraser_index]
            if isinstance(f_item, EraserRectAnnotation):
                r = f_item.rect
                pts = compute_rect_corner_control_points(
                    r, f_item.corner_radius, dragging=False, min_offset=12.0
                )
                if any(math.hypot(point[0] - cx, point[1] - cy) <= 9.0 for cx, cy in pts):
                    return (self._focused_eraser_index, "corner")
                for key, (cx, cy) in (
                    ("nw", (r.x, r.y)),
                    ("ne", (r.x + r.width, r.y)),
                    ("se", (r.x + r.width, r.y + r.height)),
                    ("sw", (r.x, r.y + r.height)),
                ):
                    if math.hypot(point[0] - cx, point[1] - cy) <= 9.0:
                        return (self._focused_eraser_index, key)
                if r.contains(point):
                    return (self._focused_eraser_index, "move")
        if self.active_tool == "eraser" and self.annotation_style.eraser_mode == "rect":
            for idx in range(len(items) - 1, -1, -1):
                cand = items[idx]
                if isinstance(cand, EraserRectAnnotation) and cand.rect.contains(point):
                    return (idx, "move")
        return None

    def focused_annotation(self):
        self._sync_focused_geometry_index()
        idx = self._focused_item_index
        if idx is None:
            return None
        source = self._corner_drag_preview_items if self._corner_drag_preview_items is not None else self.annotations.items
        if idx < 0 or idx >= len(source):
            return None
        return source[idx]

    def hit_secondary_edit_target(self, point: tuple[int, int]) -> tuple[int, str] | None:
        """Hit-test 8-way resize handles, line/serial vertices, or body move on editable annotations."""
        if not self.active or self.selection is None or self.modal_open or self._polyline_points:
            return None
        if self.active_tool == "eraser" or self.is_auto_mosaic_active():
            return None
        # In drawing mode, searching old items is an explicit Alt gesture.
        if self.active_tool in ("arrow", "geometry", "mosaic", "pencil", "spotlight") and not self.alt_down:
            return None
        if self.active_tool == "text" and self.annotation_style.text_mode == "watermark":
            return None
        self._sync_focused_geometry_index()
        items = self.annotations.items
        f_idx = self._focused_item_index
        if f_idx is not None and 0 <= f_idx < len(items) and self.can_secondary_edit_at_index(f_idx):
            f_item = items[f_idx]
            if not (self.active_tool == "text" and isinstance(f_item, TextAnnotation)):
                handle = hit_test_secondary_edit_handle(f_item, point, include_handles=True, radius=8.0)
                if handle is not None:
                    return (f_idx, handle)
        for idx in range(len(items) - 1, -1, -1):
            if idx == f_idx or not self.can_secondary_edit_at_index(idx):
                continue
            cand = items[idx]
            if self.active_tool == "text" and isinstance(cand, TextAnnotation):
                continue
            if self.active_tool is not None and isinstance(cand, (SpotlightAnnotation, MosaicAnnotation)) and getattr(cand, "rect", None) is not None:
                same_tool = (
                    (self.active_tool == "spotlight" and isinstance(cand, SpotlightAnnotation))
                    or (self.active_tool == "mosaic" and isinstance(cand, MosaicAnnotation))
                )
                if not same_tool:
                    r = cand.rect
                    outer = QRectF(r.x, r.y, r.width, r.height).adjusted(-6.0, -6.0, 6.0, 6.0)
                    inner = QRectF(r.x, r.y, r.width, r.height).adjusted(8.0, 8.0, -8.0, -8.0)
                    pt_f = QPointF(point[0], point[1])
                    if not (
                        outer.contains(pt_f)
                        and (inner.width() <= 0 or inner.height() <= 0 or not inner.contains(pt_f))
                    ):
                        continue
                    return (idx, "move")
            handle = hit_test_secondary_edit_handle(cand, point, include_handles=False, radius=6.0)
            if handle is not None:
                return (idx, handle)
        return None

    def delete_focused_annotation(self) -> bool:
        """Delete currently focused annotation via Delete/Backspace (`0x14017d520` / `serial_auto_update_on_delete`)."""
        if not self.active or self.modal_open or self.text_editor is not None or self.annotation_dragging:
            return False
        self._sync_focused_geometry_index()
        target_idx = self._focused_item_index
        if target_idx is None and bool(getattr(self.preferences, "eraser_re_editing", False)):
            target_idx = self._focused_eraser_index
        if target_idx is None or target_idx < 0 or target_idx >= len(self.annotations.items):
            return False
        if isinstance(self.annotations.items[target_idx], EraserRectAnnotation):
            if self._secondary_editing_mode() == 2:
                return False
        elif not self.can_secondary_edit_at_index(target_idx):
            return False
        auto_upd = bool(getattr(self.preferences, "serial_auto_update_on_delete", True))
        remaining = delete_annotation_at_index(
            self.annotations.items,
            target_idx,
            auto_update_serial=auto_upd,
        )
        if not self.annotations.commit_snapshot(remaining):
            return False
        self._unblurred_new_index = None
        self._set_focused_item_index(None)
        self._focused_eraser_index = None
        self.sync_toolbars(reposition=False)
        self.refresh_magnifiers()
        for window in self.windows:
            window.update()
        return True

    def focused_rect_annotation(self) -> GeometryAnnotation | SpotlightAnnotation | None:
        self._sync_focused_geometry_index()
        idx = self._focused_geometry_index
        if idx is None:
            return None
        source = self._corner_drag_preview_items if self._corner_drag_preview_items is not None else self.annotations.items
        if idx < 0 or idx >= len(source):
            return None
        item = source[idx]
        return item if isinstance(item, (GeometryAnnotation, SpotlightAnnotation)) and item.shape == "rect" else None

    def is_focused_geometry_hovered(self, point: tuple[int, int] | None = None) -> bool:
        if self._corner_drag_state is not None:
            return True
        item = self.focused_rect_annotation()
        if item is None:
            return False
        pt = point if point is not None else self.cursor
        if pt is None:
            return False
        box = QRectF(item.rect.x, item.rect.y, item.rect.width, item.rect.height).adjusted(-10.0, -10.0, 10.0, 10.0)
        return box.contains(QPointF(pt[0], pt[1]))

    def hit_focused_corner_control_point(self, point: tuple[int, int]) -> bool:
        if int(getattr(self.preferences, "geometry_control_point_display", 2)) == 0:
            return False
        if self.active_tool not in (None, "geometry", "spotlight") and not self.alt_down:
            return False
        item = self.focused_rect_annotation()
        if item is None:
            return False
        pts = compute_rect_corner_control_points(item.rect, item.corner_radius, dragging=False)
        return any(math.hypot(point[0] - cx, point[1] - cy) <= 10.0 for cx, cy in pts)

    def visible_annotation_items(self):
        if self._corner_drag_preview_items is not None:
            return self._corner_drag_preview_items
        base = self._eraser_working_items if self._eraser_working_items is not None else self.annotations.items
        if (
            self.text_editor is not None
            and self._editing_text_index is not None
            and 0 <= self._editing_text_index < len(base)
        ):
            base = base[: self._editing_text_index] + base[self._editing_text_index + 1 :]
        if self._annotation_preview is not None:
            return base + (self._annotation_preview,)
        return base

    def _clean_selection_image(self) -> QImage | None:
        if self.selection is None:
            return None
        cache_key = (self.selection, self.history_screenshot_cursor)
        if self._clean_selection_cache is not None and self._clean_selection_cache[0] == cache_key:
            return self._clean_selection_cache[1]
        try:
            clean = compose_selection(self.frames, self.selection, self.maximum_pixels)
        except Exception:
            return None
        self._clean_selection_cache = (cache_key, clean)
        return clean

    def _refresh_qrcode_detection(self) -> None:
        mode = int(getattr(self.preferences, "capture_qrcode_detect", 2))
        if (
            mode == int(QRCodeDetectMode.DISABLE)
            or self.selection is None
            or self.dragging
            or self.annotation_dragging
            or (mode == int(QRCodeDetectMode.MANUAL) and not self.qrcode_layer_enabled)
        ):
            if mode == int(QRCodeDetectMode.DISABLE) or self.selection is None:
                self.detected_qrcodes = ()
                self._hovered_qrcode_index = None
            return
        cache_key = (self.selection, self.history_screenshot_cursor)
        if self._qrcode_cache is not None and self._qrcode_cache[0] == cache_key:
            self.detected_qrcodes = self._qrcode_cache[1]
            return
        clean = self._clean_selection_image()
        if clean is None or clean.isNull():
            self.detected_qrcodes = ()
            return
        found = detect_qrcodes_in_image(clean, origin_x=self.selection.x, origin_y=self.selection.y)
        self._qrcode_cache = (cache_key, found)
        self.detected_qrcodes = found
        if self._hovered_qrcode_index is not None and self._hovered_qrcode_index >= len(found):
            self._hovered_qrcode_index = None

    def qrcode_toolbar_state(self) -> tuple[bool, bool]:
        mode = int(getattr(self.preferences, "capture_qrcode_detect", 2))
        if mode == int(QRCodeDetectMode.DISABLE) or self.selection is None:
            return (False, False)
        if mode == int(QRCodeDetectMode.MANUAL):
            return (True, bool(self.qrcode_layer_enabled))
        return (bool(self.detected_qrcodes), bool(self.qrcode_layer_enabled))

    def toggle_qrcode_layer(self) -> bool:
        mode = int(getattr(self.preferences, "capture_qrcode_detect", 2))
        if not self.active or mode == int(QRCodeDetectMode.DISABLE) or self.selection is None:
            return False
        self.qrcode_layer_enabled = not self.qrcode_layer_enabled
        if not self.qrcode_layer_enabled:
            self._hovered_qrcode_index = None
        else:
            self._refresh_qrcode_detection()
        self.show_selection_tools()
        return self.qrcode_layer_enabled

    def copy_qrcode_at(self, index: int) -> bool:
        if not self.active or not self.qrcode_layer_enabled:
            return False
        if index < 0 or index >= len(self.detected_qrcodes):
            return False
        text = self.detected_qrcodes[index].text
        if not text:
            return False
        app = self.parent()
        if app is not None and hasattr(app, "clipboard"):
            app.clipboard().setText(text)
        self.qrcode_copied.emit(text)
        return True

    def mosaic_source_for_selection(self, mode: str, strength: int) -> QImage | None:
        if self.selection is None:
            return None
        key = ((self.selection, self.history_screenshot_cursor), mode, int(strength))
        cached = self._mosaic_cache.get(key)
        if cached is not None:
            return cached
        clean = self._clean_selection_image()
        if clean is None:
            return None
        built = build_mosaic_source(clean, mode, strength)
        if len(self._mosaic_cache) >= 8:
            self._mosaic_cache.clear()
        self._mosaic_cache[key] = built
        return built

    def open_text_editor(
        self,
        point: tuple[int, int],
        owner: "ScreenOverlay | None" = None,
        *,
        initial_text: str = "",
    ):
        if not self.active or self.selection is None or self.modal_open:
            return
        if self.text_editor is not None:
            self.commit_text_editor()
            return
        canvas = self._annotation_canvas_rect() or self.selection
        clamped = clamp_point_to_selection(point, canvas)
        target_owner = owner or next(
            (w for w in self.windows if w.frame.mapping.physical.contains(clamped)),
            self.windows[0],
        )
        mapping = target_owner.frame.mapping
        lx, ly = mapping.physical_to_local(*clamped)
        scale = mapping.logical.height / mapping.physical.height
        editor = _InlineAnnotationEditor(self, target_owner)
        editor.apply_style(self.annotation_style, scale)
        if initial_text:
            editor.setText(initial_text)
            editor.selectAll()
        x = max(4, min(round(lx), max(4, target_owner.width() - editor.width() - 4)))
        y = max(4, min(round(ly), max(4, target_owner.height() - editor.height() - 4)))
        editor.move(x, y)
        grabber = QWidget.keyboardGrabber()
        self._text_grabber = grabber if grabber in self.windows else target_owner
        if grabber in self.windows:
            grabber.releaseKeyboard()
        self.text_editor = editor
        self._text_editor_owner = target_owner
        self._text_editor_pos = clamped
        editor.show()
        editor.raise_()
        target_owner.activateWindow()
        editor.setFocus()
        self.refresh_magnifiers()
        for window in self.windows:
            window.update()

    def _close_text_editor_widget(self):
        editor = self.text_editor
        owner = self._text_editor_owner
        grabber = self._text_grabber
        self.text_editor = None
        self._text_editor_owner = None
        self._text_editor_pos = None
        self._text_grabber = None
        if editor is not None:
            editor.hide()
            editor.deleteLater()
        if self.active and owner in self.windows:
            owner.activateWindow()
            owner.setFocus()
            target_grabber = grabber if grabber in self.windows else owner
            target_grabber.grabKeyboard()

    def commit_text_editor(self) -> bool:
        if self.text_editor is None:
            return False
        text = self.text_editor.text()
        pos = self._text_editor_pos
        arrow_idx = self._editing_arrow_comment_index
        text_idx = self._editing_text_index
        self._editing_arrow_comment_index = None
        self._editing_text_index = None
        self._close_text_editor_widget()
        added = False
        if arrow_idx is not None and 0 <= arrow_idx < len(self.annotations.items):
            target_item = self.annotations.items[arrow_idx]
            if isinstance(target_item, LineAnnotation) and target_item.mode == "arrow":
                updated = list(self.annotations.items)
                updated[arrow_idx] = replace(target_item, comment=text.strip())
                added = self.annotations.commit_snapshot(updated)
        elif text_idx is not None and 0 <= text_idx < len(self.annotations.items):
            target_text = self.annotations.items[text_idx]
            if isinstance(target_text, TextAnnotation):
                updated = list(self.annotations.items)
                if text.strip():
                    wrap_mode = int(getattr(self.preferences, "text_auto_line_wrap", 4))
                    canvas = self._annotation_canvas_rect() or self.selection
                    anchor = target_text.pos
                    max_w = max(16, canvas.right - anchor[0] - 4) if (wrap_mode in (3, 4) and canvas is not None) else 0
                    updated[text_idx] = replace(
                        target_text,
                        text=text,
                        color=self.annotation_style.color,
                        font_size=self.annotation_style.font_size,
                        wrap_mode=wrap_mode,
                        max_width=max_w,
                        font_family=self.annotation_style.text_font_family,
                        bold=self.annotation_style.text_bold,
                        italic=self.annotation_style.text_italic,
                        outline=self.annotation_style.text_outline,
                        outline_color=self.annotation_style.text_outline_color,
                        background=self.annotation_style.text_background,
                        background_color=self.annotation_style.text_background_color,
                    )
                    added = self.annotations.commit_snapshot(updated)
                    self._set_focused_item_index(text_idx, sync_style=False)
                else:
                    del updated[text_idx]
                    added = self.annotations.commit_snapshot(updated)
                    self._set_focused_item_index(None)
                self._sync_focused_geometry_index()
        elif pos is not None and text.strip():
            self._blur_current_new_annotation()
            wrap_mode = int(getattr(self.preferences, "text_auto_line_wrap", 4))
            canvas = self._annotation_canvas_rect() or self.selection
            max_w = max(16, canvas.right - pos[0] - 4) if (wrap_mode in (3, 4) and canvas is not None) else 0
            added = self.annotations.add(
                TextAnnotation(
                    pos=pos,
                    text=text,
                    color=self.annotation_style.color,
                    font_size=self.annotation_style.font_size,
                    wrap_mode=wrap_mode,
                    max_width=max_w,
                    font_family=self.annotation_style.text_font_family,
                    bold=self.annotation_style.text_bold,
                    italic=self.annotation_style.text_italic,
                    outline=self.annotation_style.text_outline,
                    outline_color=self.annotation_style.text_outline_color,
                    background=self.annotation_style.text_background,
                    background_color=self.annotation_style.text_background_color,
                )
            )
            if added:
                last_idx = len(self.annotations.items) - 1
                self._record_newly_created_annotation(last_idx)
                if self._secondary_editing_mode() != 2:
                    self._set_focused_item_index(last_idx, sync_style=False)
        self.sync_toolbars(reposition=False)
        self.refresh_magnifiers()
        return added

    def cancel_text_editor(self) -> None:
        if self.text_editor is None:
            return
        self._editing_arrow_comment_index = None
        self._editing_text_index = None
        self._close_text_editor_widget()
        self.refresh_magnifiers()
        for window in self.windows:
            window.update()

    def _build_preview_item(self, current_point: tuple[int, int]):
        canvas = self._annotation_canvas_rect()
        if canvas is None or self._annotation_start is None:
            return None
        start = self._annotation_start
        style = self.annotation_style
        if self.active_tool == "geometry":
            rect = drag_rect(
                start,
                current_point,
                canvas,
                aspect_ratio=1.0 if self.shift_down else None,
                symmetric=self.alt_down,
            )
            return GeometryAnnotation(
                shape=style.geometry_shape,
                rect=rect,
                color=style.color,
                stroke_width=style.stroke_width,
                filled=style.geometry_filled,
            )
        if self.active_tool == "arrow":
            join_st = int(getattr(self.preferences, "broken_line_join_style", 1))
            cap_st = int(getattr(self.preferences, "broken_line_cap_style", 1))
            if style.arrow_mode == "polyline":
                anchor = self._polyline_points[-1] if self._polyline_points else start
                end = _snap_line_end(anchor, current_point, canvas) if self.shift_down else current_point
                pts = tuple(self._polyline_points)
                if not pts or pts[-1] != end:
                    pts = pts + (end,)
                return LineAnnotation(
                    mode="polyline",
                    start=pts[0],
                    end=pts[-1],
                    color=style.color,
                    stroke_width=style.stroke_width,
                    points=pts,
                    join_style=join_st,
                    cap_style=cap_st,
                )
            end = _snap_line_end(start, current_point, canvas) if self.shift_down else current_point
            return LineAnnotation(
                mode=style.arrow_mode,
                start=start,
                end=end,
                color=style.color,
                stroke_width=style.stroke_width,
                join_style=join_st,
                cap_style=cap_st,
            )
        if self.active_tool == "pencil":
            max_pw = int(getattr(self.preferences, "max_pencil_width", 50))
            width = style.effective_pencil_width(max_pw)
            smooth = (
                bool(getattr(self.preferences, "pencil_smooth_handwriting", True))
                and style.pencil_mode == "pencil"
            )
            return StrokeAnnotation(
                mode=style.pencil_mode,
                points=tuple(self._annotation_points),
                color=style.color,
                stroke_width=width,
                smooth=smooth,
            )
        if self.active_tool == "mosaic":
            if style.mosaic_draw_mode in ("rect", "ellipse"):
                rect = drag_rect(
                    start,
                    current_point,
                    canvas,
                    aspect_ratio=1.0 if self.shift_down else None,
                    symmetric=self.alt_down,
                )
                return MosaicAnnotation(
                    mode=style.mosaic_mode,
                    points=(),
                    brush_width=style.mosaic_brush_width,
                    strength=style.mosaic_strength,
                    shape=style.mosaic_draw_mode,
                    rect=rect,
                )
            return MosaicAnnotation(
                mode=style.mosaic_mode,
                points=tuple(self._annotation_points),
                brush_width=style.mosaic_brush_width,
                strength=style.mosaic_strength,
                shape="brush",
                rect=None,
            )
        if self.active_tool == "eraser" and style.eraser_mode == "rect":
            rect = drag_rect(
                start,
                current_point,
                canvas,
                aspect_ratio=1.0 if self.shift_down else None,
                symmetric=self.alt_down,
            )
            return EraserRectAnnotation(rect=rect, corner_radius=style.eraser_rect_round_radius)
        if self.active_tool == "spotlight":
            rect = drag_rect(
                start,
                current_point,
                canvas,
                aspect_ratio=1.0 if self.shift_down else None,
                symmetric=self.alt_down,
            )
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

    def _desired_stroke_line_step(self) -> tuple[bool, float | None]:
        if self.active_tool != "pencil":
            return (False, None)
        if self.annotation_style.pencil_mode == "marker":
            default_eight = int(getattr(self.preferences, "highlighter_default_mode", 0)) == 1
            use_eight = bool(default_eight) ^ bool(self.shift_down)
            return (True, 45.0) if use_eight else (False, None)
        if not self.shift_down:
            return (False, None)
        mode = int(getattr(self.preferences, "pencil_shift_mode", 0))
        return (True, PENCIL_SHIFT_DEGREE_STEPS.get(mode))

    def begin_annotation(self, point: tuple[int, int], owner: "ScreenOverlay | None" = None) -> bool:
        if not self.active or self.selection is None or self.modal_open:
            return False
        self._shift_tap_armed = False
        canvas = self._annotation_canvas_rect() or self.selection
        clamped = clamp_point_to_selection(point, canvas)
        self.cursor = point
        if self._serial_drag_state is not None:
            self._serial_drag_state = None
            self.annotation_dragging = False
        if self.active_tool == "text":
            if self.annotation_style.text_mode == "watermark":
                self.open_watermark_dialog(owner=owner)
                return True
            if self.text_editor is not None:
                self.commit_text_editor()
                return True
            if self.edit_text_annotation_at(clamped, owner=owner):
                return True
            self._blur_current_new_annotation()
            self._set_focused_item_index(None)
            self.open_text_editor(clamped, owner=owner)
            return True
        if self.text_editor is not None:
            self.commit_text_editor()
        if self.is_auto_mosaic_active():
            self.toggle_auto_mosaic_at(clamped)
            return True
        if not self._polyline_points and self.hit_focused_corner_control_point(clamped):
            idx = self._focused_geometry_index
            focused_item = self.focused_rect_annotation()
            if idx is not None and focused_item is not None:
                self._set_focused_item_index(idx, sync_style=False)
                self._corner_drag_state = (idx, focused_item, self.annotations.items)
                self._corner_drag_preview_items = self.annotations.items
                self.annotation_dragging = True
                self.set_toolbar_hidden("annotation-drag", True)
                return True
        if not self._polyline_points:
            arrow_c_idx = self.hit_arrow_curve_control_point(clamped, for_drag=True)
            if arrow_c_idx is not None and 0 <= arrow_c_idx < len(self.annotations.items):
                arrow_item = self.annotations.items[arrow_c_idx]
                if isinstance(arrow_item, LineAnnotation) and arrow_item.mode == "arrow":
                    self._set_focused_item_index(arrow_c_idx, sync_style=(arrow_c_idx != self._focused_item_index))
                    self._arrow_curve_drag_state = (arrow_c_idx, arrow_item, self.annotations.items)
                    self._corner_drag_preview_items = self.annotations.items
                    self.annotation_dragging = True
                    self.set_toolbar_hidden("annotation-drag", True)
                    return True
            eraser_hit = self.hit_eraser_re_edit(clamped)
            if eraser_hit is not None:
                e_idx, e_mode = eraser_hit
                e_item = self.annotations.items[e_idx]
                if isinstance(e_item, EraserRectAnnotation):
                    self._set_focused_item_index(None)
                    self._focused_eraser_index = e_idx
                    self._eraser_edit_state = (e_idx, e_mode, clamped, e_item.rect, self.annotations.items)
                    self._corner_drag_preview_items = self.annotations.items
                    self.annotation_dragging = True
                    self.set_toolbar_hidden("annotation-drag", True)
                    return True
            sec_hit = self.hit_secondary_edit_target(clamped)
            if sec_hit is not None:
                s_idx, s_handle = sec_hit
                if s_idx != self._unblurred_new_index:
                    self._blur_current_new_annotation()
                if self.can_secondary_edit_at_index(s_idx):
                    s_item = self.annotations.items[s_idx]
                    self._focused_eraser_index = None
                    self._set_focused_item_index(s_idx, sync_style=(s_idx != self._focused_item_index))
                    self._secondary_drag_state = (s_idx, s_handle, clamped, s_item, self.annotations.items)
                    self._corner_drag_preview_items = self.annotations.items
                    self.annotation_dragging = True
                    self.set_toolbar_hidden("annotation-drag", True)
                    self.sync_toolbars(reposition=False)
                    return True
        if self.active_tool is None:
            return False
        if self.active_tool == "serial":
            self._blur_current_new_annotation()
            self._set_focused_item_index(None)
            start_zero = bool(getattr(self.preferences, "serial_start_from_zero", False))
            global_cnt = bool(getattr(self.preferences, "serial_global_counting", False))
            floor = load_global_serial_index(0 if start_zero else 1) if global_cnt else None
            number = self.annotations.next_serial_number(
                start_from_zero=start_zero,
                global_floor=floor,
            )
            outline_mode = str(getattr(self.preferences, "serial_outline_color_mode", "auto"))
            outline_col = str(getattr(self.preferences, "serial_outline_color", "#ffffffff"))
            text_lvl = int(getattr(self.preferences, "serial_text_size_level", 1))
            arrow_lvl = int(getattr(self.preferences, "serial_arrow_size_level", 1))
            base_items = self.annotations.items
            seed = SerialAnnotation(
                center=clamped,
                number=number,
                color=self.annotation_style.color,
                radius=self.annotation_style.serial_radius,
                outline_color_mode=outline_mode,
                outline_color=outline_col,
                text_size_level=text_lvl,
                arrow_end=None,
                arrow_size_level=arrow_lvl,
            )
            self.annotations.add(seed)
            if global_cnt:
                save_global_serial_index(number + 1)
            self.annotation_dragging = True
            self._annotation_start = clamped
            self._serial_drag_state = (base_items, seed)
            self.sync_toolbars(reposition=False)
            return True
        if self.active_tool == "eraser":
            self._blur_current_new_annotation()
            self._set_focused_item_index(None)
            self.annotation_dragging = True
            if self.annotation_style.eraser_mode == "rect":
                self._annotation_start = clamped
                self._annotation_points = [clamped]
                self._annotation_preview = self._build_preview_item(clamped)
                self.set_toolbar_hidden("annotation-drag", True)
                return True
            radius = self.annotation_style.eraser_radius
            auto_upd = bool(getattr(self.preferences, "serial_auto_update_on_delete", True))
            self._eraser_working_items = erase_items_at(
                self.annotations.items,
                clamped,
                radius,
                auto_update_serial=auto_upd,
            )
            self.set_toolbar_hidden("annotation-drag", True)
            return True
        if self.active_tool == "arrow" and self.annotation_style.arrow_mode == "polyline":
            if not self._polyline_points:
                self._blur_current_new_annotation()
                self._set_focused_item_index(None)
                self._polyline_points = [clamped]
                self._annotation_start = clamped
                self.annotation_dragging = True
                self.set_toolbar_hidden("annotation-drag", True)
            else:
                nxt = _snap_line_end(self._polyline_points[-1], clamped, canvas) if self.shift_down else clamped
                if self._polyline_points[-1] != nxt:
                    self._polyline_points.append(nxt)
            self._annotation_preview = self._build_preview_item(clamped)
            for window in self.windows:
                window.place_magnifier()
                window.update()
            return True
        if self.active_tool in ("geometry", "pencil", "arrow", "mosaic", "spotlight"):
            self._blur_current_new_annotation()
            self._set_focused_item_index(None)
            self.annotation_dragging = True
            self._annotation_start = clamped
            self._annotation_points = [clamped]
            line_active, _ = self._desired_stroke_line_step()
            self._stroke_line_mode_active = line_active
            self._stroke_line_anchor = clamped if line_active else None
            self._stroke_committed_prefix = [clamped]
            self._annotation_preview = self._build_preview_item(clamped)
            self.set_toolbar_hidden("annotation-drag", True)
            return True
        return False

    def update_annotation(self, point: tuple[int, int]) -> None:
        if not self.annotation_dragging or self.selection is None:
            return
        self._shift_tap_armed = False
        self.cursor = point
        canvas = self._annotation_canvas_rect() or self.selection
        clamped = clamp_point_to_selection(point, canvas)
        if self._corner_drag_state is not None:
            idx, orig_item, base_items = self._corner_drag_state
            new_r = compute_dragged_corner_radius(orig_item.rect, clamped)
            updated_list = list(base_items)
            updated_list[idx] = replace(orig_item, corner_radius=new_r)
            self._corner_drag_preview_items = tuple(updated_list)
        elif self._arrow_curve_drag_state is not None:
            idx, orig_arrow, base_items = self._arrow_curve_drag_state
            updated_list = list(base_items)
            updated_list[idx] = replace(orig_arrow, mid_control_point=clamped)
            self._corner_drag_preview_items = tuple(updated_list)
        elif self._secondary_drag_state is not None:
            idx, handle, start_pt, orig_item, base_items = self._secondary_drag_state
            transformed = apply_secondary_edit_drag(
                orig_item,
                handle,
                start_pt,
                clamped,
                canvas,
                shift_down=self.shift_down,
            )
            updated_list = list(base_items)
            updated_list[idx] = transformed
            self._corner_drag_preview_items = tuple(updated_list)
        elif self._eraser_edit_state is not None:
            idx, mode, start_pt, orig_rect, base_items = self._eraser_edit_state
            orig_item = base_items[idx]
            orig_cr = orig_item.corner_radius if isinstance(orig_item, EraserRectAnnotation) else 0.0
            if mode == "corner":
                new_r = compute_dragged_corner_radius(orig_rect, clamped)
                updated_list = list(base_items)
                updated_list[idx] = EraserRectAnnotation(rect=orig_rect, corner_radius=new_r)
                self._corner_drag_preview_items = tuple(updated_list)
            else:
                if mode == "move":
                    dx = clamped[0] - start_pt[0]
                    dy = clamped[1] - start_pt[1]
                    nx = max(canvas.x, min(orig_rect.x + dx, canvas.right - orig_rect.width))
                    ny = max(canvas.y, min(orig_rect.y + dy, canvas.bottom - orig_rect.height))
                    new_rect = PixelRect(nx, ny, orig_rect.width, orig_rect.height)
                else:
                    opp = {
                        "nw": (orig_rect.right - 1, orig_rect.bottom - 1),
                        "ne": (orig_rect.x, orig_rect.bottom - 1),
                        "se": (orig_rect.x, orig_rect.y),
                        "sw": (orig_rect.right - 1, orig_rect.y),
                    }[mode]
                    new_rect = drag_rect(opp, clamped, canvas)
                updated_list = list(base_items)
                updated_list[idx] = EraserRectAnnotation(rect=new_rect, corner_radius=orig_cr)
                self._corner_drag_preview_items = tuple(updated_list)
        elif self.active_tool == "serial" and self._serial_drag_state is not None:
            base_items, seed = self._serial_drag_state
            target = _snap_line_end(seed.center, clamped, canvas) if self.shift_down else clamped
            if math.hypot(target[0] - seed.center[0], target[1] - seed.center[1]) > 3.0:
                updated_seed = replace(seed, arrow_end=target)
            else:
                updated_seed = seed
            self.annotations._snapshots[self.annotations._cursor] = base_items + (updated_seed,)
        elif self.active_tool == "eraser" and self._eraser_working_items is not None:
            radius = self.annotation_style.eraser_radius
            auto_upd = bool(getattr(self.preferences, "serial_auto_update_on_delete", True))
            self._eraser_working_items = erase_items_at(
                self._eraser_working_items,
                clamped,
                radius,
                auto_update_serial=auto_upd,
            )
        else:
            is_freehand_mosaic = self.active_tool == "mosaic" and self.annotation_style.mosaic_draw_mode == "brush"
            if self.active_tool == "pencil":
                line_active, step_deg = self._desired_stroke_line_step()
                if line_active != self._stroke_line_mode_active:
                    if line_active:
                        anchor = self._annotation_points[-1] if self._annotation_points else clamped
                        self._stroke_committed_prefix = list(self._annotation_points) if self._annotation_points else [clamped]
                        self._stroke_line_anchor = anchor
                    else:
                        self._stroke_committed_prefix = list(self._annotation_points)
                        self._stroke_line_anchor = None
                    self._stroke_line_mode_active = line_active
                if line_active and self._stroke_line_anchor is not None:
                    snapped_end = snap_point_to_angle_step(self._stroke_line_anchor, clamped, step_deg, canvas)
                    pts = list(self._stroke_committed_prefix)
                    if not pts or pts[-1] != snapped_end:
                        pts.append(snapped_end)
                    self._annotation_points = pts
                else:
                    if not self._annotation_points or self._annotation_points[-1] != clamped:
                        self._annotation_points.append(clamped)
            elif is_freehand_mosaic:
                if not self._annotation_points or self._annotation_points[-1] != clamped:
                    self._annotation_points.append(clamped)
            self._annotation_preview = self._build_preview_item(clamped)
        for window in self.windows:
            window.place_magnifier()
            window.update()

    def finish_polyline(self, final_point: tuple[int, int] | None = None) -> bool:
        if not self._polyline_points:
            return False
        canvas = self._annotation_canvas_rect() or self.selection
        pts = list(self._polyline_points)
        if final_point is not None and canvas is not None:
            clamped = clamp_point_to_selection(final_point, canvas)
            nxt = _snap_line_end(pts[-1], clamped, canvas) if self.shift_down else clamped
            if pts[-1] != nxt:
                pts.append(nxt)
        dedup: list[tuple[int, int]] = []
        for p in pts:
            if not dedup or dedup[-1] != p:
                dedup.append(p)
        committed = False
        if len(dedup) >= 2:
            xs = [p[0] for p in dedup]
            ys = [p[1] for p in dedup]
            if max(max(xs) - min(xs), max(ys) - min(ys)) >= 2:
                style = self.annotation_style
                join_st = int(getattr(self.preferences, "broken_line_join_style", 1))
                cap_st = int(getattr(self.preferences, "broken_line_cap_style", 1))
                self._blur_current_new_annotation()
                self.annotations.add(
                    LineAnnotation(
                        mode="polyline",
                        start=dedup[0],
                        end=dedup[-1],
                        color=style.color,
                        stroke_width=style.stroke_width,
                        points=tuple(dedup),
                        join_style=join_st,
                        cap_style=cap_st,
                    )
                )
                last_idx = len(self.annotations.items) - 1
                self._record_newly_created_annotation(last_idx)
                if self._secondary_editing_mode() != 2:
                    self._set_focused_item_index(last_idx, sync_style=False)
                committed = True
        self._polyline_points.clear()
        self.annotation_dragging = False
        self._annotation_start = None
        self._annotation_preview = None
        self.set_toolbar_hidden("annotation-drag", False)
        self.sync_toolbars(reposition=False)
        return committed

    def end_annotation(self, point: tuple[int, int]) -> None:
        if not self.annotation_dragging:
            return
        self.update_annotation(point)
        canvas = self._annotation_canvas_rect()
        clamped = clamp_point_to_selection(point, canvas) if canvas is not None else point
        if self._polyline_points:
            if len(self._polyline_points) == 1:
                first = self._polyline_points[0]
                nxt = _snap_line_end(first, clamped, canvas) if (self.shift_down and canvas is not None) else clamped
                if max(abs(nxt[0] - first[0]), abs(nxt[1] - first[1])) >= 6:
                    self._polyline_points.append(nxt)
            self._annotation_preview = self._build_preview_item(clamped)
            for window in self.windows:
                window.place_magnifier()
                window.update()
            return
        if self._corner_drag_state is not None:
            idx, _, _ = self._corner_drag_state
            if self._corner_drag_preview_items is not None:
                self.annotations.commit_snapshot(self._corner_drag_preview_items)
                if 0 <= idx < len(self.annotations.items):
                    committed_item = self.annotations.items[idx]
                    if isinstance(committed_item, SpotlightAnnotation):
                        self.annotation_style = replace(
                            self.annotation_style, spotlight_round_radius=committed_item.corner_radius
                        ).normalized()
                        self._persist_subtool_selections_if_enabled(self.annotation_style)
            self._set_focused_item_index(idx, sync_style=False)
            self._corner_drag_state = None
            self._corner_drag_preview_items = None
        elif self._arrow_curve_drag_state is not None:
            idx, _, _ = self._arrow_curve_drag_state
            if self._corner_drag_preview_items is not None:
                self.annotations.commit_snapshot(self._corner_drag_preview_items)
            self._set_focused_item_index(idx, sync_style=False)
            self._arrow_curve_drag_state = None
            self._corner_drag_preview_items = None
        elif self._secondary_drag_state is not None:
            idx, _, _, _, _ = self._secondary_drag_state
            if self._corner_drag_preview_items is not None:
                self.annotations.commit_snapshot(self._corner_drag_preview_items)
            self._set_focused_item_index(idx, sync_style=False)
            self._secondary_drag_state = None
            self._corner_drag_preview_items = None
        elif self._eraser_edit_state is not None:
            idx, mode, _, _, _ = self._eraser_edit_state
            if self._corner_drag_preview_items is not None:
                self.annotations.commit_snapshot(self._corner_drag_preview_items)
                if mode == "corner" and 0 <= idx < len(self.annotations.items):
                    committed_er = self.annotations.items[idx]
                    if isinstance(committed_er, EraserRectAnnotation):
                        new_er_r = float(committed_er.corner_radius)
                        self.annotation_style = replace(
                            self.annotation_style, eraser_rect_round_radius=new_er_r
                        ).normalized()
                        save_mark_state(eraser_rect_round_radius=new_er_r)
                        self._persist_subtool_selections_if_enabled(self.annotation_style)
            self._focused_eraser_index = idx
            self._eraser_edit_state = None
            self._corner_drag_preview_items = None
        elif self.active_tool == "serial" and self._serial_drag_state is not None:
            self._serial_drag_state = None
            if self.annotations.items:
                last_idx = len(self.annotations.items) - 1
                self._record_newly_created_annotation(last_idx)
                if self._secondary_editing_mode() != 2:
                    self._set_focused_item_index(last_idx, sync_style=False)
        elif self.active_tool == "eraser" and self._eraser_working_items is not None:
            self.annotations.commit_snapshot(self._eraser_working_items)
            self._sync_focused_geometry_index()
        elif self._annotation_preview is not None and self._annotation_start is not None:
            is_region_mosaic = (
                self.active_tool == "mosaic" and self.annotation_style.mosaic_draw_mode in ("rect", "ellipse")
            )
            is_rect_eraser = self.active_tool == "eraser" and self.annotation_style.eraser_mode == "rect"
            if self.active_tool in ("geometry", "arrow", "spotlight") or is_region_mosaic or is_rect_eraser:
                span = max(abs(clamped[0] - self._annotation_start[0]), abs(clamped[1] - self._annotation_start[1]))
                if span >= 2:
                    self._blur_current_new_annotation()
                    self.annotations.add(self._annotation_preview)
                    last_idx = len(self.annotations.items) - 1
                    self._record_newly_created_annotation(last_idx)
                    if self._secondary_editing_mode() != 2:
                        if isinstance(self._annotation_preview, EraserRectAnnotation):
                            self._set_focused_item_index(None)
                            self._focused_eraser_index = (
                                last_idx if bool(getattr(self.preferences, "eraser_re_editing", False)) else None
                            )
                        else:
                            self._set_focused_item_index(last_idx, sync_style=False)
                else:
                    self._blur_current_new_annotation()
                    self._set_focused_item_index(None)
            else:
                self._blur_current_new_annotation()
                self.annotations.add(self._annotation_preview)
                if self.annotations.items:
                    last_idx = len(self.annotations.items) - 1
                    self._record_newly_created_annotation(last_idx)
                    if self._secondary_editing_mode() != 2:
                        self._set_focused_item_index(last_idx, sync_style=False)
        self.annotation_dragging = False
        self._annotation_start = None
        self._annotation_points.clear()
        self._stroke_line_mode_active = False
        self._stroke_line_anchor = None
        self._stroke_committed_prefix.clear()
        self._serial_drag_state = None
        self._annotation_preview = None
        self._eraser_working_items = None
        self.set_toolbar_hidden("annotation-drag", False)
        self.sync_toolbars(reposition=False)

    def cancel_annotation_drag(self) -> None:
        if not self.annotation_dragging:
            return
        if self._serial_drag_state is not None:
            self.annotations.undo()
            self._serial_drag_state = None
        self._corner_drag_state = None
        self._arrow_curve_drag_state = None
        self._secondary_drag_state = None
        self._eraser_edit_state = None
        self._corner_drag_preview_items = None
        self._polyline_points.clear()
        self.annotation_dragging = False
        self._annotation_start = None
        self._annotation_points.clear()
        self._stroke_line_mode_active = False
        self._stroke_line_anchor = None
        self._stroke_committed_prefix.clear()
        self._annotation_preview = None
        self._eraser_working_items = None
        self.set_toolbar_hidden("annotation-drag", False)
        self.sync_toolbars(reposition=False)

    def undo_annotation(self) -> bool:
        if not self.active or self.modal_open or self.text_editor is not None:
            return False
        if self.annotation_dragging:
            self.cancel_annotation_drag()
        if not self.annotations.undo():
            return False
        self._sync_focused_geometry_index()
        self.sync_toolbars(reposition=False)
        return True

    def redo_annotation(self) -> bool:
        if not self.active or self.modal_open or self.text_editor is not None:
            return False
        if self.annotation_dragging:
            return False
        if not self.annotations.redo():
            return False
        self._sync_focused_geometry_index()
        self.sync_toolbars(reposition=False)
        return True

    def clear_annotations(self) -> bool:
        if not self.active or self.modal_open:
            return False
        if self.text_editor is not None:
            self.cancel_text_editor()
        if self.annotation_dragging:
            self.cancel_annotation_drag()
        if not self.annotations.clear_all():
            return False
        self._set_focused_item_index(None)
        self._focused_eraser_index = None
        self._unblurred_new_index = None
        self.sync_toolbars(reposition=False)
        return True

    def supports_quick_mark_rect(self) -> bool:
        if self.active_tool in ("geometry", "spotlight"):
            return True
        if self.active_tool == "mosaic" and self.annotation_style.mosaic_draw_mode in ("rect", "ellipse"):
            return True
        return False

    def quick_mark_at(self, point: tuple[int, int]) -> bool:
        """Right-click auto-element annotation rectangle with padding (REA 0x1401ce1e0 & 0x140132a60)."""
        if not self.active or self.selection is None or self.modal_open:
            return False
        if int(getattr(self.preferences, "quick_set_mark_rect", 1)) != 1:
            return False
        if not self.supports_quick_mark_rect():
            return False
        canvas = self._annotation_canvas_rect() or self.selection
        pt = (int(point[0]), int(point[1]))
        if not canvas.contains(pt):
            return False
        raw_rect: PixelRect | None = None
        if self.detector is not None:
            query_fn = getattr(self.detector, "query_rect_at", None)
            if callable(query_fn):
                raw_rect = query_fn(pt)
        if raw_rect is None and self._quick_mark_hover_rect is not None and self._quick_mark_hover_rect.contains(pt):
            raw_rect = self._quick_mark_hover_rect
        if raw_rect is None:
            return False
        pad = max(0, int(getattr(self.preferences, "quick_mark_padding", 0)))
        if pad > 0:
            raw_rect = PixelRect(
                raw_rect.x - pad,
                raw_rect.y - pad,
                raw_rect.width + 2 * pad,
                raw_rect.height + 2 * pad,
            )
        clipped = raw_rect.intersection(canvas)
        if clipped is None or clipped.width < 2 or clipped.height < 2:
            return False
        style = self.annotation_style
        if self.active_tool == "geometry":
            item = GeometryAnnotation(
                shape=style.geometry_shape,
                rect=clipped,
                color=style.color,
                stroke_width=style.stroke_width,
                filled=style.geometry_filled,
            )
        elif self.active_tool == "spotlight":
            item = SpotlightAnnotation(
                rect=clipped,
                mode=style.spotlight_mode,
                shape=style.spotlight_shape,
                color=style.color,
                stroke_width=style.stroke_width,
                magnification=style.spotlight_magnification,
                show_shadow=style.spotlight_shadow,
                erase_mark=style.spotlight_erase_mark,
                corner_radius=style.spotlight_round_radius,
            )
        else:
            item = MosaicAnnotation(
                mode=style.mosaic_mode,
                points=(),
                brush_width=style.mosaic_brush_width,
                strength=style.mosaic_strength,
                shape=style.mosaic_draw_mode,
                rect=clipped,
            )
        self._blur_current_new_annotation()
        self.annotations.add(item)
        last_idx = len(self.annotations.items) - 1
        self._record_newly_created_annotation(last_idx)
        if self._secondary_editing_mode() != 2:
            self._set_focused_item_index(last_idx, sync_style=False)
        self.sync_toolbars(reposition=False)
        return True

    def detection_changed(self, detection):
        if not self.active or self.dragging or self.annotation_dragging:
            return
        if self.selection is not None:
            self._quick_mark_hover_rect = detection.rect if detection is not None else None
            return
        if self.polygon_mode:
            return
        if detection is not None and detection.point != self.cursor and not detection.rect.contains(self.cursor):
            return
        raw_rect = None
        if detection is not None:
            raw_rect = detection.rect
            padded = apply_detection_padding(
                raw_rect,
                self.preferences.capture_detection_padding,
                self.bounds,
            )
            if padded is None:
                detection = None
                raw_rect = None
            else:
                detection = replace(detection, rect=padded)
        self.hover = detection
        self._hover_raw_rect = raw_rect
        if detection is None:self.hover_transition.stop(clear=True)
        else:self.hover_transition.set_target(detection.rect,self.preferences.capture_switch_animation)
        self.repaint_hover()

    def repaint_hover(self):
        if not self.active:return
        for window in self.windows:
            window.update()

    def display_selection(self):
        if self._hover_click_pending or (self.selection is None and self.hover is not None):
            return self.hover_transition.visual_rect()
        frozen=self._frozen_selection_visual
        return frozen[1] if frozen and frozen[0]==self.selection else self.selection

    def display_information_selection(self):
        if self._hover_click_pending or (self.selection is None and self.hover is not None):
            return self.hover_transition.pixel_rect()
        return self.selection

    def confirm_hover_selection(self):
        rect=self.hover_transition.freeze()
        if rect is not None:
            self.selection=rect
            self.selection_clip_path = None
            self.polygon_points.clear()
            self._frozen_selection_visual=(rect,self.hover_transition.visual_rect())
        self.hover=None
        self._hover_raw_rect=None
        self._hover_click_pending=False
        return rect

    def set_polygon_mode(self, enabled: bool) -> bool:
        if (
            not self.active
            or self.selection is not None
            or self.dragging
            or self.annotation_dragging
            or self.modal_open
        ):
            return False
        enabled = bool(enabled)
        if self.polygon_mode == enabled:
            return False
        self.polygon_mode = enabled
        self.polygon_points.clear()
        if enabled:
            self.hover = None
            self._hover_raw_rect = None
            self.click_candidate = None
            self._hover_click_pending = False
            self.hover_transition.stop(clear=True)
            if self.detector:
                self.detector.pause()
        else:
            if self.detector:
                self.detector.request(self.cursor)
        for window in self.windows:
            window.place_magnifier()
            window.update()
        return True

    def add_polygon_vertex(self, point: tuple[int, int]) -> bool:
        if not self.active or not self.polygon_mode or self.selection is not None or self.modal_open:
            return False
        pt = clamp_point_to_selection(point, self.bounds)
        self.cursor = pt
        if len(self.polygon_points) >= 3:
            fx, fy = self.polygon_points[0]
            if math.hypot(pt[0] - fx, pt[1] - fy) <= CLOSE_FIRST_VERTEX_RADIUS_PX:
                return self.finish_polygon_selection()
        if not self.polygon_points or self.polygon_points[-1] != pt:
            self.polygon_points.append(pt)
        for window in self.windows:
            window.place_magnifier()
            window.update()
        return True

    def undo_polygon_vertex(self) -> bool:
        if (
            not self.active
            or not self.polygon_mode
            or self.selection is not None
            or not self.polygon_points
            or self.modal_open
        ):
            return False
        self.polygon_points.pop()
        for window in self.windows:
            window.place_magnifier()
            window.update()
        return True

    def reset_polygon_draft(self) -> bool:
        if not self.active or not self.polygon_points or self.modal_open:
            return False
        self.polygon_points.clear()
        for window in self.windows:
            window.place_magnifier()
            window.update()
        return True

    def finish_polygon_selection(self, extra_point: tuple[int, int] | None = None) -> bool:
        if not self.active or not self.polygon_mode or self.selection is not None or self.modal_open:
            return False
        pts = list(self.polygon_points)
        if extra_point is not None:
            clamped = clamp_point_to_selection(extra_point, self.bounds)
            if len(pts) < 3 or math.hypot(clamped[0] - pts[0][0], clamped[1] - pts[0][1]) > CLOSE_FIRST_VERTEX_RADIUS_PX:
                if not pts or pts[-1] != clamped:
                    pts.append(clamped)
        radius = float(getattr(self.preferences, "capture_polygon_corner_radius", self._polygon_corner_radius))
        finalized = finalize_polygon_selection(pts, self.bounds, corner_radius=radius)
        if finalized is None:
            return False
        rect, local_path = finalized
        self.polygon_points.clear()
        self.locked_aspect_ratio = None
        self.selection = rect
        self.selection_clip_path = local_path
        self.hover = None
        self._hover_raw_rect = None
        self.click_candidate = None
        self._hover_click_pending = False
        self._frozen_selection_visual = None
        self.hover_transition.stop(clear=True)
        if self.detector:
            self.detector.pause()
        if self.auto_commit_action:
            self.commit(self.auto_commit_action)
            return True
        self._maybe_restore_last_tool_on_selection_ready()
        self.show_selection_tools()
        return True

    def tick(self):
        if not self.active or self.modal_open:
            return
        try:
            point = cursor_position()
        except OSError:
            self.cancel()
            return
        changed = point != self.cursor
        overlay_dirty = False
        self.cursor = point
        if (
            changed
            and not self.dragging
            and not self.annotation_dragging
            and self.selection is None
            and not self.polygon_mode
            and self.detector
        ):
            self.detector.request(point)
        if changed and self.polygon_mode and self.selection is None and self.polygon_points:
            overlay_dirty = True
        if self.dragging:
            self.update_drag(point)
            changed = True
            overlay_dirty = True
            if not self._external_drag_release:
                still_down = (
                    left_button_down()
                    if self._active_drag_button == Qt.MouseButton.LeftButton
                    else is_mouse_button_currently_pressed(self._active_drag_button)
                )
                if not still_down:
                    self.end_drag(point)
        elif self.annotation_dragging:
            self.update_annotation(point)
            changed = True
            overlay_dirty = True
            if not left_button_down():
                self.end_annotation(point)
        if changed:
            for window in self.windows:
                window.update_information_hover(QPoint(*map(round, window.frame.mapping.physical_to_local(*point))))
                window.place_magnifier()
                if overlay_dirty or self.auxiliary_mouse_line_visible():
                    window.update()

    def cursor_frame(self):
        return next((f for f in self.frames if f.mapping.physical.contains(self.cursor)),
                    self.frames[0] if self.frames else None)

    def selection_handle(self, point):
        if self.selection is None or self.selection_clip_path is not None:
            return None
        mapping = next((f.mapping for f in self.frames if f.mapping.physical.contains(point)), self.frames[0].mapping)
        return handle_at(self.selection, point, max(3, round(5 * mapping.dpr)))

    def begin_drag(
        self, point, manual=False, *, button: Qt.MouseButton = Qt.MouseButton.LeftButton, external_release: bool = False,
    ):
        if self.modal_open:
            return
        if self.text_editor is not None:
            self.commit_text_editor()
        self._active_drag_button = button
        self._external_drag_release = external_release
        self._shift_tap_armed = False
        self.space_down = False
        self._space_panned = False
        handle = self.selection_handle(point) if not manual else None
        if self.selection is not None and not manual and handle is None and not self.selection.contains(point):
            if not self.preferences.capture_auto_expand or self.selection_clip_path is not None:
                return
            expanded_result = outside_expand_target(self.selection, point, self.bounds)
            if expanded_result is None:
                return
            expanded, expanded_handle = expanded_result
            self.drag_operation = expanded_handle
            self.selection = expanded
            self.original_selection = expanded
            self.click_candidate = None
            self._hover_click_pending = False
            self._frozen_selection_visual = None
            self.hover_transition.stop(clear=True)
            self.hover = None
            self._hover_raw_rect = None
            if self.detector:
                self.detector.pause()
            self.cursor = self.start = self.last_drag_point = point
            self.dragging = True
            self.set_toolbar_hidden("selection-drag", True)
            if self.effective_aspect_ratio() is not None or self.alt_down:
                self.update_drag(point)
                for window in self.windows:
                    window.place_magnifier()
                    window.update()
            return
        self.drag_operation = (handle or "move") if self.selection and not manual and (handle or self.selection.contains(point)) else "new"
        self.original_selection = self.selection
        self.click_candidate = (
            self.hover.rect
            if self.hover is not None
            and (
                self.hover.rect.contains(point)
                or (self._hover_raw_rect is not None and self._hover_raw_rect.contains(point))
            )
            and not manual
            else None
        )
        self._hover_click_pending=self.drag_operation=='new' and self.click_candidate is not None
        self._frozen_selection_visual=None
        if not self._hover_click_pending:self.hover_transition.stop(clear=True)
        self.hover = None
        self._hover_raw_rect = None
        if self.detector:
            self.detector.pause()
        self.cursor = self.start = self.last_drag_point = point
        if self.drag_operation == "new":
            self.locked_aspect_ratio = None
            self.selection_clip_path = None
            self.polygon_points.clear()
            self.selection = drag_rect(
                point,
                point,
                self.bounds,
                aspect_ratio=self.effective_aspect_ratio(),
                symmetric=self.alt_down,
            )
        self.dragging = True
        self.set_toolbar_hidden("selection-drag", True)

    def update_drag(self, point):
        self._shift_tap_armed = False
        self.cursor = point
        if self._hover_click_pending:
            if self.click_candidate and not self._space_panned and stays_in_hover_preselection(self.start, point):
                self.last_drag_point=point
                return
            self._hover_click_pending=False
            self.click_candidate=None
            self.hover_transition.stop(clear=True)
        prev = self.last_drag_point or self.start
        if self.space_down and self.drag_operation != "move" and self.selection is not None:
            step_dx, step_dy = point[0] - prev[0], point[1] - prev[1]
            moved = move_rect(self.selection, step_dx, step_dy, self.bounds)
            applied_dx = moved.x - self.selection.x
            applied_dy = moved.y - self.selection.y
            self.start = (self.start[0] + applied_dx, self.start[1] + applied_dy)
            if self.original_selection is not None:
                self.original_selection = PixelRect(
                    self.original_selection.x + applied_dx,
                    self.original_selection.y + applied_dy,
                    self.original_selection.width,
                    self.original_selection.height,
                )
            self.selection = moved
            self.last_drag_point = point
            return
        self.last_drag_point = point
        dx, dy = point[0] - self.start[0], point[1] - self.start[1]
        if self.drag_operation == "move":
            self.selection = move_rect(self.original_selection, dx, dy, self.bounds, axis_lock=self.shift_down)
        elif self.drag_operation != "new":
            self.selection = resize_rect(
                self.original_selection,
                self.drag_operation,
                dx,
                dy,
                self.bounds,
                aspect_ratio=self.effective_aspect_ratio(),
                symmetric=self.alt_down,
            )
        else:
            self.selection = drag_rect(
                self.start,
                point,
                self.bounds,
                aspect_ratio=self.effective_aspect_ratio(),
                symmetric=self.alt_down,
            )

    def end_drag(self, point):
        if not self.dragging:
            return
        self.cursor = point
        small_motion = (not self._space_panned) and stays_in_hover_preselection(self.start, point)
        self.update_drag(point)
        if self.drag_operation == "new" and small_motion and self.click_candidate:
            self.confirm_hover_selection()
        self._hover_click_pending=False
        self.click_candidate = None
        self.last_drag_point = None
        self.space_down = False
        self._space_panned = False
        self.dragging = False
        self._external_drag_release = False
        if self.auto_commit_action and self.selection is not None and self.selection.width >= 2 and self.selection.height >= 2:
            self.commit(self.auto_commit_action)
            return
        self._maybe_restore_last_tool_on_selection_ready()
        self.set_toolbar_hidden("selection-drag", False)

    def handle_wheel(self, point, delta):
        self._shift_tap_armed = False
        if (not self.active or self.dragging or self.annotation_dragging
                or self.modal_open or self.text_editor is not None or delta == 0):
            return False
        if self.selection is None:
            if self.preferences.element_detection != UIDetectionMode.ELEMENTS:
                return False
            step_fn = getattr(self.detector, "step_hierarchy", None) if self.detector else None
            if step_fn is None or not self.preferences.capture_wheel_functions & 1:
                return False
            self.cursor = point
            detection = step_fn(point, delta)
            self.refresh_magnifiers()
            return detection is not None
        if self.active_tool is not None:
            if bool(getattr(self.preferences, "mark_disable_wheel_adjust", False)):
                return False
            style = self.annotation_style
            if self.active_tool == "text" and style.text_mode == "watermark":
                step_sz = 2 if delta > 0 else -2
                next_sz = max(MIN_WATERMARK_FONT_SIZE, min(MAX_WATERMARK_FONT_SIZE, self.watermark_state.font_size + step_sz))
                if next_sz == self.watermark_state.font_size:
                    return False
                self.set_watermark_state(replace(self.watermark_state, font_size=next_sz))
                return True
            if self.active_tool == "text" and style.text_mode == "text":
                step_txt = 2 if delta > 0 else -2
                next_txt_sz = max(MIN_TEXT_FONT_SIZE, min(MAX_TEXT_FONT_SIZE, style.font_size + step_txt))
                if next_txt_sz == style.font_size:
                    return False
                self.set_annotation_style(replace(style, text_custom_size=next_txt_sz))
                return True
            if self.is_auto_mosaic_active():
                step_am = 2 if delta > 0 else -2
                updated_am = self.auto_mosaic_state.with_active_strength(self.auto_mosaic_state.active_strength + step_am)
                if updated_am.active_strength == self.auto_mosaic_state.active_strength:
                    return False
                self.set_auto_mosaic_state(updated_am)
                return True
            if self.active_tool == "pencil" and style.pencil_mode == "pencil":
                max_pw = max(1, int(getattr(self.preferences, "max_pencil_width", 50)))
                cur_w = style.effective_pencil_width(max_pw)
                if delta > 0:
                    if cur_w >= max_pw:
                        return False
                    if style.size_index < 2 and STROKE_WIDTHS[style.size_index + 1] <= max_pw:
                        self.set_annotation_style(replace(style, size_index=style.size_index + 1, pencil_extra_width=0))
                    elif style.size_index < 2:
                        # Next preset exceeds max_pw, step by +1 up to max_pw on highest reachable preset
                        self.set_annotation_style(
                            replace(style, pencil_extra_width=max(0, min(max_pw, cur_w + 1) - style.stroke_width))
                        )
                    else:
                        self.set_annotation_style(
                            replace(style, pencil_extra_width=max(0, min(max_pw, cur_w + 1) - STROKE_WIDTHS[2]))
                        )
                    for w in self.windows:
                        w.refresh_canvas_cursor(point)
                    return True
                if style.pencil_extra_width > 0:
                    self.set_annotation_style(replace(style, pencil_extra_width=style.pencil_extra_width - 1))
                    for w in self.windows:
                        w.refresh_canvas_cursor(point)
                    return True
                if style.size_index > 0:
                    self.set_annotation_style(replace(style, size_index=style.size_index - 1, pencil_extra_width=0))
                    for w in self.windows:
                        w.refresh_canvas_cursor(point)
                    return True
                return False
            step = 1 if delta > 0 else -1
            next_idx = max(0, min(2, style.size_index + step))
            if next_idx == style.size_index:
                return False
            self.set_annotation_style(replace(style, size_index=next_idx))
            return True
        if self.selection_clip_path is not None or not self.preferences.capture_wheel_functions & 2:
            return False
        updated = wheel_resize_rect(self.selection, delta, self.bounds)
        if updated == self.selection:
            return False
        self.selection = updated
        self.show_selection_tools()
        return True

    @property
    def toolbar_hidden(self):
        return bool(self._toolbar_hidden_reasons)

    def set_toolbar_hidden(self, reason, hidden):
        """Release only the caller's reason; another owner may still need it hidden."""
        if hidden:
            self._toolbar_hidden_reasons.add(reason)
        else:
            self._toolbar_hidden_reasons.discard(reason)
        self.show_selection_tools()

    def toggle_toolbar(self):
        self.set_toolbar_hidden("user", "user" not in self._toolbar_hidden_reasons)

    def show_selection_tools(self):
        if self.active and self.selection is not None and not self.dragging and not self.annotation_dragging:
            self._refresh_qrcode_detection()
        elif self.selection is None:
            self.detected_qrcodes = ()
            self._hovered_qrcode_index = None
        for window in self.windows:
            window.toolbar.hide()
            if (self.dragging or self.annotation_dragging or self.selection is None
                    or self.modal_open):
                window.information_options.hide()
            elif window.information_options.isVisible():
                window.place_information_options()
            window.update()
        if (self.active and self.selection is not None and not self.dragging
                and not self.annotation_dragging and not self.toolbar_hidden):
            point = self.cursor
            visible = [w for w in self.windows if self.selection.intersection(w.frame.mapping.physical)]
            if visible or self.manual_toolbar_owner is not None:
                owner = self.manual_toolbar_owner or next(
                    (w for w in visible if w.frame.mapping.physical.contains(point)), visible[0])
                owner.place_toolbar()
        self.refresh_magnifiers()

    def move_toolbar(self, owner, position):
        if (not self.active or self.selection is None or self.dragging or self.annotation_dragging
                or self.toolbar_hidden or self.modal_open):
            return
        if owner not in self.windows:
            return
        self.manual_toolbar_owner = owner
        owner.manual_toolbar_position = position.toPoint()
        owner.place_toolbar()
        owner.place_magnifier()
        owner.update()

    def reset_toolbar_position(self):
        if not self.active or self.modal_open:
            return
        self.manual_toolbar_owner = None
        for window in self.windows:
            window.manual_toolbar_position = None
        self.show_selection_tools()

    def set_toolbar_icon_size(self, level: int) -> None:
        if is_dataclass(self.preferences) and hasattr(self.preferences, "toolbar_icon_size"):
            self.preferences = replace(self.preferences, toolbar_icon_size=level)
        for window in self.windows:
            window.toolbar.set_icon_size_level(level)
        if self.active:
            self.show_selection_tools()

    def accept_at(self, point, action):
        from_hover=self.selection is None and self.hover is not None
        if from_hover:self.confirm_hover_selection()
        if self.selection and (from_hover or self.selection.contains(point)):
            if self.dragging:
                self.end_drag(point)
            if self.annotation_dragging:
                self.end_annotation(point)
            self.commit(action)

    def configured_click(self,point,code):
        if code==16:
            return
        if code==9:
            self.cancel()
            return
        action={1:'copy',2:'pin',5:'ocr',6:'save',7:'quick_save'}.get(code)
        if action is not None:
            self.accept_at(point,action)

    def nudge(self, dx, dy, mode):
        if (self.selection and not self.dragging and not self.annotation_dragging
                and not self.modal_open and self.text_editor is None):
            if self.selection_clip_path is not None and mode != "move":
                return
            self.selection = nudge_rect(self.selection, dx, dy, mode, self.bounds)
            self.show_selection_tools()

    def select_screen(self):
        if self.dragging or self.annotation_dragging or self.modal_open or self.text_editor is not None:
            return
        current = next((f.mapping.physical for f in self.frames if f.mapping.physical.contains(self.cursor)), self.frames[0].mapping.physical)
        self.locked_aspect_ratio = None
        self.selection_clip_path = None
        self.polygon_points.clear()
        self.selection = self.bounds if self.selection == current else current
        self.hover = None
        self._hover_raw_rect = None
        self.hover_transition.stop(clear=True)
        self._hover_click_pending=False
        self._frozen_selection_visual=None
        if self.detector:
            self.detector.pause()
        self._maybe_restore_last_tool_on_selection_ready()
        self.show_selection_tools()

    def step_history_area(self, step: int) -> bool:
        if (
            not self.active
            or step == 0
            or self.dragging
            or self.annotation_dragging
            or self.modal_open
            or self.text_editor is not None
        ):
            return False
        limit = int(getattr(self.preferences, "capture_history_areas_limit", 100))
        if limit <= 0 or not self.history_areas:
            return False
        areas = self.history_areas[-limit:]
        count = len(areas)
        new_cursor = self.history_area_cursor + int(step)
        if new_cursor >= 0:
            self.history_area_cursor = 0
            return False
        if new_cursor < -count:
            self.history_area_cursor = -count
            return False
        target = areas[count + new_cursor].intersection(self.bounds)
        if target is None:
            return False
        self.history_area_cursor = new_cursor
        self.locked_aspect_ratio = None
        self.selection_clip_path = None
        self.polygon_points.clear()
        self.selection = target
        self.hover = None
        self._hover_raw_rect = None
        self.click_candidate = None
        self._hover_click_pending = False
        self._frozen_selection_visual = None
        self.hover_transition.stop(clear=True)
        if self.detector:
            self.detector.pause()
        self._maybe_restore_last_tool_on_selection_ready()
        self.show_selection_tools()
        return True

    def step_history_screenshot(self, step: int) -> bool:
        if (
            not self.active
            or step == 0
            or self.dragging
            or self.annotation_dragging
            or self.modal_open
            or self.text_editor is not None
            or self.screenshot_history is None
        ):
            return False
        limit = int(getattr(self.preferences, "capture_history_screenshots_limit", 100))
        avail = self.screenshot_history.available_count(limit)
        if limit <= 0 or avail <= 0:
            return False
        new_cursor = self.history_screenshot_cursor + int(step)
        if new_cursor > 0 or new_cursor < -avail:
            return False
        if new_cursor == 0:
            if self.history_screenshot_cursor == 0:
                return False
            self.frames = list(self._live_frames)
            for window, live_frame in zip(self.windows, self._live_frames):
                window.set_frame(live_frame)
            self.history_screenshot_cursor = 0
            self._clean_selection_cache = None
            self._mosaic_cache.clear()
            self._qrcode_cache = None
            self.show_selection_tools()
            return True

        loaded = self.screenshot_history.load_at(avail + new_cursor, self.bounds, limit)
        if loaded is None:
            return False
        target_idx = 0
        best_area = -1
        for idx, live_frame in enumerate(self._live_frames):
            phys = live_frame.mapping.physical
            if phys == loaded.frame_rect:
                target_idx = idx
                break
            inter = phys.intersection(loaded.frame_rect)
            area = (inter.width * inter.height) if inter is not None else 0
            if area > best_area:
                best_area = area
                target_idx = idx

        next_frames = list(self._live_frames)
        target_live = next_frames[target_idx]
        target_phys = target_live.mapping.physical
        hist_img = loaded.frame_image
        if hist_img.width() != target_phys.width or hist_img.height() != target_phys.height:
            hist_img = hist_img.scaled(
                target_phys.width,
                target_phys.height,
                Qt.AspectRatioMode.IgnoreAspectRatio,
                Qt.TransformationMode.SmoothTransformation,
            )
        next_frames[target_idx] = replace(target_live, image=hist_img)
        self.frames = next_frames
        for window, next_frame in zip(self.windows, next_frames):
            window.set_frame(next_frame)

        self.history_screenshot_cursor = new_cursor
        self.locked_aspect_ratio = None
        self.selection_clip_path = None
        self.polygon_points.clear()
        self.selection = loaded.selection
        self.hover = None
        self._hover_raw_rect = None
        self.click_candidate = None
        self._hover_click_pending = False
        self._frozen_selection_visual = None
        self.hover_transition.stop(clear=True)
        if self.detector:
            self.detector.pause()
        self._clean_selection_cache = None
        self._mosaic_cache.clear()
        self._qrcode_cache = None
        self._maybe_restore_last_tool_on_selection_ready()
        self.show_selection_tools()
        return True

    def commit(self, action):
        if self.active and self.selection is None and self.hover is not None and not self.dragging:
            self.confirm_hover_selection()
        if not self.active or self.selection is None or self.dragging or self.modal_open:
            return
        self._maybe_apply_auto_watermark_on_selection_ready()
        if self.annotation_dragging:
            if self._polyline_points:
                self.finish_polyline()
            else:
                self.end_annotation(self.cursor)
        if self.text_editor is not None:
            self.commit_text_editor()
        try:
            result = compose_selection(self.frames, self.selection, self.maximum_pixels)
            if self.annotations.items:
                result = render_annotations_on_image(result, self.selection, self.annotations.items)
            if self.selection_clip_path is not None:
                result = clip_image_to_local_path(result, self.selection_clip_path)
        except Exception as exc:
            self.failed.emit(str(exc))
            return
        selection = self.selection
        self.dispose()
        self.completed.emit(result, selection, action)

    def information_owner(self, rect):
        visible = [window for window in self.windows if rect.intersection(window.frame.mapping.physical)]
        return next((window for window in visible if window.frame.mapping.physical.contains((rect.x, rect.y))),
                    visible[0] if visible else None)

    def edit_measurements(self, owner):
        if not self.active or self.selection is None or self.dragging or self.annotation_dragging or self.modal_open:
            return
        if self.text_editor is not None:
            self.commit_text_editor()
        self._shift_tap_armed = False
        self.reset_modifiers()
        for window in self.windows:
            window.information_options.hide()
        editor = SelectionEditor(
            self.selection,
            self.bounds,
            owner,
            locked_aspect_ratio=self.locked_aspect_ratio,
            last_selection=self.last_selection,
            preset_store=self.preset_store,
        )
        self.measurement_editor = editor
        self.refresh_magnifiers()
        for window in self.windows:
            window.update()
        grabber = QWidget.keyboardGrabber()
        if grabber in self.windows:
            grabber.releaseKeyboard()
        editor.cancel_capture.connect(self.cancel)

        def finished(result):
            if self.measurement_editor is not editor:
                return
            self.measurement_editor = None
            if not self.active:
                return
            if result == QDialog.DialogCode.Accepted:
                req = editor.requested_rect()
                if self.selection is None or (req.width, req.height) != (self.selection.width, self.selection.height):
                    self.selection_clip_path = None
                self.selection = req
                self.locked_aspect_ratio = editor.locked_ratio_value()
                self.hover = None
                self._hover_raw_rect = None
                self.click_candidate = None
                self._hover_click_pending = False
                self._frozen_selection_visual = None
                self.hover_transition.stop(clear=True)
            self.show_selection_tools()
            owner.activateWindow()
            owner.setFocus()
            if grabber in self.windows:
                grabber.grabKeyboard()
            for window in self.windows:
                window.update()

        editor.finished.connect(finished)
        editor.adjustSize()
        center = owner.geometry().center()
        editor.move(center.x() - editor.width() // 2, center.y() - editor.height() // 2)
        editor.open()

    def set_measurement_options(self, options):
        if not self.active or self.dragging or self.annotation_dragging or self.modal_open:
            return
        if options == self.measurement_options:
            return
        self.measurement_options = options
        for window in self.windows:
            window.information_options.set_options(options)
        self.show_selection_tools()
        self.measurement_options_changed.emit(options)

    def information_text(self, selection):
        return measurement_text(selection, self.measurement_options, (frame.mapping for frame in self.frames))

    def magnifier_visible(self):
        return any(window.should_show_magnifier() for window in self.windows)

    def can_use_relative_coordinates(self):
        frame = self.cursor_frame()
        return can_use_relative_coordinates(self.selection, frame.mapping.physical if frame is not None else None)

    def magnifier_coordinates(self):
        frame = self.cursor_frame()
        return magnifier_coordinate(
            self.cursor,
            self.selection,
            frame.mapping.physical if frame is not None else None,
            self.magnifier_options.relative_coordinates,
        )

    def magnifier_color_text(self, color=None):
        if not self.magnifier_options.color_format:
            return ''
        sampled = color if color is not None else (self.magnifier_sample() or QColor(0, 0, 0))
        return format_color_value(
            (sampled.red(), sampled.green(), sampled.blue()),
            self.magnifier_options.color_format,
            self.cursor,
            self.selection,
            formats=self.magnifier_options.formats,
        )

    def switch_color_format(self):
        if not self.active or self.modal_open or self.text_editor is not None or not self.magnifier_visible():
            return False
        if not self.magnifier_options.color_format:
            return False
        next_spec = next_color_format(self.magnifier_options.color_format, self.magnifier_options.formats)
        options = replace(self.magnifier_options, color_format=next_spec.name)
        if options == self.magnifier_options:
            return False
        self.magnifier_options = options
        self.refresh_magnifiers()
        self.magnifier_options_changed.emit(options)
        return True

    def switch_coordinate_mode(self):
        if (not self.active or self.modal_open or self.text_editor is not None
                or not self.magnifier_visible() or not self.can_use_relative_coordinates()):
            return False
        options = replace(self.magnifier_options, relative_coordinates=not self.magnifier_options.relative_coordinates)
        self.magnifier_options = options
        self.refresh_magnifiers()
        self.magnifier_options_changed.emit(options)
        return True

    def copy_color(self):
        if not self.active or self.modal_open or self.text_editor is not None or not self.magnifier_visible():
            return False
        if not self.magnifier_options.color_format:
            return False
        color = self.magnifier_sample()
        if color is None:
            return False
        self.parent().clipboard().setText(self.magnifier_color_text(color))
        self.cancel()
        return True

    def magnifier_sample(self):
        for window in self.windows:
            if window.should_show_magnifier():
                return window.magnifier.sample_color()
        return self.sample()

    def sample_at(self, x, y):
        for frame in self.frames:
            color = frame.sample(x, y)
            if color is not None:
                return color
        return None

    def sample(self):
        return self.sample_at(*self.cursor)

    def dispose(self):
        if not self.active:
            return
        self.active = False
        self._shift_tap_armed = False
        self.reset_modifiers()
        self.timer.stop()
        self.hover_transition.stop(clear=True)
        self.hover = None
        self._hover_raw_rect = None
        self._hover_click_pending=False
        self._frozen_selection_visual=None
        if self.text_editor is not None:
            self.text_editor.hide()
            self.text_editor.deleteLater()
            self.text_editor = None
            self._text_editor_owner = None
            self._text_editor_pos = None
            self._text_grabber = None
        editor, self.measurement_editor = self.measurement_editor, None
        if editor is not None:
            editor.close()
        confirm_dialog, self.close_confirm_dialog = self.close_confirm_dialog, None
        if confirm_dialog is not None:
            confirm_dialog.close()
        wm_dialog, self.watermark_dialog = self.watermark_dialog, None
        if wm_dialog is not None:
            wm_dialog.close()
        function_dialog, self.function_buttons_dialog = self.function_buttons_dialog, None
        if function_dialog is not None:
            function_dialog.close()
        self._clean_selection_cache = None
        self._mosaic_cache.clear()
        self._qrcode_cache = None
        self.detected_qrcodes = ()
        if self.detector:
            self.detector.changed.disconnect(self.detection_changed)
            self.detector.end_session()
        for window in self.windows:
            window.shortcut_tips.hide_panel()
            if QWidget.keyboardGrabber() is window:
                window.releaseKeyboard()
            window.close()
            window.deleteLater()
        self.windows.clear()
        self.frames.clear()
        self._live_frames.clear()
        self.deleteLater()

    def request_close_by_key(self, owner: "ScreenOverlay | None" = None) -> bool:
        if not self.active or self.modal_open:
            return False
        if time.monotonic() < self._confirm_close_cooldown_until:
            return False
        if not self.preferences.capture_confirm_close_by_key:
            self.cancel()
            return True
        if self.text_editor is not None:
            self.commit_text_editor()
        if self.dragging:
            self.selection = self.original_selection
            self.dragging = False
            self.set_toolbar_hidden("selection-drag", False)
        self._shift_tap_armed = False
        self.reset_modifiers()
        for window in self.windows:
            window.information_options.hide()
        target = None
        if self.selection is not None:
            target = self.information_owner(self.selection)
        if target is None:
            target = owner if owner in self.windows else (
                next((w for w in self.windows if w.frame.mapping.physical.contains(self.cursor)), None)
                or (self.windows[0] if self.windows else None)
            )
        dialog = CloseConfirmDialog(target)
        self.close_confirm_dialog = dialog
        self.refresh_magnifiers()
        for window in self.windows:
            window.update()
        grabber = QWidget.keyboardGrabber()
        if grabber in self.windows:
            grabber.releaseKeyboard()

        def finished(result: int) -> None:
            if self.close_confirm_dialog is not dialog:
                return
            dont_ask = dialog.dont_ask_checkbox.isChecked()
            self.close_confirm_dialog = None
            self._confirm_close_cooldown_until = time.monotonic() + 0.2
            if not self.active:
                return
            if result == QDialog.DialogCode.Accepted:
                if dont_ask:
                    self.preferences = replace(self.preferences, capture_confirm_close_by_key=False)
                    self.confirm_close_changed.emit(False)
                self.cancel()
                return
            self.show_selection_tools()
            if target is not None and target in self.windows:
                target.activateWindow()
                target.setFocus()
            if grabber in self.windows:
                grabber.grabKeyboard()
            for window in self.windows:
                window.update()

        dialog.finished.connect(finished)
        dialog.adjustSize()
        if target is not None:
            win_geo = target.geometry()
            center = win_geo.center()
            if self.selection is not None:
                clipped = self.selection.intersection(target.frame.mapping.physical)
                if clipped is not None:
                    lx, ly, lw, lh = target.frame.mapping.local_rect(clipped)
                    center = QPoint(
                        round(win_geo.x() + lx + lw * 0.5),
                        round(win_geo.y() + ly + lh * 0.5),
                    )
            min_x = win_geo.x() + 8
            max_x = max(min_x, win_geo.right() - dialog.width() - 7)
            min_y = win_geo.y() + 8
            max_y = max(min_y, win_geo.bottom() - dialog.height() - 7)
            x = max(min_x, min(max_x, center.x() - dialog.width() // 2))
            y = max(min_y, min(max_y, center.y() - dialog.height() // 2))
            dialog.move(x, y)
        dialog.open()
        dialog.yes_button.setFocus()
        return False

    def cancel(self):
        if self.active:
            self.dispose()
            self.cancelled.emit()


class ScreenOverlay(QWidget):
    def __init__(self, session, frame):
        super().__init__(None, Qt.WindowType.FramelessWindowHint | Qt.WindowType.WindowStaysOnTopHint | Qt.WindowType.Tool)
        self.session = session
        self.frame = frame
        self.information_rect = QRectF()
        self.magnifier_rect = QRectF()
        self._last_tips_signature: tuple[object, ...] | None = None
        self.manual_toolbar_position = None
        self._pencil_cursor_cache: tuple[object, object] | None = None
        self._annotation_press: tuple[tuple[int, int], tuple[AnnotationItem, ...]] | None = None
        self._annotation_tap: tuple[QPointF, tuple[AnnotationItem, ...]] | None = None
        self._info_font = label_font(10)
        self._info_metrics = QFontMetricsF(self._info_font)
        self._bright_pixmap = QPixmap.fromImage(frame.image)
        if session.show_capture_mask:
            dimmed = frame.image.copy()
            dim_painter = QPainter(dimmed)
            dim_painter.fillRect(dimmed.rect(), QColor(session.preferences.capture_mask_color))
            dim_painter.end()
            self._dimmed_pixmap = QPixmap.fromImage(dimmed)
        else:
            self._dimmed_pixmap = self._bright_pixmap
        self.setWindowTitle(f"PixelPin 截图 · {frame.mapping.name}")
        self.setMouseTracking(True)
        self._cross_dpr = max(1.0, frame.mapping.physical.height / max(1, frame.mapping.logical.height))
        self.setCursor(build_capture_cross_cursor(self._cross_dpr))
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.winId()
        screen = qt_screen_for_mapping(session.parent(), frame.mapping)
        self.windowHandle().setScreen(screen)
        self.setGeometry(screen.geometry())
        self.toolbar = CaptureToolbar(self, icon_size_level=int(getattr(session.preferences, "toolbar_icon_size", 1)))
        self.toolbar.set_visible_tool_slots(session.raw_mark_toolbar_buttons())
        fn_raw, fn_sec = session.function_buttons_config()
        self.toolbar.set_function_buttons_config(fn_raw, display_secondary=fn_sec)
        self.toolbar_grip = self.toolbar.grip
        self.toolbar_grip.position_requested.connect(lambda position: session.move_toolbar(self, position))
        self.toolbar_grip.automatic_requested.connect(session.reset_toolbar_position)
        self.toolbar.action_requested.connect(
            lambda action: session.cancel() if action == "cancel" else session.commit(action))
        self.toolbar.customize_requested.connect(
            lambda action: session.open_function_buttons_editor(self, action))
        self.toolbar.tool_selected.connect(session.set_active_tool)
        self.toolbar.style_changed.connect(session.set_annotation_style)
        self.toolbar.undo_requested.connect(session.undo_annotation)
        self.toolbar.clear_requested.connect(session.clear_annotations)
        self.toolbar.qrcode_toggled.connect(session.toggle_qrcode_layer)
        self.toolbar.watermark_text_requested.connect(lambda: session.open_watermark_dialog(self))
        self.toolbar.watermark_state_changed.connect(session.set_watermark_state)
        self.toolbar.auto_mosaic_state_changed.connect(session.set_auto_mosaic_state)
        self.information_options = InformationOptionsPanel(session.measurement_options, self)
        self.information_options.options_changed.connect(session.set_measurement_options)
        self.information_options.cancel_capture.connect(session.cancel)
        self.shortcut_tips = ShortcutTipsWidget(self)
        self.magnifier = MagnifierWidget(self)
        self.toolbar.hide()

    def set_frame(self, frame) -> None:
        self.frame = frame
        self._bright_pixmap = QPixmap.fromImage(frame.image)
        if self.session.show_capture_mask:
            dimmed = frame.image.copy()
            dim_painter = QPainter(dimmed)
            dim_painter.fillRect(dimmed.rect(), QColor(self.session.preferences.capture_mask_color))
            dim_painter.end()
            self._dimmed_pixmap = QPixmap.fromImage(dimmed)
        else:
            self._dimmed_pixmap = self._bright_pixmap
        self.magnifier.update()
        self.update()

    def _qrcode_overlay_geometries(self) -> list[tuple[int, DetectedQRCode, QPointF, QRectF, QRectF]]:
        if (
            not self.session.active
            or self.session.selection is None
            or self.session.dragging
            or self.session.annotation_dragging
            or not self.session.qrcode_layer_enabled
            or not self.session.detected_qrcodes
        ):
            return []
        mode = int(getattr(self.session.preferences, "capture_qrcode_detect", 2))
        if mode == int(QRCodeDetectMode.DISABLE):
            return []
        direct = mode == int(QRCodeDetectMode.DIRECT_CONTENT)
        bounds_local = QRectF(0.0, 0.0, float(max(1, self.width())), float(max(1, self.height())))
        items: list[tuple[int, DetectedQRCode, QPointF, QRectF, QRectF]] = []
        for idx, qr in enumerate(self.session.detected_qrcodes):
            if not self.frame.mapping.physical.contains(qr.center):
                continue
            lx, ly = self.frame.mapping.physical_to_local(*qr.center)
            center_local = QPointF(lx, ly)
            hovered = self.session._hovered_qrcode_index == idx
            marker = QRectF() if direct else qrcode_marker_rect(center_local)
            card = qrcode_card_rect(center_local, qr.text, bounds_local) if (direct or hovered) else QRectF()
            items.append((idx, qr, center_local, marker, card))
        return items

    def _qrcode_hit_index_at(self, local_point: QPointF) -> int | None:
        for idx, _qr, _center, marker, card in reversed(self._qrcode_overlay_geometries()):
            if (not card.isEmpty() and card.contains(local_point)) or (
                not marker.isEmpty() and marker.contains(local_point)
            ):
                return idx
        return None

    def event_physical_point(self, event):
        try:
            return cursor_position()
        except OSError:
            pos = event.position()
            return self.frame.mapping.local_to_physical(pos.x(), pos.y())

    def place_toolbar(self):
        if (not self.session.active or self.session.selection is None
                or self.session.dragging or self.session.annotation_dragging or self.session.toolbar_hidden):
            self.toolbar.hide()
            return
        self.toolbar.set_visible_tool_slots(self.session.raw_mark_toolbar_buttons())
        self.toolbar.sync_watermark_state(self.session.watermark_state)
        self.toolbar.sync_auto_mosaic_state(self.session.auto_mosaic_state)
        self.toolbar.sync_annotation_state(
            self.session.active_tool,
            self.session.annotation_style,
            self.session.annotations.can_undo,
        )
        self.toolbar.sync_qrcode_state(*self.session.qrcode_toolbar_state())
        self.toolbar.adjustSize()
        if self.manual_toolbar_position is not None:
            self.toolbar.move(self.manual_toolbar_position)
            self.toolbar.show()
            self.toolbar.raise_()
            if self.magnifier.isVisible():
                self.magnifier.raise_()
            return
        overlap = self.session.selection.intersection(self.frame.mapping.physical)
        if overlap is None:
            return
        x, y, width, height = self.frame.mapping.local_rect(overlap)
        limit = PixelRect(8, 8, max(1, self.width() - 16), max(1, self.height() - 16))
        primary = PixelRect(round(x), round(y), max(1, round(width)), max(1, round(height)))
        info = self.information_geometry(self.session.selection).toAlignedRect()
        secondary = PixelRect(info.x(), info.y(), info.width(), info.height()) if not info.isEmpty() else None
        position = toolbar_position(primary, (self.toolbar.width(), self.toolbar.height()), limit, secondary)
        self.toolbar.move(*position)
        self.toolbar.show()
        self.toolbar.raise_()
        if self.magnifier.isVisible():
            self.magnifier.raise_()

    def cursor_over_overlay_ui(self, local_point: QPointF) -> bool:
        if self.toolbar.isVisible():
            toolbar_local = local_point - QPointF(self.toolbar.pos())
            if self.toolbar.contains_local_point(toolbar_local):
                return True
        if self.session.text_editor is not None and self.session.text_editor.parentWidget() is self:
            if QRectF(self.session.text_editor.geometry()).contains(local_point):
                return True
        if self.information_options.isVisible() and QRectF(self.information_options.geometry()).contains(local_point):
            return True
        if (self.session.selection is not None and not self.session.dragging and not self.session.annotation_dragging
                and self.information_geometry(self.session.selection).contains(local_point)):
            return True
        if self._qrcode_hit_index_at(local_point) is not None:
            return True
        return False

    def should_show_magnifier(self) -> bool:
        prefs = self.session.preferences
        if not should_enable_magnifier(
            prefs.capture_show_magnifier,
            self.session.show_auxiliary,
            prefs.capture_auxiliary_lines,
            self.session.active_tool is not None,
        ):
            return False
        if (not self.session.active or self.session.modal_open
                or self.session.text_editor is not None):
            return False
        if not self.frame.mapping.physical.contains(self.session.cursor):
            return False
        local_x, local_y = self.frame.mapping.physical_to_local(*self.session.cursor)
        return not self.cursor_over_overlay_ui(QPointF(local_x, local_y))

    def magnifier_geometry(self) -> QRectF:
        if not self.should_show_magnifier():
            return QRectF()
        _, _, can_relative = self.session.magnifier_coordinates()
        panel_w, panel_h = magnifier_dimensions(can_relative, self.session.magnifier_options)
        local_x, local_y = self.frame.mapping.physical_to_local(*self.session.cursor)
        px, py = magnifier_position((local_x, local_y), (panel_w, panel_h), (self.width(), self.height()))
        return QRectF(px, py, panel_w, panel_h)

    def place_shortcut_tips(self, *, animate: bool = True) -> None:
        owner = next(
            (w for w in self.session.windows if w.frame.mapping.physical.contains(self.session.cursor)),
            self.session.windows[0] if self.session.windows else None,
        )
        if (
            not self.session.active
            or self.session.modal_open
            or self.session.text_editor is not None
            or not self.session.preferences.capture_shortcut_tips
            or owner is not self
        ):
            self.shortcut_tips.hide_panel()
            return

        has_sel = self.session.selection is not None
        rows = shortcut_tip_rows(
            self.session.preferences,
            has_selection=has_sel,
            active_tool=self.session.active_tool if has_sel else None,
            has_history_areas=bool(self.session.history_areas),
            polygon_mode=bool(self.session.polygon_mode),
        )
        screen_rect = PixelRect(0, 0, self.width(), self.height())
        lx, ly = self.frame.mapping.physical_to_local(*self.session.cursor)
        cursor_local = (round(lx), round(ly))
        avoid_enabled = bool(has_sel or self.session.dragging)
        avoid_rects: list[PixelRect] = []
        if has_sel:
            overlap = self.session.selection.intersection(self.frame.mapping.physical)
            if overlap is not None:
                sx, sy, sw, sh = self.frame.mapping.local_rect(overlap)
                avoid_rects.append(PixelRect(round(sx), round(sy), max(1, round(sw)), max(1, round(sh))))
            info = self.information_geometry(self.session.selection).toAlignedRect()
            if not info.isEmpty():
                avoid_rects.append(PixelRect(info.x(), info.y(), info.width(), info.height()))
        if self.toolbar.isVisible():
            tg = self.toolbar.geometry()
            avoid_rects.append(PixelRect(tg.x(), tg.y(), tg.width(), tg.height()))

        self.shortcut_tips.sync_placement(
            rows=rows,
            screen_rect=screen_rect,
            cursor_local=cursor_local,
            avoid_rects=tuple(avoid_rects),
            avoid_enabled=avoid_enabled,
            animate=bool(animate and self.session.preferences.capture_switch_animation),
        )

    def place_magnifier(self):
        lx, ly = self.frame.mapping.physical_to_local(*self.session.cursor)
        qx = 0 if lx < self.width() * 0.35 else (2 if lx > self.width() * 0.65 else 1)
        qy = 0 if ly < self.height() * 0.35 else (2 if ly > self.height() * 0.65 else 1)
        tips_sig = (
            bool(self.session.active),
            bool(self.session.modal_open),
            self.session.text_editor is not None,
            bool(self.session.preferences.capture_shortcut_tips),
            self.session.selection,
            self.session.active_tool,
            bool(self.session.history_areas),
            bool(self.session.polygon_mode),
            bool(self.session.dragging),
            self.toolbar.geometry() if self.toolbar.isVisible() else None,
            qx,
            qy,
        )
        if tips_sig != self._last_tips_signature:
            self._last_tips_signature = tips_sig
            self.place_shortcut_tips()
        rect = self.magnifier_geometry()
        self.magnifier_rect = rect
        if rect.isEmpty():
            if self.magnifier.isVisible():
                self.magnifier.hide()
            return
        rx, ry, rw, rh = round(rect.x()), round(rect.y()), round(rect.width()), round(rect.height())
        if self.magnifier.geometry().getRect() != (rx, ry, rw, rh):
            self.magnifier.setGeometry(rx, ry, rw, rh)
        if not self.magnifier.isVisible():
            self.magnifier.show()
            self.magnifier.raise_()
        self.magnifier.update()

    def _paint_mosaic_guide(self, painter):
        accent = getattr(self.session.preferences, "theme_color", "#ff3388ff")
        focused_any = self.session.focused_annotation()
        if focused_any is not None and not (
            self.session.annotation_dragging
            and self.session._secondary_drag_state is None
            and self.session._corner_drag_state is None
            and self.session._arrow_curve_drag_state is None
        ):
            paint_focused_annotation_handles(
                painter,
                focused_any,
                accent_color=accent,
                scale=self.frame.mapping.dpr,
            )
        focused_rect = self.session.focused_rect_annotation()
        if focused_rect is not None and not (self.session.annotation_dragging and self.session._corner_drag_state is None):
            display_mode = int(getattr(self.session.preferences, "geometry_control_point_display", 2))
            paint_geometry_corner_handles(
                painter,
                focused_rect,
                display_mode,
                has_focus=True,
                is_hovered=self.session.is_focused_geometry_hovered(),
                dragging=self.session._corner_drag_state is not None,
                accent_color=accent,
                handle_diameter=max(8.0, 8.0 * self.frame.mapping.dpr),
                min_offset=16.0,
            )
        disable_curve = bool(getattr(self.session.preferences, "arrow_disable_curve_control_point", False))
        if not disable_curve and not (self.session.annotation_dragging and self.session._arrow_curve_drag_state is None):
            visible_items = self.session.visible_annotation_items()
            shown_arrows: set[int] = set()
            for a_idx in (self.session._focused_arrow_index, self.session._hovered_arrow_index):
                if a_idx is not None and a_idx not in shown_arrows and 0 <= a_idx < len(visible_items):
                    a_item = visible_items[a_idx]
                    if isinstance(a_item, LineAnnotation) and a_item.mode == "arrow":
                        shown_arrows.add(a_idx)
                        paint_arrow_curve_handle(
                            painter,
                            a_item,
                            disable_curve_point=False,
                            visible=True,
                            radius=max(5.5, 6.0 * self.frame.mapping.dpr),
                        )
        focused_eraser = self.session.focused_eraser_annotation()
        if focused_eraser is not None and not (self.session.annotation_dragging and self.session._eraser_edit_state is None):
            paint_eraser_rect_handles(
                painter,
                focused_eraser,
                re_editing_enabled=bool(getattr(self.session.preferences, "eraser_re_editing", False)),
                visible=True,
                dragging=(
                    self.session._eraser_edit_state is not None
                    and self.session._eraser_edit_state[1] == "corner"
                ),
                include_corner_handles=True,
                accent_color=accent,
            )
        if self.session.is_auto_mosaic_active():
            cands = self.session.ensure_auto_mosaic_ready()
            paint_auto_mosaic_guides(
                painter,
                cands,
                self.session.current_auto_mosaic_masked_rects(),
                hovered_index=self.session._hovered_auto_mosaic_index,
            )
            return
        if self.session._polyline_points:
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
            pen = QPen(QColor(SELECTION_BLUE), max(1.0, self.frame.mapping.dpr), Qt.PenStyle.DashLine)
            painter.setPen(pen)
            painter.setBrush(QColor("#ffffff"))
            r_dot = max(3.5, 4.0 * self.frame.mapping.dpr)
            for vx, vy in self.session._polyline_points:
                painter.drawEllipse(QPointF(vx + 0.5, vy + 0.5), r_dot, r_dot)
            painter.restore()
        preview = self.session._annotation_preview
        if isinstance(preview, EraserRectAnnotation):
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
            pen = QPen(QColor(SELECTION_BLUE), max(1.0, self.frame.mapping.dpr), Qt.PenStyle.DashLine)
            painter.setPen(pen)
            painter.setBrush(Qt.BrushStyle.NoBrush)
            ebox = QRectF(preview.rect.x, preview.rect.y, preview.rect.width, preview.rect.height)
            ecr = max(0.0, min(float(preview.corner_radius), ebox.width() * 0.5, ebox.height() * 0.5))
            if ecr > 0.0:
                painter.drawRoundedRect(ebox, ecr, ecr)
            else:
                painter.drawRect(ebox)
            painter.restore()
            return
        if isinstance(preview, SpotlightAnnotation):
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
            pen = QPen(QColor(SELECTION_BLUE), max(1.0, self.frame.mapping.dpr), Qt.PenStyle.DashLine)
            painter.setPen(pen)
            painter.setBrush(Qt.BrushStyle.NoBrush)
            sbox = QRectF(preview.rect.x, preview.rect.y, preview.rect.width, preview.rect.height)
            scr = max(0.0, min(float(preview.corner_radius), sbox.width() * 0.5, sbox.height() * 0.5))
            if preview.shape == "ellipse":
                painter.drawEllipse(sbox)
            elif scr > 0.0:
                painter.drawRoundedRect(sbox, scr, scr)
            else:
                painter.drawRect(sbox)
            cx, cy = sbox.center().x(), sbox.center().y()
            cross = min(6.0, sbox.width() * 0.25, sbox.height() * 0.25)
            if cross >= 2.0:
                painter.drawLine(QPointF(cx - cross, cy), QPointF(cx + cross, cy))
                painter.drawLine(QPointF(cx, cy - cross), QPointF(cx, cy + cross))
            painter.restore()
            return
        if not isinstance(preview, MosaicAnnotation) or preview.rect is None:
            return
        if preview.shape not in ('rect', 'ellipse'):
            return
        painter.save()
        pen = QPen(QColor(SELECTION_BLUE), max(1.0, self.frame.mapping.dpr), Qt.PenStyle.DashLine)
        painter.setPen(pen)
        painter.setBrush(Qt.BrushStyle.NoBrush)
        box = QRectF(preview.rect.x, preview.rect.y, preview.rect.width, preview.rect.height)
        if preview.shape == 'ellipse':
            painter.drawEllipse(box)
        else:
            painter.drawRect(box)
        painter.restore()

    def _selection_border_color(self) -> QColor:
        preferences = self.session.preferences
        if preferences.capture_border_color_mode == "color":
            return QColor(preferences.capture_border_color)
        return self.palette().highlight().color()

    def _local_polygon_path_from_world(self, world_path: QPainterPath) -> QPainterPath:
        mapping = self.frame.mapping
        sx = mapping.logical.width / max(1, mapping.physical.width)
        sy = mapping.logical.height / max(1, mapping.physical.height)
        transform = QTransform()
        transform.scale(sx, sy)
        transform.translate(-float(mapping.physical.x), -float(mapping.physical.y))
        mapped = transform.map(world_path)
        mapped.setFillRule(Qt.FillRule.WindingFill)
        return mapped

    def _paint_selection_frame(self, painter, selection, *, outline=True, anchors=True):
        preferences = self.session.preferences
        center = (selection.x + selection.width / 2, selection.y + selection.height / 2)
        mapping = next(
            (item.mapping for item in self.session.frames if item.mapping.physical.contains(center)),
            self.frame.mapping,
        )
        if (
            self.session.selection is not None
            and self.session.selection_clip_path is not None
            and selection == self.session.selection
        ):
            if not outline:
                return
            world_poly = world_polygon_path_from_local(selection, self.session.selection_clip_path)
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
            pen = QPen(self._selection_border_color(), max(1.0, preferences.capture_border_width * mapping.dpr))
            painter.setPen(pen)
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawPath(world_poly)
            painter.restore()
            return
        paint_selection_frame(
            painter,
            QRectF(selection.x, selection.y, selection.width, selection.height),
            preferences.capture_border_width,
            mapping.dpr,
            preferences.capture_anchor_display if anchors else 0,
            self._selection_border_color(),
            confirmed=self.session.selection is not None and not self.session._hover_click_pending,
            outline=outline,
        )

    def _paint_polygon_draft(self, painter: QPainter, target_rect: QRectF, source_rect: QRectF) -> None:
        pts = self.session.polygon_points
        if not pts:
            return
        radius = float(getattr(self.session.preferences, "capture_polygon_corner_radius", 5))
        cursor_pt = self.session.cursor
        has_area = len(pts) >= 2 and (len(pts) >= 3 or cursor_pt != pts[-1])
        world_path = build_rounded_polygon_path(
            pts,
            corner_radius=radius if has_area else 0.0,
            closed=has_area,
            preview_point=cursor_pt,
        )
        if world_path.isEmpty():
            return
        local_path = self._local_polygon_path_from_world(world_path)
        if has_area:
            painter.save()
            painter.setClipPath(local_path)
            painter.drawPixmap(target_rect, self._bright_pixmap, source_rect)
            painter.restore()
        mapping = self.frame.mapping
        painter.save()
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.scale(
            mapping.logical.width / max(1, mapping.physical.width),
            mapping.logical.height / max(1, mapping.physical.height),
        )
        painter.translate(-mapping.physical.x, -mapping.physical.y)
        border_col = self._selection_border_color()
        pen = QPen(border_col, max(1.0, self.session.preferences.capture_border_width * mapping.dpr))
        painter.setPen(pen)
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawPath(world_path)
        dot_r = max(3.5, 4.0 * mapping.dpr)
        close_hovered = (
            len(pts) >= 3
            and math.hypot(cursor_pt[0] - pts[0][0], cursor_pt[1] - pts[0][1]) <= CLOSE_FIRST_VERTEX_RADIUS_PX
        )
        for idx, (vx, vy) in enumerate(pts):
            r = dot_r * 1.45 if (idx == 0 and close_hovered) else dot_r
            painter.setPen(QPen(border_col, max(1.2, 1.5 * mapping.dpr)))
            painter.setBrush(QColor("#ffffff"))
            painter.drawEllipse(QPointF(float(vx), float(vy)), r, r)
        painter.restore()

    def _paint_capture_guides(self, painter, selection):
        if not self.session.show_auxiliary:
            return
        mapping = self.frame.mapping
        painter.save()
        painter.scale(
            mapping.logical.width / mapping.physical.width,
            mapping.logical.height / mapping.physical.height,
        )
        painter.translate(-mapping.physical.x, -mapping.physical.y)
        paint_capture_guides(
            painter,
            self.session.bounds,
            self.session.cursor,
            selection,
            self.session.preferences.capture_auxiliary_lines,
            self.session.preferences.capture_border_width,
            self._selection_border_color(),
        )
        painter.restore()

    def paint_magnifier_layers(self, painter):
        selection = self.session.display_selection()
        if selection is None:
            return
        flags = self.session.magnifier_options.content
        if self.session.selection is not None:
            if flags & MagnifierContent.ANNOTATIONS:
                paint_annotation_items(
                    painter,
                    self.session.selection,
                    self.session.visible_annotation_items(),
                    mosaic_provider=self.session.mosaic_source_for_selection,
                    base_image=self.session._clean_selection_image(),
                )
            if flags & MagnifierContent.ANNOTATION_GUIDES:
                self._paint_mosaic_guide(painter)
        if flags & (MagnifierContent.SELECTION_BORDER | MagnifierContent.SELECTION_HANDLES):
            self._paint_selection_frame(
                painter, selection, outline=bool(flags & MagnifierContent.SELECTION_BORDER),
                anchors=bool(flags & MagnifierContent.SELECTION_HANDLES),
            )

    def paintEvent(self, event):
        painter = QPainter(self)
        target_rect = QRectF(self.rect())
        source_rect = QRectF(self._dimmed_pixmap.rect())
        painter.save()
        painter.setClipRect(QRectF(event.rect()))
        painter.drawPixmap(target_rect, self._dimmed_pixmap, source_rect)
        painter.restore()
        selection = self.session.display_selection()
        if selection:
            x, y, width, height = self.frame.mapping.local_rect(selection)
            rect = QRectF(x, y, width, height)
            limit_to_sel = self.session._limit_annotation_to_selection()
            active_items = self.session.visible_annotation_items()
            painter.save()
            if (
                self.session.selection is not None
                and self.session.selection_clip_path is not None
                and selection == self.session.selection
            ):
                world_poly = world_polygon_path_from_local(selection, self.session.selection_clip_path)
                painter.setClipPath(self._local_polygon_path_from_world(world_poly))
            else:
                painter.setClipRect(rect)
            painter.drawPixmap(target_rect, self._bright_pixmap, source_rect)
            has_guides = self.session.has_active_annotation_guides()
            if limit_to_sel and self.session.selection is not None and (active_items or has_guides):
                mapping = self.frame.mapping
                painter.save()
                painter.scale(
                    mapping.logical.width / mapping.physical.width,
                    mapping.logical.height / mapping.physical.height,
                )
                painter.translate(-mapping.physical.x, -mapping.physical.y)
                paint_annotation_items(
                    painter,
                    self.session.selection,
                    active_items,
                    mosaic_provider=self.session.mosaic_source_for_selection,
                    base_image=self.session._clean_selection_image(),
                )
                self._paint_mosaic_guide(painter)
                painter.restore()
            painter.restore()
            if (not limit_to_sel) and self.session.selection is not None and (active_items or has_guides):
                mapping = self.frame.mapping
                painter.save()
                painter.setClipRect(QRectF(event.rect()))
                painter.scale(
                    mapping.logical.width / mapping.physical.width,
                    mapping.logical.height / mapping.physical.height,
                )
                painter.translate(-mapping.physical.x, -mapping.physical.y)
                paint_annotation_items(
                    painter,
                    self.session.selection,
                    active_items,
                    mosaic_provider=self.session.mosaic_source_for_selection,
                    base_image=self.session._clean_selection_image(),
                )
                self._paint_mosaic_guide(painter)
                painter.restore()
            self._paint_capture_guides(painter, selection)
            mapping=self.frame.mapping
            painter.save()
            painter.scale(mapping.logical.width/mapping.physical.width,
                          mapping.logical.height/mapping.physical.height)
            painter.translate(-mapping.physical.x,-mapping.physical.y)
            self._paint_selection_frame(painter, selection)
            painter.restore()
            self.draw_information(painter, self.session.display_information_selection())
            self._paint_qrcode_overlays(painter)
        else:
            if self.session.polygon_mode and self.session.polygon_points:
                self._paint_polygon_draft(painter, target_rect, source_rect)
            self._paint_capture_guides(painter, None)
            self.information_rect = QRectF()
        painter.end()

    def _paint_qrcode_overlays(self, painter: QPainter) -> None:
        items = self._qrcode_overlay_geometries()
        if not items:
            return
        mode = int(getattr(self.session.preferences, "capture_qrcode_detect", 2))
        direct = mode == int(QRCodeDetectMode.DIRECT_CONTENT)
        bounds_local = QRectF(0.0, 0.0, float(max(1, self.width())), float(max(1, self.height())))
        for idx, qr, center_local, _marker, _card in items:
            paint_qrcode_overlay_item(
                painter,
                center_local,
                qr.text,
                bounds_local,
                direct_content=direct,
                hovered=(self.session._hovered_qrcode_index == idx),
            )

    def draw_information(self, painter, selection):
        self.information_rect = self.information_geometry(selection)
        if self.information_rect.isEmpty():
            return
        text = self.session.information_text(selection)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor(46, 46, 46, 225))
        painter.drawRoundedRect(self.information_rect, 16, 16)
        painter.setFont(self._info_font)
        painter.setPen(QColor("white"))
        painter.drawText(self.information_rect.adjusted(12, 0, -12, 0), Qt.AlignmentFlag.AlignCenter, text)

    def information_geometry(self, selection):
        if not self.session.preferences.capture_show_info:
            return QRectF()
        if self.session.information_owner(selection) is not self:
            return QRectF()
        text = self.session.information_text(selection)
        width = min(self._info_metrics.horizontalAdvance(text) + 24, max(1, self.width() - 16))
        x, y = self.frame.mapping.physical_to_local(selection.x, selection.y)
        x = max(8, min(x, self.width() - width - 8))
        _, _, _, selection_height = self.frame.mapping.local_rect(selection)
        below = y + selection_height + 10
        y = y - 42 if y >= 50 else below if below + 32 <= self.height() - 8 else 8
        y = max(8, min(y, self.height() - 40))
        return QRectF(x, y, width, 32)

    def information_hit(self, event):
        return (self.session.selection is not None and not self.session.dragging
                and not self.session.annotation_dragging and
                self.information_geometry(self.session.selection).contains(event.position()))

    def place_information_options(self):
        panel = self.information_options
        anchor = self.information_geometry(self.session.selection)
        if anchor.isEmpty():
            panel.hide()
            return
        panel.adjustSize()
        x = max(0, min(round(anchor.left()), self.width() - panel.width()))
        y = round(anchor.top()) - panel.height() - 4
        if y < 0:
            y = round(anchor.bottom()) + 4
        y = max(0, min(y, self.height() - panel.height()))
        panel.move(x, y)
        panel.raise_()

    def update_information_hover(self, position):
        panel = self.information_options
        was_visible = panel.isVisible()
        if (not self.session.active or self.session.selection is None or self.session.dragging
                or self.session.annotation_dragging or self.session.modal_open):
            panel.hide()
            if was_visible:
                self.place_magnifier()
                self.update()
            return
        anchor = self.information_geometry(self.session.selection)
        keep_open = panel.isVisible() and anchor.united(QRectF(panel.geometry())).contains(position)
        if not anchor.isEmpty() and (anchor.contains(position) or keep_open):
            self.place_information_options()
            panel.show()
        else:
            panel.hide()
        self.place_magnifier()
        if panel.isVisible() != was_visible:
            self.update()

    def mousePressEvent(self, event):
        self._annotation_press = None
        self._annotation_tap = None
        if self.session.modal_open:
            return
        if self.session.text_editor is not None:
            if event.button() == Qt.MouseButton.LeftButton:
                self.session.commit_text_editor()
            elif event.button() == Qt.MouseButton.RightButton:
                self.session.cancel_text_editor()
            return
        if event.button() == Qt.MouseButton.LeftButton:
            if self.information_hit(event):
                self.session.edit_measurements(self)
                return
            qr_idx = self._qrcode_hit_index_at(event.position())
            if qr_idx is not None:
                self.session.copy_qrcode_at(qr_idx)
                return
            self.session.sync_modifiers(event.modifiers())
            point = self.event_physical_point(event)
            if self.session.selection is not None and self.session.active_tool is not None:
                if self.session.selection.contains(point):
                    self._annotation_press = (point, self.session.annotations.items)
                    self.session.begin_annotation(point, owner=self)
                    return
                if self.session.selection_handle(point) is not None:
                    self.session.begin_drag(point, manual=False)
                    return
                if not self.session._limit_annotation_to_selection() and self.session.bounds.contains(point):
                    self.session.begin_annotation(point, owner=self)
                return
            if self.session.selection is not None and self.session.active_tool is None:
                if (
                    self.session.hit_focused_corner_control_point(point)
                    or self.session.hit_arrow_curve_control_point(point) is not None
                    or self.session.hit_eraser_re_edit(point) is not None
                    or self.session.hit_secondary_edit_target(point) is not None
                ):
                    if self.session.begin_annotation(point, owner=self):
                        return
                elif self.session._focused_item_index is not None:
                    self.session._blur_current_new_annotation()
                    self.session._set_focused_item_index(None)
                    self.session.sync_toolbars(reposition=False)
            if self.session.selection is None and self.session.polygon_mode:
                self.session.add_polygon_vertex(point)
                return
            manual = bool(self.session.selection is None and self.session.shift_down)
            self.session.begin_drag(point, manual=manual)
        elif event.button() == Qt.MouseButton.RightButton:
            if self.session.selection is None and self.session.polygon_mode and self.session.polygon_points:
                if len(self.session.polygon_points) >= 3:
                    self.session.finish_polygon_selection()
                else:
                    self.session.reset_polygon_draft()
                return
            if self.session._polyline_points:
                self.session.finish_polyline()
            elif self.session.annotation_dragging:
                self.session.cancel_annotation_drag()
            elif self.session.reset_arrow_curve_at(self.event_physical_point(event)):
                return
            elif self.session.quick_mark_at(self.event_physical_point(event)):
                return
        elif event.button() == Qt.MouseButton.MiddleButton:
            self.session.configured_click(self.event_physical_point(event),self.session.preferences.capture_middle_action)

    def mouseDoubleClickEvent(self, event):
        tap, self._annotation_tap = self._annotation_tap, None
        if not self.session.active or self.session.modal_open or self.session.text_editor is not None:
            return
        if event.button() == Qt.MouseButton.LeftButton:
            if self.information_hit(event):
                self.session.edit_measurements(self)
                return
            point = self.event_physical_point(event)
            if self.session.selection is None and self.session.polygon_mode and self.session.polygon_points:
                self.session.finish_polygon_selection(point)
                return
            if self.session._polyline_points:
                self.session.finish_polyline(point)
                return
            action = self.session.preferences.capture_double_action
            if self.session.selection is not None:
                inside = self.session.selection.contains(point)
                if inside and tap is not None and action != 16:
                    position, items = tap
                    delta = event.position() - position
                    if (
                        items is self.session.annotations.items
                        and max(abs(delta.x()), abs(delta.y()))
                        <= QApplication.styleHints().mouseDoubleClickDistance()
                    ):
                        # Qt delivers the first press and release before the double-click event.
                        self.session.undo_annotation()
                if self.session.edit_arrow_comment_at(point, owner=self):
                    return
                if self.session.edit_text_annotation_at(point, owner=self):
                    return
                if inside and action != 16:
                    self.session.configured_click(point, action)
                    return
            if self.session.active_tool is not None:
                canvas = self.session._annotation_canvas_rect()
                if canvas is not None and canvas.contains(point):
                    self.session.begin_annotation(point, owner=self)
                return
            self.session.configured_click(point, action)

    def _active_tool_cursor(self):
        if self.session.active_tool == "text":
            if self.session.annotation_style.text_mode == "watermark":
                return Qt.CursorShape.PointingHandCursor
            return Qt.CursorShape.IBeamCursor
        if self.session.active_tool == "eraser":
            return Qt.CursorShape.PointingHandCursor
        if self.session.is_auto_mosaic_active():
            if self.session._hovered_auto_mosaic_index is not None:
                return Qt.CursorShape.PointingHandCursor
            return Qt.CursorShape.ArrowCursor
        if self.session.active_tool == "pencil" and self.session.annotation_style.pencil_mode == "pencil":
            ctype = int(getattr(self.session.preferences, "pencil_cursor_type", 3))
            max_pw = int(getattr(self.session.preferences, "max_pencil_width", 50))
            phys_w = self.session.annotation_style.effective_pencil_width(max_pw)
            scale = self.frame.mapping.logical.height / max(1, self.frame.mapping.physical.height)
            logical_w = max(1.0, phys_w * scale)
            color_key = self.session.annotation_style.color.casefold()
            cache_key = (ctype, round(logical_w, 2), color_key)
            if self._pencil_cursor_cache is None or self._pencil_cursor_cache[0] != cache_key:
                self._pencil_cursor_cache = (cache_key, build_pencil_cursor(ctype, logical_w, color_key))
            return self._pencil_cursor_cache[1]
        return build_capture_cross_cursor(getattr(self, "_cross_dpr", 1.0))

    def refresh_canvas_cursor(self, point: tuple[int, int]) -> None:
        if (
            self.session.selection is not None
            and self.session.active_tool is not None
            and (
                self.session.selection.contains(point)
                or (
                    not self.session._limit_annotation_to_selection()
                    and self.session.selection_handle(point) is None
                    and self.session.bounds.contains(point)
                )
            )
        ):
            self.setCursor(self._active_tool_cursor())

    def mouseMoveEvent(self, event):
        self.session.sync_modifiers(event.modifiers())
        point = self.event_physical_point(event)
        if self._annotation_press is not None and point != self._annotation_press[0]:
            self._annotation_press = None
        if self.session.annotation_dragging:
            self.session.update_annotation(point)
            return
        self.update_information_hover(event.position())
        qr_hit = self._qrcode_hit_index_at(event.position())
        if qr_hit != self.session._hovered_qrcode_index:
            self.session._hovered_qrcode_index = qr_hit
            self.session.cursor = point
            for window in self.session.windows:
                window.place_magnifier()
                window.update()
        if qr_hit is not None:
            self.setCursor(Qt.CursorShape.PointingHandCursor)
            return
        hovered_rect = self.session.is_focused_geometry_hovered(point)
        hovered_arrow = self.session.hovered_arrow_index_at(point)
        hovered_am = (
            hit_test_auto_mosaic_candidate(self.session.ensure_auto_mosaic_ready(), point)
            if self.session.is_auto_mosaic_active()
            else None
        )
        if (
            hovered_rect != self.session._last_focused_rect_hovered
            or hovered_arrow != self.session._hovered_arrow_index
            or hovered_am != self.session._hovered_auto_mosaic_index
        ):
            self.session._last_focused_rect_hovered = hovered_rect
            self.session._hovered_arrow_index = hovered_arrow
            self.session._hovered_auto_mosaic_index = hovered_am
            self.session.cursor = point
            for window in self.session.windows:
                window.update()
        elif self.session.focused_rect_annotation() is not None:
            self.session.cursor = point
        if (
            self.session.selection is None
            and self.session.polygon_mode
            and self.session.polygon_points
            and point != self.session.cursor
        ):
            self.session.cursor = point
            for window in self.session.windows:
                window.place_magnifier()
                window.update()
        if self.session.auxiliary_mouse_line_visible() and point != self.session.cursor:
            self.session.cursor = point
            for window in self.session.windows:
                window.place_magnifier()
                window.update()
        if self.information_hit(event):
            self.setCursor(Qt.CursorShape.PointingHandCursor)
            return
        if (
            self.session.hit_focused_corner_control_point(point)
            or self.session.hit_arrow_curve_control_point(point, for_drag=True) is not None
        ):
            self.setCursor(Qt.CursorShape.PointingHandCursor)
            return
        eraser_hit = self.session.hit_eraser_re_edit(point)
        if eraser_hit is not None:
            _, emode = eraser_hit
            ecursor = {
                "corner": Qt.CursorShape.PointingHandCursor,
                "nw": Qt.CursorShape.SizeFDiagCursor,
                "se": Qt.CursorShape.SizeFDiagCursor,
                "ne": Qt.CursorShape.SizeBDiagCursor,
                "sw": Qt.CursorShape.SizeBDiagCursor,
            }.get(emode, Qt.CursorShape.SizeAllCursor)
            self.setCursor(ecursor)
            return
        sec_hit = self.session.hit_secondary_edit_target(point)
        if sec_hit is not None:
            sec_cursor = cursor_for_secondary_handle(sec_hit[1])
            if sec_cursor is not None:
                self.setCursor(sec_cursor)
                return
        if self.session.selection is not None and self.session.active_tool is not None:
            if self.session.selection.contains(point) or (
                not self.session._limit_annotation_to_selection()
                and self.session.selection_handle(point) is None
                and self.session.bounds.contains(point)
            ):
                if (
                    self.session.detector is not None
                    and int(getattr(self.session.preferences, "quick_set_mark_rect", 1)) == 1
                    and self.session.supports_quick_mark_rect()
                ):
                    self.session.detector.request(point)
                self.setCursor(self._active_tool_cursor())
                return
        handle = self.session.selection_handle(point)
        shape = {"nw": Qt.CursorShape.SizeFDiagCursor, "se": Qt.CursorShape.SizeFDiagCursor,
                 "ne": Qt.CursorShape.SizeBDiagCursor, "sw": Qt.CursorShape.SizeBDiagCursor,
                 "n": Qt.CursorShape.SizeVerCursor, "s": Qt.CursorShape.SizeVerCursor,
                 "w": Qt.CursorShape.SizeHorCursor, "e": Qt.CursorShape.SizeHorCursor}.get(handle)
        if shape is None:
            if self.session.selection and self.session.active_tool is None and self.session.selection.contains(point):
                shape = Qt.CursorShape.SizeAllCursor
            else:
                shape = build_capture_cross_cursor(getattr(self, "_cross_dpr", 1.0))
        self.setCursor(shape)

    def mouseReleaseEvent(self, event):
        if event.button() == Qt.MouseButton.LeftButton:
            press, self._annotation_press = self._annotation_press, None
            point = self.event_physical_point(event)
            was_annotating = self.session.annotation_dragging
            if was_annotating:
                self.session.sync_modifiers(event.modifiers())
                self.session.end_annotation(point)
            if press is not None and point == press[0] and self.session.annotations.items is not press[1]:
                self._annotation_tap = (event.position(), self.session.annotations.items)
            if was_annotating:
                return
        if self.session.dragging and not self.session._external_drag_release and event.button() in (
            Qt.MouseButton.LeftButton,
            self.session._active_drag_button,
        ):
            self.session.sync_modifiers(event.modifiers())
            self.session.end_drag(self.event_physical_point(event))

    def wheelEvent(self, event):
        if (not self.session.active or self.session.modal_open
                or self.session.text_editor is not None
                or self.session.dragging or self.session.annotation_dragging):
            return
        if event.phase() == Qt.ScrollPhase.ScrollMomentum:
            event.accept()
            return
        if self.cursor_over_overlay_ui(event.position()):
            return
        angle = event.angleDelta()
        delta = angle.y() if abs(angle.y()) >= abs(angle.x()) else angle.x()
        if delta == 0:
            return
        self.session.handle_wheel(self.event_physical_point(event), delta)
        event.accept()

    def _dispatch_configured_builtin_shortcut(self, action_id: str | None) -> bool:
        if not action_id:
            return False
        s = self.session
        commit_map = {
            "capture.copy": "copy",
            "capture.save": "save",
            "capture.quick_save": "quick_save",
            "capture.pin": "pin",
            "capture.translate": "translate",
            "capture.long": "long_shot",
            "capture.record": "record",
            "capture.window_pin": "win_pin",
            "capture.print": "print",
            "capture.ocr_copy": "ocr",
            "capture.document": "ocr_doc",
            "capture.table": "ocr_table",
            "capture.formula": "latex_ocr",
        }
        if action_id in commit_map:
            s.reset_modifiers()
            s.commit(commit_map[action_id])
            return True
        if action_id == "capture.confirm":
            s.reset_modifiers()
            if s.selection is None and s.polygon_mode and len(s.polygon_points) >= 3:
                s.finish_polygon_selection()
            else:
                s.commit("copy")
            return True
        if action_id == "capture.full":
            s.reset_modifiers()
            s.select_screen()
            return True
        if action_id == "capture.polygon":
            if s.selection is None and not s.dragging and not s.annotation_dragging:
                s.reset_modifiers()
                s.set_polygon_mode(not s.polygon_mode)
                return True
            return False
        if action_id == "capture.history_area_prev":
            s.reset_modifiers()
            s.step_history_area(-1)
            return True
        if action_id == "capture.history_area_next":
            s.reset_modifiers()
            s.step_history_area(1)
            return True
        if action_id == "capture.history_image_prev":
            s.reset_modifiers()
            s.step_history_screenshot(-1)
            return True
        if action_id == "capture.history_image_next":
            s.reset_modifiers()
            s.step_history_screenshot(1)
            return True
        if action_id == "capture.color":
            s.reset_modifiers()
            s.copy_color()
            return True
        if action_id == "capture.coords":
            s.reset_modifiers()
            s.switch_coordinate_mode()
            return True
        if action_id == "capture.qrcode":
            s.reset_modifiers()
            s.toggle_qrcode_layer()
            return True
        if action_id == "capture.toggle_toolbar":
            if s.selection is not None and not s.dragging and not s.annotation_dragging:
                s.reset_modifiers()
                s.toggle_toolbar()
                return True
            return False
        if action_id == "marks.undo":
            s.reset_modifiers()
            s.undo_annotation()
            return True
        if action_id == "marks.redo":
            s.reset_modifiers()
            s.redo_annotation()
            return True
        if action_id == "marks.clear":
            s.reset_modifiers()
            s.clear_annotations()
            return True
        if action_id == "marks.watermark" and s.selection is not None:
            s.reset_modifiers()
            s.trigger_watermark_shortcut()
            return True
        if action_id == "marks.mosaic_auto" and s.selection is not None:
            s.reset_modifiers()
            s.trigger_auto_mosaic_shortcut()
            return True
        mark_digits = {
            "marks.geometry": 1,
            "marks.line": 2,
            "marks.arrow": 3,
            "marks.serial": 4,
            "marks.pencil": 5,
            "marks.marker": 6,
            "marks.mosaic": 7,
            "marks.text": 8,
            "marks.eraser": 9,
            "marks.spotlight": 0,
        }
        if action_id in mark_digits and s.selection is not None:
            s.reset_modifiers()
            s.trigger_tool_shortcut(mark_digits[action_id])
            return True
        for prefix, mode in (("capture.move_", "move"), ("capture.shrink_", "shrink"), ("capture.expand_", "expand")):
            if action_id.startswith(prefix):
                dir_name = action_id[len(prefix):]
                delta = {"left": (-1, 0), "right": (1, 0), "up": (0, -1), "down": (0, 1)}.get(dir_name)
                if delta is not None:
                    s.reset_modifiers()
                    s.nudge(delta[0], delta[1], mode)
                    return True
        return False

    def keyPressEvent(self, event):
        if self.session.text_editor is not None:
            if event.key() == Qt.Key.Key_Escape:
                self.session.cancel_text_editor()
                event.accept()
            return
        mix_keypad = bool(getattr(self.session.preferences, "shortcuts_mix_keypad", True))
        key, mods, blocked_keypad = normalize_builtin_key_event(
            event.key(),
            event.modifiers(),
            mix_keypad=mix_keypad,
        )
        if blocked_keypad:
            super().keyPressEvent(event)
            return
        if key == Qt.Key.Key_Shift:
            if not event.isAutoRepeat():
                self.session._shift_tap_armed = (
                    not self.session.dragging
                    and not self.session.annotation_dragging
                    and not self.session.modal_open
                )
                self.session.set_modifier("shift", True)
            event.accept()
            return
        if key == Qt.Key.Key_Alt:
            self.session._shift_tap_armed = False
            if not event.isAutoRepeat():
                self.session.set_modifier("alt", True)
                non_alt_mods = mods & (
                    Qt.KeyboardModifier.ControlModifier | Qt.KeyboardModifier.ShiftModifier
                )
                if (
                    not non_alt_mods
                    and not self.session.dragging
                    and not self.session.annotation_dragging
                    and time.monotonic() >= self.session._alt_ignore_until
                ):
                    self.session.toggle_auxiliary()
            event.accept()
            return
        self.session._shift_tap_armed = False
        if key == Qt.Key.Key_Space:
            if event.isAutoRepeat():
                event.accept()
                return
            if self.session.modal_open or self.session.annotation_dragging:
                return
            if self.session.dragging:
                self.session.set_modifier("space", True)
            elif self.session.selection is not None:
                self.session.reset_modifiers()
                self.session.toggle_toolbar()
            event.accept()
            return
        ctrl = bool(mods & Qt.KeyboardModifier.ControlModifier)
        shift = bool(mods & Qt.KeyboardModifier.ShiftModifier)
        if key == Qt.Key.Key_Escape:
            if self.session.annotation_dragging:
                self.session.cancel_annotation_drag()
            elif self.session.selection is None and self.session.polygon_points:
                self.session.reset_polygon_draft()
            else:
                self.session.request_close_by_key(owner=self)
            event.accept()
            return
        if self.session.modal_open:
            return
        if key == Qt.Key.Key_Backspace and self.session.selection is None and self.session.polygon_mode and self.session.polygon_points:
            self.session.reset_modifiers()
            self.session.undo_polygon_vertex()
            event.accept()
            return
        if (
            key in (Qt.Key.Key_Delete, Qt.Key.Key_Backspace)
            and not ctrl
            and not shift
            and not bool(mods & Qt.KeyboardModifier.AltModifier)
            and self.session.selection is not None
        ):
            self.session.reset_modifiers()
            if self.session.delete_focused_annotation():
                event.accept()
                return
        raw_overrides = str(getattr(self.session.preferences, "builtin_shortcut_overrides", ""))
        if raw_overrides.strip():
            matched_id = match_builtin_shortcut("capture", event.key(), event.modifiers(), self.session.preferences)
            if self._dispatch_configured_builtin_shortcut(matched_id):
                event.accept()
                return
            if matched_id is None:
                portable = portable_shortcut_from_event(event.key(), event.modifiers(), mix_keypad=mix_keypad)
                if portable and any(
                    item.default == portable and "capture" in item.windows
                    for item in BUILTIN_BY_ID.values()
                ):
                    event.accept()
                    return
        if (
            key == Qt.Key.Key_G
            and not ctrl
            and not bool(mods & Qt.KeyboardModifier.AltModifier)
            and self.session.selection is None
            and not self.session.dragging
            and not self.session.annotation_dragging
        ):
            self.session.reset_modifiers()
            self.session.set_polygon_mode(not self.session.polygon_mode)
            event.accept()
            return
        shift_digit = _shift_digit_from_event(event)
        if shift_digit is not None and self.session.selection is not None:
            self.session.trigger_tool_shortcut(shift_digit)
            event.accept()
            return
        if (
            key == Qt.Key.Key_J
            and shift
            and not ctrl
            and not bool(mods & Qt.KeyboardModifier.AltModifier)
            and self.session.selection is not None
        ):
            self.session.reset_modifiers()
            self.session.trigger_watermark_shortcut()
            event.accept()
            return
        if (
            key == Qt.Key.Key_S
            and shift
            and not ctrl
            and not bool(mods & Qt.KeyboardModifier.AltModifier)
            and self.session.selection is not None
        ):
            self.session.reset_modifiers()
            self.session.trigger_auto_mosaic_shortcut()
            event.accept()
            return
        if key == Qt.Key.Key_Z and ctrl and shift:
            self.session.reset_modifiers()
            self.session.clear_annotations()
            event.accept()
            return
        if key == Qt.Key.Key_Z and ctrl:
            self.session.reset_modifiers()
            self.session.undo_annotation()
            event.accept()
            return
        if key == Qt.Key.Key_Y and ctrl and not shift:
            self.session.reset_modifiers()
            self.session.redo_annotation()
            event.accept()
            return
        if key == Qt.Key.Key_T and ctrl and shift:
            self.session.reset_modifiers()
            self.session.commit("translate")
            event.accept()
            return
        if key == Qt.Key.Key_T and ctrl:
            self.session.reset_modifiers()
            self.session.commit("pin")
        elif key == Qt.Key.Key_A and ctrl:
            self.session.reset_modifiers()
            self.session.select_screen()
        elif key in (Qt.Key.Key_Left, Qt.Key.Key_Right, Qt.Key.Key_Up, Qt.Key.Key_Down):
            dx, dy = {Qt.Key.Key_Left: (-1, 0), Qt.Key.Key_Right: (1, 0),
                      Qt.Key.Key_Up: (0, -1), Qt.Key.Key_Down: (0, 1)}[key]
            mode = "expand" if ctrl else "shrink" if shift else "move"
            self.session.reset_modifiers()
            self.session.nudge(dx, dy, mode)
        elif key in (Qt.Key.Key_Enter, Qt.Key.Key_Return):
            self.session.reset_modifiers()
            if self.session.selection is None and self.session.polygon_mode and len(self.session.polygon_points) >= 3:
                self.session.finish_polygon_selection()
            else:
                self.session.commit("copy")
        elif key == Qt.Key.Key_C and ctrl:
            self.session.reset_modifiers()
            self.session.commit("copy")
        elif key == Qt.Key.Key_S and ctrl:
            self.session.reset_modifiers()
            self.session.commit("save")
        elif key == Qt.Key.Key_R and not ctrl and not bool(mods & Qt.KeyboardModifier.AltModifier):
            self.session.reset_modifiers()
            self.session.step_history_area(1 if shift else -1)
            event.accept()
        elif key in (Qt.Key.Key_PageUp, Qt.Key.Key_PageDown) and not ctrl and not bool(mods & Qt.KeyboardModifier.AltModifier):
            self.session.reset_modifiers()
            self.session.step_history_screenshot(-1 if key == Qt.Key.Key_PageUp else 1)
            event.accept()
        elif key == Qt.Key.Key_C and not mods:
            self.session.reset_modifiers()
            self.session.copy_color()
        elif key == Qt.Key.Key_P and not mods:
            self.session.reset_modifiers()
            self.session.switch_coordinate_mode()
        elif key == Qt.Key.Key_L and not mods:
            self.session.reset_modifiers()
            self.session.commit("long_shot")
            event.accept()
        elif key == Qt.Key.Key_V and not mods:
            self.session.reset_modifiers()
            self.session.commit("record")
            event.accept()
        elif key == Qt.Key.Key_W and not mods:
            self.session.reset_modifiers()
            self.session.commit("win_pin")
            event.accept()
        else:
            super().keyPressEvent(event)

    def keyReleaseEvent(self, event):
        key = event.key()
        if key == Qt.Key.Key_Shift and not event.isAutoRepeat():
            armed = (
                self.session._shift_tap_armed
                and not self.session.dragging
                and not self.session.annotation_dragging
            )
            self.session._shift_tap_armed = False
            self.session.set_modifier("shift", False)
            if armed:
                self.session.switch_color_format()
            event.accept()
            return
        if key == Qt.Key.Key_Alt and not event.isAutoRepeat():
            self.session.set_modifier("alt", False)
            event.accept()
            return
        if key == Qt.Key.Key_Space and not event.isAutoRepeat():
            self.session.set_modifier("space", False)
            event.accept()
            return
        super().keyReleaseEvent(event)

    def closeEvent(self, event):
        if self.session.active:
            self.session.cancel()
        event.accept()
