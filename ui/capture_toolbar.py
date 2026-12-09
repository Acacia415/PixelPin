"""Shared screenshot toolbar (Layer 0) and expandable annotation property SubBar (Layer 1)."""
from __future__ import annotations

from dataclasses import replace
from pathlib import Path

from PySide6.QtCore import QPoint, QPointF, QRectF, QSize, Qt, Signal
from PySide6.QtGui import QColor, QFontDatabase, QIcon, QPainter, QPainterPath, QPen, QPixmap, QPolygonF
from PySide6.QtWidgets import (
    QAbstractButton,
    QApplication,
    QComboBox,
    QGridLayout,
    QHBoxLayout,
    QLabel,
    QLayout,
    QPushButton,
    QSlider,
    QSpinBox,
    QVBoxLayout,
    QWidget,
)

from core.annotations import (
    ANNOTATION_COLORS,
    DEFAULT_MARK_TOOLBAR_BUTTONS,
    MAX_TEXT_FONT_SIZE,
    MIN_TEXT_FONT_SIZE,
    SPOTLIGHT_MAGNIFICATION_CHOICES,
    TOOL_SLOTS,
    AnnotationStyle,
    parse_mark_toolbar_buttons,
    parse_mark_toolbar_columns,
)
from core.auto_mosaic import (
    MAX_AUTO_MOSAIC_BLUR,
    MAX_AUTO_MOSAIC_PIXELATE,
    MIN_AUTO_MOSAIC_BLUR,
    MIN_AUTO_MOSAIC_PIXELATE,
    AutoMosaicState,
)
from core.watermark import (
    MAX_WATERMARK_FONT_SIZE,
    MAX_WATERMARK_GAP,
    MAX_WATERMARK_OPACITY,
    MIN_WATERMARK_FONT_SIZE,
    MIN_WATERMARK_GAP,
    MIN_WATERMARK_OPACITY,
    WATERMARK_POSITION_CHOICES,
    WatermarkState,
)
from core.capture_function_buttons import (
    CAPTURE_FUNCTION_SPECS,
    DEFAULT_CAPTURE_FUNCTION_BUTTONS,
    partition_capture_function_buttons,
)
from ui.glass import paint_frosted_overlay_panel
from ui.theme import VALID_TOOLBAR_ICON_SIZES, label_font, toolbar_icon_scale
from ui.toolbar_grip import ToolbarGrip

ACCENT_BLUE = "#1677ff"
TEXT_SIZE_PRESETS: tuple[int, ...] = (12, 14, 16, 18, 20, 22, 24, 28, 32, 36, 42, 48, 56, 64, 72, 96, 120)
_SUBBAR_COMBO_STYLE = (
    "QComboBox {"
    " background: #ffffff; color: #303133; border: 1px solid #e5e7eb;"
    " border-radius: 5px; padding: 1px 18px 1px 7px;"
    "}"
    "QComboBox:hover { background: #f8fbff; border-color: #bfd7ff; }"
    "QComboBox::drop-down { subcontrol-origin: padding; subcontrol-position: top right; width: 16px; border: 0; }"
    f'QComboBox::down-arrow {{ image: url("{(Path(__file__).parent / "icons" / "spin-down.svg").as_posix()}"); width: 8px; height: 5px; }}'
    "QComboBox QAbstractItemView {"
    " background: #ffffff; color: #303133; border: 1px solid #dcdfe6; border-radius: 5px;"
    " selection-background-color: #e8f2ff; selection-color: #1677ff; outline: 0; padding: 2px;"
    "}"
)


def _resolve_widget_glass_effect(widget: QWidget) -> str:
    cur: QWidget | None = widget
    while cur is not None:
        session = getattr(cur, "session", None)
        if session is not None:
            settings = getattr(session, "preferences", None) or getattr(session, "settings", None)
            if settings is not None and hasattr(settings, "glass_effect"):
                return str(getattr(settings, "glass_effect", "liquid"))
        pin = getattr(cur, "pin", None)
        if pin is not None:
            prefs = getattr(pin, "preferences", None)
            if prefs is not None and hasattr(prefs, "glass_effect"):
                return str(getattr(prefs, "glass_effect", "liquid"))
        cur = cur.parentWidget()
    return "liquid"


class _ToolbarDivider(QWidget):
    def __init__(self, parent: QWidget, *, base_height: int = 34) -> None:
        super().__init__(parent)
        self._base_height = base_height
        self._scale = 1.0
        self.setFixedSize(9, base_height)
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)

    def set_icon_scale(self, scale: float) -> None:
        self._scale = float(scale)
        self.setFixedSize(max(5, round(9 * self._scale)), round(self._base_height * self._scale))
        self.update()

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        painter.setPen(QPen(QColor("#e4e6eb"), 1))
        x = self.width() // 2
        pad = round((8 if self._base_height >= 30 else 5) * self._scale)
        painter.drawLine(x, pad, x, max(pad, self.height() - pad))
        painter.end()


_MAIN_ACTION_AREA = 0x100


def _paint_main_bar_button_feedback(painter: QPainter, button: QAbstractButton) -> None:
    if not button.isEnabled() or not (button.isDown() or button.underMouse()):
        return
    painter.setPen(Qt.PenStyle.NoPen)
    painter.setBrush(QColor(36, 36, 36, 18 if button.isDown() else 10))
    painter.drawRoundedRect(QRectF(button.rect()).adjusted(2, 2, -2, -2), 5, 5)


class CaptureActionButton(QAbstractButton):
    def __init__(self, action: str, label: str, hint: str, parent: QWidget) -> None:
        super().__init__(parent)
        self.action = action
        self._scale = 1.0
        self._active = False
        self.setObjectName(f"capture_{action}")
        self.setAccessibleName(label)
        self.setToolTip(f"{label}  {hint}" if hint else label)
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.ArrowCursor)
        self.setFixedSize(35, 34)

    def set_icon_scale(self, scale: float) -> None:
        self._scale = float(scale)
        self.setFixedSize(round(35 * self._scale), round(34 * self._scale))
        self.update()

    @property
    def active(self) -> bool:
        return self._active

    def set_active(self, active: bool) -> None:
        active = bool(active)
        if self._active != active:
            self._active = active
            self.update()

    def enterEvent(self, event) -> None:
        self.update()
        super().enterEvent(event)

    def leaveEvent(self, event) -> None:
        self.update()
        super().leaveEvent(event)

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        enabled = self.isEnabled()
        in_main_bar = self.property("BtnActionArea") == _MAIN_ACTION_AREA
        if in_main_bar:
            _paint_main_bar_button_feedback(painter, self)
        else:
            background = QColor("#ffffff")
            if enabled:
                if self._active:
                    background = QColor("#e8f2ff")
                elif self.isDown():
                    background = QColor("#dedede")
                elif self.underMouse():
                    background = QColor("#f0f0f0")
            painter.setPen(QPen(QColor("#bfd7ff"), 1) if (enabled and self._active) else Qt.PenStyle.NoPen)
            painter.setBrush(background)
            painter.drawRoundedRect(QRectF(self.rect()).adjusted(2, 2, -2, -2), 5, 5)
        icon_span = 18.0 * self._scale
        painter.translate((self.width() - icon_span) / 2.0, (self.height() - icon_span) / 2.0)
        if self._scale != 1.0:
            painter.scale(self._scale, self._scale)
        fg = QColor(ACCENT_BLUE) if (enabled and self._active) else (QColor("#242424") if enabled else QColor("#c0c4cc"))
        painter.setPen(
            QPen(fg, 1.6, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
        )
        painter.setBrush(Qt.BrushStyle.NoBrush)
        if self.action == "pin":
            painter.translate(9, 9)
            painter.rotate(40)
            painter.translate(-9, -9)
            path = QPainterPath(QPointF(5, 2))
            for x, y in ((13, 2), (12, 7), (15, 11), (3, 11), (6, 7), (5, 2)):
                path.lineTo(x, y)
            painter.drawPath(path)
            painter.drawLine(QPointF(9, 11), QPointF(9, 17))
        elif self.action == "save":
            painter.drawLine(QPointF(9, 1.5), QPointF(9, 12))
            painter.drawLine(QPointF(5, 8), QPointF(9, 12))
            painter.drawLine(QPointF(9, 12), QPointF(13, 8))
            path = QPainterPath(QPointF(2, 11))
            path.lineTo(2, 16)
            path.lineTo(16, 16)
            path.lineTo(16, 11)
            painter.drawPath(path)
        elif self.action == "cancel":
            painter.drawLine(QPointF(4, 4), QPointF(14, 14))
            painter.drawLine(QPointF(14, 4), QPointF(4, 14))
        elif self.action == "copy":
            if in_main_bar:
                # Leave the overlapping part open so the glass shows through both sheets.
                back_sheet = QPainterPath(QPointF(6, 6))
                back_sheet.lineTo(6, 3)
                back_sheet.quadTo(6, 2, 7, 2)
                back_sheet.lineTo(15, 2)
                back_sheet.quadTo(16, 2, 16, 3)
                back_sheet.lineTo(16, 11)
                back_sheet.quadTo(16, 12, 15, 12)
                back_sheet.lineTo(12, 12)
                painter.drawPath(back_sheet)
            else:
                painter.drawRoundedRect(QRectF(6, 2, 10, 10), 1, 1)
                painter.setBrush(background)
            painter.drawRoundedRect(QRectF(2, 6, 10, 10), 1, 1)
        elif self.action == "translate":
            # Crisp bilingual "文 / A" vector icon (REA 0x140002290 translate slot before pin)
            painter.drawLine(QPointF(5.5, 2.0), QPointF(5.5, 3.6))
            painter.drawLine(QPointF(1.8, 3.8), QPointF(9.4, 3.8))
            painter.drawLine(QPointF(7.8, 3.8), QPointF(2.4, 9.8))
            painter.drawLine(QPointF(3.3, 5.2), QPointF(8.6, 9.8))
            painter.drawLine(QPointF(13.0, 8.2), QPointF(9.8, 16.0))
            painter.drawLine(QPointF(13.0, 8.2), QPointF(16.2, 16.0))
            painter.drawLine(QPointF(10.8, 13.6), QPointF(15.2, 13.6))
        elif self.action == "long_shot":
            painter.drawRoundedRect(QRectF(3.5, 1.8, 11.0, 14.4), 1.5, 1.5)
            painter.drawLine(QPointF(6.0, 5.2), QPointF(12.0, 5.2))
            painter.drawLine(QPointF(9.0, 7.6), QPointF(9.0, 13.6))
            painter.drawLine(QPointF(6.6, 11.2), QPointF(9.0, 13.6))
            painter.drawLine(QPointF(11.4, 11.2), QPointF(9.0, 13.6))
        elif self.action == "record":
            painter.drawRoundedRect(QRectF(2.0, 4.5, 9.8, 9.0), 1.5, 1.5)
            path = QPainterPath(QPointF(11.8, 7.2))
            path.lineTo(16.2, 4.8)
            path.lineTo(16.2, 13.2)
            path.lineTo(11.8, 10.8)
            path.closeSubpath()
            painter.drawPath(path)
        elif self.action == "record_start":
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(QColor("#dc2626") if enabled else fg)
            painter.drawEllipse(QRectF(3, 3, 12, 12))
        elif self.action == "stop":
            painter.drawRoundedRect(QRectF(4, 4, 10, 10), 1, 1)
        elif self.action == "play":
            painter.drawPolygon(QPolygonF([QPointF(5, 3), QPointF(14, 9), QPointF(5, 15)]))
        elif self.action == "pause":
            for x in (6, 12):
                painter.drawLine(QPointF(x, 4), QPointF(x, 14))
        elif self.action == "keyboard":
            painter.drawRoundedRect(QRectF(1.5, 4, 15, 10), 2, 2)
            for y in (7, 10):
                for x in (5, 9, 13):
                    painter.drawPoint(QPointF(x, y))
        elif self.action == "speaker":
            points = [(2, 6), (5, 6), (9, 3), (9, 15), (5, 12), (2, 12)]
            painter.drawPolygon(QPolygonF([QPointF(x, y) for x, y in points]))
            painter.drawArc(QRectF(7, 4, 9, 10), -60 * 16, 120 * 16)
        elif self.action == "mic":
            painter.drawRoundedRect(QRectF(6, 2, 6, 10), 3, 3)
            painter.drawArc(QRectF(3, 4, 12, 11), 180 * 16, 180 * 16)
            painter.drawLine(QPointF(9, 15), QPointF(9, 17))
        elif self.action == "camera":
            painter.drawRoundedRect(QRectF(2, 5, 14, 10), 2, 2)
            painter.drawEllipse(QRectF(6, 7, 6, 6))
            painter.drawLine(QPointF(6, 3), QPointF(10, 3))
        elif self.action == "crop":
            for points in (((5, 2), (5, 13), (16, 13)), ((2, 5), (13, 5), (13, 16))):
                painter.drawPolyline(QPolygonF([QPointF(x, y) for x, y in points]))
        elif self.action in ("refresh", "rotate_ccw"):
            if self.action == "rotate_ccw":
                painter.translate(18, 0)
                painter.scale(-1, 1)
            painter.drawArc(QRectF(3.5, 3.5, 11, 11), 5 * 16, 300 * 16)
            painter.drawPolyline(QPolygonF([QPointF(14.5, 10), QPointF(14.5, 5), QPointF(10, 5)]))
        elif self.action in ("crop_horizontal", "crop_vertical", "flip_horizontal", "flip_vertical"):
            if self.action in ("crop_horizontal", "flip_vertical"):
                painter.translate(9, 9)
                painter.rotate(90)
                painter.translate(-9, -9)
            if self.action.startswith("crop"):
                painter.drawRect(QRectF(2.5, 3.5, 13, 11))
                for x in (6.5, 11.5):
                    painter.drawLine(QPointF(x, 4), QPointF(x, 14))
            else:
                painter.drawLine(QPointF(9, 2), QPointF(9, 16))
                for x, direction in ((3.0, 1), (15.0, -1)):
                    painter.drawPolygon(QPolygonF([QPointF(x, 5), QPointF(x, 13), QPointF(x + 3 * direction, 9)]))
        elif self.action == "resize":
            painter.drawPolyline(QPolygonF([QPointF(3, 8), QPointF(3, 3), QPointF(8, 3)]))
            painter.drawPolyline(QPolygonF([QPointF(10, 15), QPointF(15, 15), QPointF(15, 10)]))
            painter.drawLine(QPointF(3, 3), QPointF(15, 15))
        elif self.action == "padding":
            painter.drawRect(QRectF(2.5, 2.5, 13, 13))
            painter.drawRect(QRectF(6.5, 6.5, 5, 5))
        elif self.action == "find":
            painter.drawEllipse(QRectF(2.5, 2.5, 9.5, 9.5))
            painter.drawLine(QPointF(11, 11), QPointF(16, 16))
        elif self.action in ("undo", "redo"):
            if self.action == "redo":
                painter.translate(18, 0)
                painter.scale(-1, 1)
            painter.drawLine(QPointF(7.5, 4.2), QPointF(3.8, 7.5))
            painter.drawLine(QPointF(3.8, 7.5), QPointF(7.5, 10.8))
            path = QPainterPath(QPointF(4.2, 7.5))
            path.lineTo(10.8, 7.5)
            path.arcTo(QRectF(7.2, 7.5, 7.2, 7.0), 90, -180)
            path.lineTo(5.5, 14.5)
            painter.drawPath(path)
        elif self.action == "qrcode":
            painter.drawRect(QRectF(2.5, 2.5, 5.2, 5.2))
            painter.drawRect(QRectF(10.3, 2.5, 5.2, 5.2))
            painter.drawRect(QRectF(2.5, 10.3, 5.2, 5.2))
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(fg)
            painter.drawRect(QRectF(10.3, 10.3, 2.4, 2.4))
            painter.drawRect(QRectF(13.1, 13.1, 2.4, 2.4))
        elif self.action == "ocr":
            for x, y, dx, dy in (
                (2.5, 2.5, 3.2, 3.2),
                (15.5, 2.5, -3.2, 3.2),
                (2.5, 15.5, 3.2, -3.2),
                (15.5, 15.5, -3.2, -3.2),
            ):
                painter.drawLine(QPointF(x, y), QPointF(x + dx, y))
                painter.drawLine(QPointF(x, y), QPointF(x, y + dy))
            painter.drawLine(QPointF(9.0, 5.2), QPointF(6.0, 12.8))
            painter.drawLine(QPointF(9.0, 5.2), QPointF(12.0, 12.8))
            painter.drawLine(QPointF(7.1, 10.6), QPointF(10.9, 10.6))
        elif self.action == "quick_save":
            path = QPainterPath(QPointF(10.2, 2.0))
            path.lineTo(5.2, 9.2)
            path.lineTo(9.0, 9.2)
            path.lineTo(7.8, 15.8)
            path.lineTo(12.8, 8.6)
            path.lineTo(9.0, 8.6)
            path.closeSubpath()
            painter.drawPath(path)
        elif self.action == "win_pin":
            painter.drawRoundedRect(QRectF(2.2, 3.0, 13.6, 12.0), 1.5, 1.5)
            painter.drawLine(QPointF(2.2, 6.4), QPointF(15.8, 6.4))
            painter.drawRect(QRectF(8.2, 8.2, 5.4, 4.6))
        elif self.action == "ocr_doc":
            painter.drawRoundedRect(QRectF(3.5, 2.0, 11.0, 14.0), 1.4, 1.4)
            painter.drawLine(QPointF(6.0, 6.0), QPointF(12.0, 6.0))
            painter.drawLine(QPointF(6.0, 9.2), QPointF(12.0, 9.2))
            painter.drawLine(QPointF(6.0, 12.4), QPointF(10.2, 12.4))
        elif self.action == "ocr_table":
            painter.drawRoundedRect(QRectF(2.4, 3.0, 13.2, 12.0), 1.2, 1.2)
            painter.drawLine(QPointF(2.4, 7.0), QPointF(15.6, 7.0))
            painter.drawLine(QPointF(2.4, 11.0), QPointF(15.6, 11.0))
            painter.drawLine(QPointF(7.2, 3.0), QPointF(7.2, 15.0))
        elif self.action == "latex_ocr":
            path = QPainterPath(QPointF(13.5, 3.2))
            path.lineTo(4.8, 3.2)
            path.lineTo(9.4, 9.0)
            path.lineTo(4.8, 14.8)
            path.lineTo(13.5, 14.8)
            painter.drawPath(path)
        elif self.action == "print":
            painter.drawRect(QRectF(5.0, 2.2, 8.0, 4.0))
            painter.drawRoundedRect(QRectF(2.4, 6.2, 13.2, 6.2), 1.4, 1.4)
            painter.drawRect(QRectF(5.0, 10.6, 8.0, 5.0))
        elif self.action == "image_edit":
            painter.drawRoundedRect(QRectF(2.8, 2.5, 12.4, 13.0), 1.4, 1.4)
            painter.drawLine(QPointF(2.8, 6.8), QPointF(15.2, 6.8))
            painter.drawLine(QPointF(2.8, 11.2), QPointF(15.2, 11.2))
            painter.drawLine(QPointF(6.2, 9.0), QPointF(11.8, 9.0))
        elif self.action == "more":
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(fg)
            for cx in (4.5, 9.0, 13.5):
                painter.drawEllipse(QPointF(cx, 9.0), 1.4, 1.4)
        elif self.action == "done":
            check_color = QColor("#16a34a") if enabled else fg
            painter.setPen(
                QPen(check_color, 1.9, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
            )
            path = QPainterPath(QPointF(3.2, 9.4))
            path.lineTo(7.4, 13.6)
            path.lineTo(14.8, 5.2)
            painter.drawPath(path)
        painter.end()


def render_capture_action_pixmap(action: str, size: int = 20, *, transparent: bool = False) -> QPixmap:
    """Render crisp vector glyph for a screenshot function action (`ActionIcon` in `EditButtonsDialog`)."""
    span = max(16, int(size))
    probe_host = QWidget()
    btn = CaptureActionButton(action, "", "", probe_host)
    btn.resize(span + 8, span + 8)
    full = QPixmap(btn.size())
    full.fill(Qt.GlobalColor.transparent)
    if transparent:
        btn.setProperty("BtnActionArea", _MAIN_ACTION_AREA)
        btn.render(full, QPoint(), renderFlags=QWidget.RenderFlag.DrawChildren)
    else:
        btn.render(full)
    probe_host.deleteLater()
    if transparent:
        return full.copy((full.width() - span) // 2, (full.height() - span) // 2, span, span)
    # Crop inner icon region cleanly so editor rows have transparent icon backgrounds
    inset = 4
    return full.copy(inset, inset, span, span)


def set_capture_button_icon(button: QAbstractButton, action: str, label: str, *, tooltip: str = "") -> None:
    button.setText("")
    button.setAccessibleName(label)
    button.setToolTip(tooltip or label)
    button.setIcon(QIcon(render_capture_action_pixmap(action, transparent=True)))
    button.setIconSize(QSize(20, 20))


def capture_icon_button(action: str, label: str, parent=None, *, tooltip: str = "") -> QPushButton:
    button = QPushButton(parent)
    set_capture_button_icon(button, action, label, tooltip=tooltip)
    return button


def render_annotation_tool_pixmap(
    slot: str,
    size: int = 20,
    *,
    style: AnnotationStyle | None = None,
) -> QPixmap:
    """Render crisp vector glyph for an annotation tool slot (`EditItemColumn` / `RecycleColumn`)."""
    span = max(16, int(size))
    probe_host = QWidget()
    btn = AnnotationToolButton(slot, "", "", False, probe_host)
    if style is not None:
        btn.set_annotation_style(style)
    btn.resize(span + 8, span + 8)
    full = QPixmap(btn.size())
    full.fill(Qt.GlobalColor.transparent)
    btn.render(full)
    probe_host.deleteLater()
    inset = 4
    return full.copy(inset, inset, span, span)


class AnnotationToolButton(QAbstractButton):
    submode_cycle_requested = Signal(str)

    def __init__(
        self,
        slot: str,
        label: str,
        hint: str,
        has_caret: bool,
        parent: QWidget,
        *,
        main_bar_style: bool = False,
    ) -> None:
        super().__init__(parent)
        self.slot = slot
        self._base_has_caret = bool(has_caret)
        self.has_caret = bool(has_caret)
        self._main_bar_style = main_bar_style
        self._scale = 1.0
        self._active = False
        self._style = AnnotationStyle()
        self.setObjectName(f"tool_{slot}")
        self.setAccessibleName(label)
        self.setToolTip(f"{label}  {hint}")
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.ArrowCursor)
        self.setFixedSize(35, 34)

    def set_icon_scale(self, scale: float) -> None:
        self._scale = float(scale)
        self.setFixedSize(round(35 * self._scale), round(34 * self._scale))
        self.update()

    @property
    def active(self) -> bool:
        return self._active

    def set_active(self, active: bool) -> None:
        active = bool(active)
        if self._active != active:
            self._active = active
            self.update()

    def set_annotation_style(self, style: AnnotationStyle) -> None:
        if self._style != style:
            self._style = style
            self.update()

    def enterEvent(self, event) -> None:
        self.update()
        super().enterEvent(event)

    def leaveEvent(self, event) -> None:
        self.update()
        super().leaveEvent(event)

    def _caret_hit_rect(self) -> QRectF:
        hit_width = round((12 if self._main_bar_style else 10) * self._scale)
        hit_height = self.height() if self._main_bar_style else hit_width
        return QRectF(self.width() - hit_width, self.height() - hit_height, hit_width, hit_height)

    def mousePressEvent(self, event) -> None:
        if self.has_caret and event.button() == Qt.MouseButton.RightButton:
            self.submode_cycle_requested.emit(self.slot)
            event.accept()
            return
        if (
            self.has_caret
            and event.button() == Qt.MouseButton.LeftButton
            and self._caret_hit_rect().contains(event.position())
        ):
            self.submode_cycle_requested.emit(self.slot)
            event.accept()
            return
        super().mousePressEvent(event)

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        if self._main_bar_style:
            _paint_main_bar_button_feedback(painter, self)
        else:
            if self._active:
                painter.setPen(QPen(QColor("#bfd7ff"), 1))
                painter.setBrush(QColor("#e8f2ff"))
            else:
                painter.setPen(Qt.PenStyle.NoPen)
                if self.isDown():
                    painter.setBrush(QColor("#dedede"))
                elif self.underMouse():
                    painter.setBrush(QColor("#f0f0f0"))
                else:
                    painter.setBrush(QColor("#ffffff"))
            painter.drawRoundedRect(QRectF(self.rect()).adjusted(2, 2, -2, -2), 5, 5)

        fg = QColor(ACCENT_BLUE) if self._active else QColor("#242424")
        if self.has_caret and self._main_bar_style:
            cx, cy = self._caret_hit_rect().center().toTuple()
            s = self._scale
            painter.setPen(
                QPen(
                    QColor("#727984"),
                    1.35 * s,
                    Qt.PenStyle.SolidLine,
                    Qt.PenCapStyle.RoundCap,
                    Qt.PenJoinStyle.RoundJoin,
                )
            )
            painter.setBrush(Qt.BrushStyle.NoBrush)
            caret = QPainterPath(QPointF(cx - 2.7 * s, cy - 1.5 * s))
            caret.lineTo(cx, cy + 1.5 * s)
            caret.lineTo(cx + 2.7 * s, cy - 1.5 * s)
            painter.drawPath(caret)
        elif self.has_caret:
            caret_color = QColor(ACCENT_BLUE) if self._active else QColor("#8c939d")
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(caret_color)
            s = self._scale
            cx, cy = self.width() - 6.0 * s, self.height() - 5.5 * s
            painter.drawPolygon(
                QPolygonF([QPointF(cx - 2.4 * s, cy - 1.5 * s), QPointF(cx + 2.4 * s, cy - 1.5 * s), QPointF(cx, cy + 1.8 * s)])
            )

        icon_span = 18.0 * self._scale
        icon_x = (self.width() - icon_span) / 2.0
        if self.has_caret and self._main_bar_style:
            icon_x -= 3.5 * self._scale
        painter.translate(icon_x, (self.height() - icon_span) / 2.0)
        if self._scale != 1.0:
            painter.scale(self._scale, self._scale)
        pen = QPen(fg, 1.6, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
        painter.setPen(pen)
        painter.setBrush(Qt.BrushStyle.NoBrush)

        if self.slot == "geometry":
            if self._style.geometry_filled:
                fill = QColor(fg)
                fill.setAlpha(48)
                painter.setBrush(fill)
            if self._style.geometry_shape == "ellipse":
                painter.drawEllipse(QRectF(2.5, 3.5, 13.0, 11.0))
            else:
                painter.drawRoundedRect(QRectF(3.0, 3.0, 12.0, 12.0), 1.5, 1.5)
        elif self.slot == "pencil":
            if self._style.pencil_mode == "marker":
                hl = QColor(fg)
                hl.setAlpha(85)
                painter.setPen(Qt.PenStyle.NoPen)
                painter.setBrush(hl)
                painter.drawRoundedRect(QRectF(2.5, 13.2, 13.0, 2.8), 1.2, 1.2)
                painter.setPen(pen)
                painter.setBrush(Qt.BrushStyle.NoBrush)
                body = QPainterPath(QPointF(5.0, 11.5))
                body.lineTo(11.5, 3.0)
                body.lineTo(14.8, 5.8)
                body.lineTo(8.3, 14.0)
                body.closeSubpath()
                painter.drawPath(body)
            else:
                body = QPainterPath(QPointF(3.2, 14.8))
                body.lineTo(4.2, 11.0)
                body.lineTo(12.2, 3.0)
                body.lineTo(15.0, 5.8)
                body.lineTo(7.0, 13.8)
                body.closeSubpath()
                painter.drawPath(body)
                painter.drawLine(QPointF(10.5, 4.7), QPointF(13.3, 7.5))
        elif self.slot == "arrow":
            if self._style.arrow_mode == "polyline":
                poly_path = QPainterPath(QPointF(2.8, 14.2))
                poly_path.lineTo(7.2, 5.2)
                poly_path.lineTo(11.0, 11.2)
                poly_path.lineTo(15.2, 3.8)
                painter.drawPath(poly_path)
            elif self._style.arrow_mode == "line":
                painter.drawLine(QPointF(3.5, 14.5), QPointF(14.5, 3.5))
                painter.setBrush(fg)
                painter.setPen(Qt.PenStyle.NoPen)
                painter.drawEllipse(QPointF(3.5, 14.5), 1.6, 1.6)
                painter.drawEllipse(QPointF(14.5, 3.5), 1.6, 1.6)
            else:
                painter.drawLine(QPointF(3.5, 14.5), QPointF(14.5, 3.5))
                painter.drawLine(QPointF(8.8, 3.5), QPointF(14.5, 3.5))
                painter.drawLine(QPointF(14.5, 3.5), QPointF(14.5, 9.2))
        elif self.slot == "text":
            if self._style.text_mode == "watermark":
                painter.save()
                painter.translate(9.0, 9.0)
                painter.rotate(-28.0)
                painter.drawRoundedRect(QRectF(-6.2, -3.8, 12.4, 7.6), 1.4, 1.4)
                painter.drawLine(QPointF(-3.8, 0.0), QPointF(3.8, 0.0))
                painter.restore()
            else:
                painter.drawLine(QPointF(3.8, 3.8), QPointF(14.2, 3.8))
                painter.drawLine(QPointF(3.8, 3.8), QPointF(3.8, 6.0))
                painter.drawLine(QPointF(14.2, 3.8), QPointF(14.2, 6.0))
                painter.drawLine(QPointF(9.0, 3.8), QPointF(9.0, 14.6))
                painter.drawLine(QPointF(6.5, 14.6), QPointF(11.5, 14.6))
        elif self.slot == "serial":
            painter.drawEllipse(QRectF(2.5, 2.5, 13.0, 13.0))
            painter.drawLine(QPointF(7.6, 7.2), QPointF(9.3, 5.8))
            painter.drawLine(QPointF(9.3, 5.8), QPointF(9.3, 12.3))
            painter.drawLine(QPointF(7.4, 12.3), QPointF(11.2, 12.3))
        elif self.slot == "mosaic":
            painter.setPen(QPen(fg, 1.2))
            if self._style.mosaic_draw_mode == "auto":
                for x0, y0, dx, dy in (
                    (2.5, 2.5, 3.0, 3.0),
                    (15.5, 2.5, -3.0, 3.0),
                    (2.5, 15.5, 3.0, -3.0),
                    (15.5, 15.5, -3.0, -3.0),
                ):
                    painter.drawLine(QPointF(x0, y0), QPointF(x0 + dx, y0))
                    painter.drawLine(QPointF(x0, y0), QPointF(x0, y0 + dy))
                painter.setPen(Qt.PenStyle.NoPen)
                painter.setBrush(fg)
                for gx, gy in ((0, 0), (1, 1), (2, 0), (0, 2), (2, 2)):
                    painter.drawRect(QRectF(5.2 + gx * 2.6, 5.2 + gy * 2.6, 2.4, 2.4))
            else:
                if self._style.mosaic_draw_mode == "ellipse":
                    painter.drawEllipse(QRectF(2.8, 2.8, 12.4, 12.4))
                elif self._style.mosaic_draw_mode == "brush":
                    painter.drawRoundedRect(QRectF(2.8, 3.2, 10.6, 10.6), 1.2, 1.2)
                    painter.drawLine(QPointF(11.6, 11.6), QPointF(15.6, 15.6))
                else:
                    painter.drawRoundedRect(QRectF(3.0, 3.0, 12.0, 12.0), 1.2, 1.2)
                painter.setPen(Qt.PenStyle.NoPen)
                painter.setBrush(fg)
                if self._style.mosaic_draw_mode == "brush":
                    for gx, gy in ((0, 0), (1, 1), (0, 2)):
                        painter.drawRect(QRectF(3.3 + gx * 3.2, 3.6 + gy * 3.2, 3.0, 3.0))
                else:
                    for gx, gy in ((0, 0), (2, 0), (1, 1), (0, 2), (2, 2)):
                        painter.drawRect(QRectF(3.4 + gx * 3.8, 3.4 + gy * 3.8, 3.6, 3.6))
        elif self.slot == "eraser":
            poly = QPolygonF([
                QPointF(7.2, 14.5),
                QPointF(3.0, 10.3),
                QPointF(10.6, 2.8),
                QPointF(15.0, 7.2),
                QPointF(9.8, 14.5),
            ])
            painter.drawPolygon(poly)
            painter.drawLine(QPointF(6.5, 6.9), QPointF(11.3, 11.7))
            painter.drawLine(QPointF(9.8, 14.5), QPointF(15.2, 14.5))
        elif self.slot == "spotlight":
            if self._style.spotlight_mode == "spotlight":
                outer = QPainterPath()
                outer.addRoundedRect(QRectF(2.4, 2.4, 13.2, 13.2), 2.0, 2.0)
                hole = QPainterPath()
                if self._style.spotlight_shape == "rect":
                    hole.addRoundedRect(QRectF(5.0, 5.0, 8.0, 8.0), 1.4, 1.4)
                else:
                    hole.addEllipse(QRectF(4.8, 4.8, 8.4, 8.4))
                dim_col = QColor(fg)
                dim_col.setAlpha(95)
                painter.setPen(Qt.PenStyle.NoPen)
                painter.setBrush(dim_col)
                painter.drawPath(outer.subtracted(hole))
                painter.setPen(pen)
                painter.setBrush(Qt.BrushStyle.NoBrush)
                painter.drawPath(hole)
            else:
                if self._style.spotlight_shape == "rect":
                    painter.drawRoundedRect(QRectF(2.6, 2.6, 9.6, 9.6), 1.8, 1.8)
                    painter.drawLine(QPointF(11.4, 11.4), QPointF(15.4, 15.4))
                else:
                    painter.drawEllipse(QRectF(2.5, 2.5, 9.8, 9.8))
                    painter.drawLine(QPointF(11.2, 11.2), QPointF(15.4, 15.4))
                painter.drawLine(QPointF(5.5, 7.4), QPointF(9.3, 7.4))
                painter.drawLine(QPointF(7.4, 5.5), QPointF(7.4, 9.3))
        painter.end()


class _SubPillButton(QAbstractButton):
    def __init__(self, text: str, parent: QWidget, *, checkable: bool = True) -> None:
        super().__init__(parent)
        self._label = text
        self._selected = False
        self._checkable = checkable
        self._scale = 1.0
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.ArrowCursor)
        font = label_font(9)
        self.setFont(font)
        self.setFixedSize(max(38, self.fontMetrics().horizontalAdvance(text) + 14), 24)

    def set_icon_scale(self, scale: float) -> None:
        self._scale = float(scale)
        font = label_font(max(8, round(9 * self._scale)))
        self.setFont(font)
        self.setFixedSize(
            max(round(38 * self._scale), self.fontMetrics().horizontalAdvance(self._label) + round(14 * self._scale)),
            round(24 * self._scale),
        )
        self.update()

    def set_text(self, text: str) -> None:
        if self._label != text:
            self._label = text
            self.set_icon_scale(self._scale)

    def set_selected(self, selected: bool) -> None:
        selected = bool(selected)
        if self._selected != selected:
            self._selected = selected
            self.update()

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        rect = QRectF(self.rect()).adjusted(0.5, 0.5, -0.5, -0.5)
        if self._checkable and self._selected:
            painter.setPen(QPen(QColor("#bfd7ff"), 1))
            painter.setBrush(QColor("#e8f2ff"))
            fg = QColor(ACCENT_BLUE)
        else:
            painter.setPen(QPen(QColor("#e5e7eb"), 1))
            painter.setBrush(QColor("#f3f4f6") if self.underMouse() else QColor("#ffffff"))
            fg = QColor("#303133")
        painter.drawRoundedRect(rect, 5, 5)
        painter.setFont(self.font())
        painter.setPen(fg)
        painter.drawText(rect, Qt.AlignmentFlag.AlignCenter, self._label)
        painter.end()


class _SizeDotButton(QAbstractButton):
    def __init__(self, index: int, radius: float, tip: str, parent: QWidget) -> None:
        super().__init__(parent)
        self.index = index
        self.dot_radius = radius
        self._scale = 1.0
        self._selected = False
        self.setToolTip(tip)
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.ArrowCursor)
        self.setFixedSize(24, 24)

    def set_icon_scale(self, scale: float) -> None:
        self._scale = float(scale)
        side = round(24 * self._scale)
        self.setFixedSize(side, side)
        self.update()

    def set_selected(self, selected: bool) -> None:
        if self._selected != bool(selected):
            self._selected = bool(selected)
            self.update()

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        if self._selected:
            painter.setPen(QPen(QColor("#bfd7ff"), 1))
            painter.setBrush(QColor("#e8f2ff"))
            painter.drawRoundedRect(QRectF(self.rect()).adjusted(1, 1, -1, -1), 5, 5)
        elif self.underMouse():
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(QColor("#f2f3f5"))
            painter.drawRoundedRect(QRectF(self.rect()).adjusted(1, 1, -1, -1), 5, 5)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor(ACCENT_BLUE) if self._selected else QColor("#595959"))
        r = self.dot_radius * self._scale
        painter.drawEllipse(QPointF(self.width() / 2, self.height() / 2), r, r)
        painter.end()


class _ColorSwatchButton(QAbstractButton):
    def __init__(self, color_hex: str, parent: QWidget) -> None:
        super().__init__(parent)
        self.color_hex = color_hex
        self._scale = 1.0
        self._selected = False
        self.setToolTip(f"颜色 {color_hex}")
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.ArrowCursor)
        self.setFixedSize(22, 24)

    def set_icon_scale(self, scale: float) -> None:
        self._scale = float(scale)
        self.setFixedSize(round(22 * self._scale), round(24 * self._scale))
        self.update()

    def set_selected(self, selected: bool) -> None:
        if self._selected != bool(selected):
            self._selected = bool(selected)
            self.update()

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        center = QPointF(self.width() / 2, self.height() / 2)
        if self._selected:
            painter.setPen(QPen(QColor(ACCENT_BLUE), 1.6))
            painter.setBrush(Qt.BrushStyle.NoBrush)
            ring_r = 9.2 * self._scale
            painter.drawEllipse(center, ring_r, ring_r)
        color = QColor(self.color_hex)
        border = QColor("#c0c4cc") if color.lightnessF() > 0.85 else color.darker(115)
        painter.setPen(QPen(border, 1))
        painter.setBrush(color)
        dot_r = 6.6 * self._scale
        painter.drawEllipse(center, dot_r, dot_r)
        painter.end()


class _WatermarkStylePopup(QWidget):
    """Floating style sliders panel (`FloatPanelWatermarkStyle`, REA `0x1401b62d0`)."""

    state_changed = Signal(object)

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(
            parent,
            Qt.WindowType.Popup | Qt.WindowType.FramelessWindowHint | Qt.WindowType.WindowStaysOnTopHint,
        )
        self.setObjectName("watermarkStylePopup")
        self._state = WatermarkState()
        self.setStyleSheet(
            "QWidget#watermarkStylePopup { background: #ffffff; border: 1px solid #dcdfe6; border-radius: 8px; }"
            "QLabel { color: #303133; font-size: 12px; }"
        )
        grid = QGridLayout(self)
        grid.setContentsMargins(12, 10, 12, 10)
        grid.setHorizontalSpacing(8)
        grid.setVerticalSpacing(6)

        self.sliders: dict[str, tuple[QSlider, QLabel]] = {}
        rows = (
            ("opacity", "不透明度", MIN_WATERMARK_OPACITY, MAX_WATERMARK_OPACITY),
            ("font_size", "字号", MIN_WATERMARK_FONT_SIZE, MAX_WATERMARK_FONT_SIZE),
            ("gap", "间距", MIN_WATERMARK_GAP, MAX_WATERMARK_GAP),
            ("angle", "旋转角度", 0, 359),
        )
        for row_idx, (field, title, lo, hi) in enumerate(rows):
            lbl = QLabel(title, self)
            sld = QSlider(Qt.Orientation.Horizontal, self)
            sld.setRange(lo, hi)
            sld.setFixedWidth(120)
            val_lbl = QLabel("0", self)
            val_lbl.setFixedWidth(30)
            val_lbl.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
            sld.valueChanged.connect(lambda value, key=field: self._on_slider_changed(key, value))
            self.sliders[field] = (sld, val_lbl)
            grid.addWidget(lbl, row_idx, 0)
            grid.addWidget(sld, row_idx, 1)
            grid.addWidget(val_lbl, row_idx, 2)

    def sync_state(self, state: WatermarkState) -> None:
        self._state = state.normalized()
        for field, (sld, val_lbl) in self.sliders.items():
            raw_val = int(round(float(getattr(self._state, field))))
            sld.blockSignals(True)
            sld.setValue(raw_val)
            sld.blockSignals(False)
            val_lbl.setText(str(raw_val))

    def _on_slider_changed(self, field: str, value: int) -> None:
        _, val_lbl = self.sliders[field]
        val_lbl.setText(str(int(value)))
        val = float(value) if field == "angle" else int(value)
        self._state = replace(self._state, **{field: val}).normalized()
        self.state_changed.emit(self._state)


class AnnotationSubBar(QWidget):
    style_changed = Signal(object)
    clear_requested = Signal()
    watermark_text_requested = Signal()
    watermark_state_changed = Signal(object)
    auto_mosaic_state_changed = Signal(object)

    def __init__(self, parent: QWidget) -> None:
        super().__init__(parent)
        self.setObjectName("annotationSubBar")
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self._scale = 1.0
        self.setFixedHeight(36)
        self._slot: str | None = None
        self._style = AnnotationStyle()
        self._watermark_state = WatermarkState()
        self._auto_mosaic_state = AutoMosaicState()
        self._wm_popup: _WatermarkStylePopup | None = None

        layout = QHBoxLayout(self)
        self._layout = layout
        layout.setContentsMargins(8, 6, 8, 6)
        layout.setSpacing(4)
        layout.setSizeConstraint(QLayout.SizeConstraint.SetFixedSize)

        self.btn_rect = _SubPillButton("矩形", self)
        self.btn_ellipse = _SubPillButton("椭圆", self)
        self.btn_fill = _SubPillButton("实心", self)
        self.btn_pencil = _SubPillButton("画笔", self)
        self.btn_marker = _SubPillButton("荧光笔", self)
        self.btn_arrow = _SubPillButton("箭头", self)
        self.btn_line = _SubPillButton("直线", self)
        self.btn_polyline = _SubPillButton("折线", self)
        self.btn_text_plain = _SubPillButton("文字", self)
        self.btn_text_watermark = _SubPillButton("水印", self)
        self.div_text_mid = _ToolbarDivider(self, base_height=24)
        self.combo_text_font = QComboBox(self)
        self.combo_text_font.setObjectName("textAnnotationFontCombo")
        self.combo_text_font.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.combo_text_font.setStyleSheet(_SUBBAR_COMBO_STYLE)
        self.combo_text_font.setToolTip("文字字体")
        preferred_fonts = (
            "Microsoft YaHei UI",
            "Microsoft YaHei",
            "SimHei",
            "SimSun",
            "KaiTi",
            "Segoe UI",
            "Consolas",
            "Arial",
        )
        seen_fonts: set[str] = set()
        for fam in (*preferred_fonts, *sorted(QFontDatabase.families())):
            if fam and fam not in seen_fonts:
                seen_fonts.add(fam)
                self.combo_text_font.addItem(fam, fam)
        self.combo_text_font.setFixedWidth(136)
        self.combo_text_font.setFixedHeight(24)

        self.combo_text_size = QComboBox(self)
        self.combo_text_size.setObjectName("textAnnotationSizeCombo")
        self.combo_text_size.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.combo_text_size.setStyleSheet(_SUBBAR_COMBO_STYLE)
        self.combo_text_size.setToolTip("文字大小（点击展开选择，画布滚轮亦可微调）")
        for sz in TEXT_SIZE_PRESETS:
            self.combo_text_size.addItem(str(sz), int(sz))
        self.combo_text_size.setFixedWidth(72)
        self.combo_text_size.setFixedHeight(24)

        self.btn_text_bold = _SubPillButton("B", self)
        self.btn_text_bold.setToolTip("粗体")
        self.btn_text_italic = _SubPillButton("I", self)
        self.btn_text_italic.setToolTip("斜体")
        self.btn_text_outline = _SubPillButton("描边", self)
        self.btn_text_outline.setToolTip("原版默认白色羽化描边")
        self.btn_text_bg = _SubPillButton("底框", self)
        self.btn_text_bg.setToolTip("半透明圆角文字底框")
        self.div_wm_mid = _ToolbarDivider(self, base_height=24)
        self.btn_wm_text = _SubPillButton("设置水印文字…", self, checkable=False)
        self.btn_wm_text.setToolTip("点击编辑水印文字与时间变量")
        self.combo_wm_pos = QComboBox(self)
        self.combo_wm_pos.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.combo_wm_pos.setToolTip("水印位置")
        for pos_label, pos_val in WATERMARK_POSITION_CHOICES:
            self.combo_wm_pos.addItem(pos_label, pos_val)
        self.combo_wm_pos.setFixedHeight(24)
        self.btn_wm_style = _SubPillButton("样式 ▾", self, checkable=False)
        self.btn_wm_style.setToolTip("不透明度 / 字号 / 间距 / 角度")
        self.btn_wm_outline = _SubPillButton("描边", self)
        self.btn_wm_outline.setToolTip("水印文字对比色描边")
        self.btn_mosaic_rect = _SubPillButton("矩形", self)
        self.btn_mosaic_rect.setToolTip("矩形框选区域打码")
        self.btn_mosaic_ellipse = _SubPillButton("椭圆", self)
        self.btn_mosaic_ellipse.setToolTip("椭圆框选区域打码")
        self.btn_mosaic_brush = _SubPillButton("涂抹", self)
        self.btn_mosaic_brush.setToolTip("自由画笔涂抹打码")
        self.btn_mosaic_auto = _SubPillButton("自动", self)
        self.btn_mosaic_auto.setToolTip("自动识别文字与隐私打码  Shift+S")
        self.div_mosaic_mid = _ToolbarDivider(self, base_height=24)
        self.btn_pixelate = _SubPillButton("像素格", self)
        self.btn_blur = _SubPillButton("模糊", self)
        self.btn_smart_erase = _SubPillButton("智能擦除", self)
        self.btn_smart_erase.setToolTip("智能擦除：本地无痕消除区域内的文字与杂物")
        self.combo_auto_mosaic_mode = QComboBox(self)
        self.combo_auto_mosaic_mode.setObjectName("AutoMosaicModeComboBox")
        self.combo_auto_mosaic_mode.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.combo_auto_mosaic_mode.setToolTip("马赛克模式")
        self.combo_auto_mosaic_mode.addItem("像素格", "pixelate")
        self.combo_auto_mosaic_mode.addItem("模糊", "blur")
        self.combo_auto_mosaic_mode.addItem("智能擦除", "smart_erase")
        self.combo_auto_mosaic_mode.setFixedHeight(24)
        self.slider_auto_mosaic_strength = QSlider(Qt.Orientation.Horizontal, self)
        self.slider_auto_mosaic_strength.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.slider_auto_mosaic_strength.setRange(MIN_AUTO_MOSAIC_PIXELATE, MAX_AUTO_MOSAIC_PIXELATE)
        self.slider_auto_mosaic_strength.setMinimumWidth(120)
        self.slider_auto_mosaic_strength.setFixedHeight(24)
        self.slider_auto_mosaic_strength.setToolTip("马赛克强度")
        self.div_auto_mosaic_sync = _ToolbarDivider(self, base_height=24)
        self.btn_auto_mosaic_sync = _SubPillButton("同步操作", self)
        self.btn_auto_mosaic_sync.setToolTip("同步操作：点击时一并切换相同文本块的马赛克")
        self.btn_eraser_brush = _SubPillButton("涂抹", self)
        self.btn_eraser_rect = _SubPillButton("矩形", self)
        self.div_eraser_mid = _ToolbarDivider(self, base_height=24)
        self.btn_clear = _SubPillButton("清空标注", self, checkable=False)

        self.btn_spotlight_mag = _SubPillButton("局部放大", self)
        self.btn_spotlight_mag.setToolTip("局部放大镜：放大框内画面")
        self.btn_spotlight_dim = _SubPillButton("聚光灯", self)
        self.btn_spotlight_dim.setToolTip("聚光灯：压暗选区外围突出焦点")
        self.div_spotlight_mid1 = _ToolbarDivider(self, base_height=24)
        self.btn_spotlight_ellipse = _SubPillButton("圆形", self)
        self.btn_spotlight_rect = _SubPillButton("矩形", self)
        self.div_spotlight_mid2 = _ToolbarDivider(self, base_height=24)
        self.combo_spotlight_mag = QComboBox(self)
        self.combo_spotlight_mag.setObjectName("spotlightMagnificationCombo")
        self.combo_spotlight_mag.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.combo_spotlight_mag.setToolTip("局部放大倍率")
        for mag_label, mag_val in SPOTLIGHT_MAGNIFICATION_CHOICES:
            self.combo_spotlight_mag.addItem(mag_label, mag_val)
        self.combo_spotlight_mag.setFixedHeight(24)
        self.btn_spotlight_shadow = _SubPillButton("阴影", self)
        self.btn_spotlight_shadow.setToolTip("局部放大镜 / 聚光灯外阴影")
        self.btn_spotlight_erase_mark = _SubPillButton("忽略标注", self)
        self.btn_spotlight_erase_mark.setToolTip("仅放大原始画面，不放大底层标注")

        self._mode_buttons = (
            self.btn_rect,
            self.btn_ellipse,
            self.btn_fill,
            self.btn_pencil,
            self.btn_marker,
            self.btn_arrow,
            self.btn_line,
            self.btn_polyline,
            self.btn_text_plain,
            self.btn_text_watermark,
            self.div_text_mid,
            self.btn_text_bold,
            self.btn_text_italic,
            self.btn_text_outline,
            self.btn_text_bg,
            self.div_wm_mid,
            self.btn_wm_text,
            self.btn_wm_style,
            self.btn_wm_outline,
            self.btn_mosaic_rect,
            self.btn_mosaic_ellipse,
            self.btn_mosaic_brush,
            self.btn_mosaic_auto,
            self.div_mosaic_mid,
            self.btn_pixelate,
            self.btn_blur,
            self.btn_smart_erase,
            self.div_auto_mosaic_sync,
            self.btn_auto_mosaic_sync,
            self.btn_eraser_brush,
            self.btn_eraser_rect,
            self.div_eraser_mid,
            self.btn_clear,
            self.btn_spotlight_mag,
            self.btn_spotlight_dim,
            self.div_spotlight_mid1,
            self.btn_spotlight_ellipse,
            self.btn_spotlight_rect,
            self.div_spotlight_mid2,
            self.btn_spotlight_shadow,
            self.btn_spotlight_erase_mark,
        )
        for btn in self._mode_buttons:
            layout.addWidget(btn)
            if btn is self.div_text_mid:
                layout.addWidget(self.combo_text_font)
                layout.addWidget(self.combo_text_size)
            elif btn is self.btn_wm_text:
                layout.addWidget(self.combo_wm_pos)
            elif btn is self.div_mosaic_mid:
                layout.addWidget(self.combo_auto_mosaic_mode)
                layout.addWidget(self.slider_auto_mosaic_strength)
            elif btn is self.div_spotlight_mid2:
                layout.addWidget(self.combo_spotlight_mag)
        for cbox in (self.combo_wm_pos, self.combo_auto_mosaic_mode, self.combo_spotlight_mag):
            cbox.setStyleSheet(_SUBBAR_COMBO_STYLE)

        self.btn_rect.clicked.connect(lambda: self._emit_style(replace(self._style, geometry_shape="rect")))
        self.btn_ellipse.clicked.connect(lambda: self._emit_style(replace(self._style, geometry_shape="ellipse")))
        self.btn_fill.clicked.connect(
            lambda: self._emit_style(replace(self._style, geometry_filled=not self._style.geometry_filled))
        )
        self.btn_pencil.clicked.connect(lambda: self._emit_style(replace(self._style, pencil_mode="pencil")))
        self.btn_marker.clicked.connect(lambda: self._emit_style(replace(self._style, pencil_mode="marker")))
        self.btn_arrow.clicked.connect(lambda: self._emit_style(replace(self._style, arrow_mode="arrow")))
        self.btn_line.clicked.connect(lambda: self._emit_style(replace(self._style, arrow_mode="line")))
        self.btn_polyline.clicked.connect(lambda: self._emit_style(replace(self._style, arrow_mode="polyline")))
        self.btn_text_plain.clicked.connect(lambda: self._emit_style(replace(self._style, text_mode="text")))
        self.btn_text_watermark.clicked.connect(lambda: self._emit_style(replace(self._style, text_mode="watermark")))
        self.combo_text_font.currentIndexChanged.connect(self._on_text_font_changed)
        self.combo_text_size.currentIndexChanged.connect(self._on_text_size_changed)
        self.btn_text_bold.clicked.connect(
            lambda: self._emit_style(replace(self._style, text_bold=not self._style.text_bold))
        )
        self.btn_text_italic.clicked.connect(
            lambda: self._emit_style(replace(self._style, text_italic=not self._style.text_italic))
        )
        self.btn_text_outline.clicked.connect(
            lambda: self._emit_style(replace(self._style, text_outline=not self._style.text_outline))
        )
        self.btn_text_bg.clicked.connect(
            lambda: self._emit_style(replace(self._style, text_background=not self._style.text_background))
        )
        self.btn_wm_text.clicked.connect(self.watermark_text_requested.emit)
        self.combo_wm_pos.currentIndexChanged.connect(self._on_wm_pos_changed)
        self.btn_wm_style.clicked.connect(self._open_wm_style_popup)
        self.btn_wm_outline.clicked.connect(
            lambda: self._emit_watermark_state(replace(self._watermark_state, outline=not self._watermark_state.outline))
        )
        self.btn_mosaic_rect.clicked.connect(lambda: self._emit_style(replace(self._style, mosaic_draw_mode="rect")))
        self.btn_mosaic_ellipse.clicked.connect(
            lambda: self._emit_style(replace(self._style, mosaic_draw_mode="ellipse"))
        )
        self.btn_mosaic_brush.clicked.connect(lambda: self._emit_style(replace(self._style, mosaic_draw_mode="brush")))
        self.btn_mosaic_auto.clicked.connect(lambda: self._emit_style(replace(self._style, mosaic_draw_mode="auto")))
        self.btn_pixelate.clicked.connect(lambda: self._emit_style(replace(self._style, mosaic_mode="pixelate")))
        self.btn_blur.clicked.connect(lambda: self._emit_style(replace(self._style, mosaic_mode="blur")))
        self.btn_smart_erase.clicked.connect(
            lambda: self._emit_style(replace(self._style, mosaic_mode="smart_erase"))
        )
        self.combo_auto_mosaic_mode.currentIndexChanged.connect(self._on_auto_mosaic_mode_changed)
        self.slider_auto_mosaic_strength.valueChanged.connect(self._on_auto_mosaic_strength_changed)
        self.btn_auto_mosaic_sync.clicked.connect(
            lambda: self._emit_auto_mosaic_state(
                replace(self._auto_mosaic_state, sync_enabled=not self._auto_mosaic_state.sync_enabled)
            )
        )
        self.btn_eraser_brush.clicked.connect(lambda: self._emit_style(replace(self._style, eraser_mode="brush")))
        self.btn_eraser_rect.clicked.connect(lambda: self._emit_style(replace(self._style, eraser_mode="rect")))
        self.btn_clear.clicked.connect(self.clear_requested.emit)
        self.btn_spotlight_mag.clicked.connect(
            lambda: self._emit_style(replace(self._style, spotlight_mode="magnifier"))
        )
        self.btn_spotlight_dim.clicked.connect(
            lambda: self._emit_style(replace(self._style, spotlight_mode="spotlight"))
        )
        self.btn_spotlight_ellipse.clicked.connect(
            lambda: self._emit_style(replace(self._style, spotlight_shape="ellipse"))
        )
        self.btn_spotlight_rect.clicked.connect(
            lambda: self._emit_style(replace(self._style, spotlight_shape="rect"))
        )
        self.combo_spotlight_mag.currentIndexChanged.connect(self._on_spotlight_mag_changed)
        self.btn_spotlight_shadow.clicked.connect(
            lambda: self._emit_style(replace(self._style, spotlight_shadow=not self._style.spotlight_shadow))
        )
        self.btn_spotlight_erase_mark.clicked.connect(
            lambda: self._emit_style(replace(self._style, spotlight_erase_mark=not self._style.spotlight_erase_mark))
        )

        self.div_left = _ToolbarDivider(self, base_height=24)
        layout.addWidget(self.div_left)

        self.size_buttons: list[_SizeDotButton] = []
        for idx, (radius, tip) in enumerate(((2.5, "小号尺寸"), (4.0, "中号尺寸"), (5.6, "大号尺寸"))):
            dot = _SizeDotButton(idx, radius, tip, self)
            dot.clicked.connect(
                lambda checked=False, value=idx: self._emit_style(
                    replace(self._style, size_index=value, pencil_extra_width=0)
                )
            )
            self.size_buttons.append(dot)
            layout.addWidget(dot)

        self.div_right = _ToolbarDivider(self, base_height=24)
        layout.addWidget(self.div_right)

        self.color_buttons: list[_ColorSwatchButton] = []
        for color_hex in ANNOTATION_COLORS:
            swatch = _ColorSwatchButton(color_hex, self)
            swatch.clicked.connect(lambda checked=False, value=color_hex: self._emit_style(replace(self._style, color=value)))
            self.color_buttons.append(swatch)
            layout.addWidget(swatch)

    def set_icon_scale(self, scale: float) -> None:
        self._scale = float(scale)
        self.setFixedHeight(round(36 * self._scale))
        mx = round(8 * self._scale)
        my = round(6 * self._scale)
        self._layout.setContentsMargins(mx, my, mx, my)
        self._layout.setSpacing(max(2, round(4 * self._scale)))
        for btn in self._mode_buttons:
            btn.set_icon_scale(self._scale)
        self.combo_wm_pos.setFont(label_font(max(8, round(9 * self._scale))))
        self.combo_wm_pos.setFixedHeight(round(24 * self._scale))
        self.combo_text_font.setFont(label_font(max(8, round(9 * self._scale))))
        self.combo_text_font.setFixedHeight(round(24 * self._scale))
        self.combo_text_font.setFixedWidth(round(136 * self._scale))
        self.combo_text_size.setFont(label_font(max(8, round(9 * self._scale))))
        self.combo_text_size.setFixedHeight(round(24 * self._scale))
        self.combo_text_size.setFixedWidth(round(72 * self._scale))
        self.combo_auto_mosaic_mode.setFont(label_font(max(8, round(9 * self._scale))))
        self.combo_auto_mosaic_mode.setFixedHeight(round(24 * self._scale))
        self.combo_spotlight_mag.setFont(label_font(max(8, round(9 * self._scale))))
        self.combo_spotlight_mag.setFixedHeight(round(24 * self._scale))
        self.slider_auto_mosaic_strength.setMinimumWidth(round(120 * self._scale))
        self.slider_auto_mosaic_strength.setFixedHeight(round(24 * self._scale))
        self.div_left.set_icon_scale(self._scale)
        for dot in self.size_buttons:
            dot.set_icon_scale(self._scale)
        self.div_right.set_icon_scale(self._scale)
        for swatch in self.color_buttons:
            swatch.set_icon_scale(self._scale)
        self.adjustSize()
        self.update()

    def _on_text_font_changed(self, _index: int) -> None:
        fam = self.combo_text_font.currentData() or self.combo_text_font.currentText()
        if fam and str(fam) != self._style.text_font_family:
            self._emit_style(replace(self._style, text_font_family=str(fam)))

    def _on_text_size_changed(self, _index: int) -> None:
        sz_data = self.combo_text_size.currentData()
        if sz_data is None:
            return
        val = max(MIN_TEXT_FONT_SIZE, min(MAX_TEXT_FONT_SIZE, int(sz_data)))
        if val != self._style.font_size:
            self._emit_style(replace(self._style, text_custom_size=val))

    def _on_spotlight_mag_changed(self, _index: int) -> None:
        mag_data = self.combo_spotlight_mag.currentData()
        if mag_data is None:
            return
        mag_val = float(mag_data)
        if abs(mag_val - float(self._style.spotlight_magnification)) > 1e-4:
            self._emit_style(replace(self._style, spotlight_magnification=mag_val))

    def _emit_style(self, updated: AnnotationStyle) -> None:
        normalized = updated.normalized()
        self.sync(self._slot, normalized)
        self.style_changed.emit(normalized)

    def _emit_watermark_state(self, updated: WatermarkState) -> None:
        normalized = updated.normalized()
        self._watermark_state = normalized
        self._sync_watermark_controls()
        self.watermark_state_changed.emit(normalized)

    def _on_wm_pos_changed(self, _index: int) -> None:
        pos_data = self.combo_wm_pos.currentData()
        if pos_data is None:
            return
        pos_val = int(pos_data)
        if pos_val != self._watermark_state.position:
            self._emit_watermark_state(replace(self._watermark_state, position=pos_val))

    def _open_wm_style_popup(self) -> None:
        if self._wm_popup is None:
            self._wm_popup = _WatermarkStylePopup(self)
            self._wm_popup.state_changed.connect(self._emit_watermark_state)
        self._wm_popup.sync_state(self._watermark_state)
        self._wm_popup.adjustSize()
        global_pt = self.btn_wm_style.mapToGlobal(QPoint(0, self.btn_wm_style.height() + 4))
        self._wm_popup.move(global_pt)
        self._wm_popup.show()

    def sync_watermark_state(self, wm_state: WatermarkState) -> None:
        self._watermark_state = wm_state.normalized()
        if self._wm_popup is not None:
            self._wm_popup.sync_state(self._watermark_state)
        self._sync_watermark_controls()
        if self._slot == "text" and self._style.text_mode == "watermark":
            self.adjustSize()
            self.update()

    def _sync_watermark_controls(self) -> None:
        summary = self._watermark_state.text.strip().replace("\n", " ↵ ")
        if not summary:
            self.btn_wm_text.set_text("设置水印文字…")
        else:
            if len(summary) > 12:
                summary = summary[:12] + "…"
            self.btn_wm_text.set_text(f"文字：{summary}")
        idx = self.combo_wm_pos.findData(self._watermark_state.position)
        self.combo_wm_pos.blockSignals(True)
        self.combo_wm_pos.setCurrentIndex(max(0, idx))
        self.combo_wm_pos.blockSignals(False)
        self.btn_wm_outline.set_selected(self._watermark_state.outline)

    def _emit_auto_mosaic_state(self, updated: AutoMosaicState) -> None:
        normalized = updated.normalized()
        self._auto_mosaic_state = normalized
        self._sync_auto_mosaic_controls()
        self.auto_mosaic_state_changed.emit(normalized)

    def _on_auto_mosaic_mode_changed(self, _index: int) -> None:
        mode_data = self.combo_auto_mosaic_mode.currentData()
        if mode_data in ("pixelate", "blur", "smart_erase") and mode_data != self._auto_mosaic_state.mode:
            self._emit_auto_mosaic_state(replace(self._auto_mosaic_state, mode=str(mode_data)))

    def _on_auto_mosaic_strength_changed(self, value: int) -> None:
        if int(value) != self._auto_mosaic_state.active_strength:
            self._emit_auto_mosaic_state(self._auto_mosaic_state.with_active_strength(int(value)))

    def sync_auto_mosaic_state(self, am_state: AutoMosaicState) -> None:
        self._auto_mosaic_state = am_state.normalized()
        self._sync_auto_mosaic_controls()
        if self._slot == "mosaic" and self._style.mosaic_draw_mode == "auto":
            self.adjustSize()
            self.update()

    def _sync_auto_mosaic_controls(self) -> None:
        m_idx = self.combo_auto_mosaic_mode.findData(self._auto_mosaic_state.mode)
        self.combo_auto_mosaic_mode.blockSignals(True)
        self.combo_auto_mosaic_mode.setCurrentIndex(max(0, m_idx))
        self.combo_auto_mosaic_mode.blockSignals(False)
        self.slider_auto_mosaic_strength.blockSignals(True)
        if self._auto_mosaic_state.mode == "blur":
            self.slider_auto_mosaic_strength.setRange(MIN_AUTO_MOSAIC_BLUR, MAX_AUTO_MOSAIC_BLUR)
        else:
            self.slider_auto_mosaic_strength.setRange(MIN_AUTO_MOSAIC_PIXELATE, MAX_AUTO_MOSAIC_PIXELATE)
        self.slider_auto_mosaic_strength.setValue(self._auto_mosaic_state.active_strength)
        self.slider_auto_mosaic_strength.blockSignals(False)
        self.slider_auto_mosaic_strength.setToolTip(f"马赛克强度：{self._auto_mosaic_state.active_strength}")
        self.btn_auto_mosaic_sync.set_selected(self._auto_mosaic_state.sync_enabled)

    def sync(self, slot: str | None, style: AnnotationStyle) -> None:
        self._slot = slot
        self._style = style
        for btn in self._mode_buttons:
            btn.hide()
        self.combo_wm_pos.hide()
        self.combo_text_font.hide()
        self.combo_text_size.hide()
        self.combo_auto_mosaic_mode.hide()
        self.slider_auto_mosaic_strength.hide()
        self.combo_spotlight_mag.hide()

        is_watermark = slot == "text" and style.text_mode == "watermark"
        is_auto_mosaic = slot == "mosaic" and style.mosaic_draw_mode == "auto"
        has_mode_section = False
        if slot == "geometry":
            self.btn_rect.show()
            self.btn_ellipse.show()
            self.btn_fill.show()
            self.btn_rect.set_selected(style.geometry_shape == "rect")
            self.btn_ellipse.set_selected(style.geometry_shape == "ellipse")
            self.btn_fill.set_selected(style.geometry_filled)
            has_mode_section = True
        elif slot == "pencil":
            self.btn_pencil.show()
            self.btn_marker.show()
            self.btn_pencil.set_selected(style.pencil_mode == "pencil")
            self.btn_marker.set_selected(style.pencil_mode == "marker")
            has_mode_section = True
        elif slot == "arrow":
            self.btn_arrow.show()
            self.btn_line.show()
            self.btn_polyline.show()
            self.btn_arrow.set_selected(style.arrow_mode == "arrow")
            self.btn_line.set_selected(style.arrow_mode == "line")
            self.btn_polyline.set_selected(style.arrow_mode == "polyline")
            has_mode_section = True
        elif slot == "text":
            self.btn_text_plain.show()
            self.btn_text_watermark.show()
            self.btn_text_plain.set_selected(style.text_mode == "text")
            self.btn_text_watermark.set_selected(is_watermark)
            if is_watermark:
                self._sync_watermark_controls()
                self.div_wm_mid.show()
                self.btn_wm_text.show()
                self.combo_wm_pos.show()
                self.btn_wm_style.show()
                self.btn_wm_outline.show()
            else:
                self.div_text_mid.show()
                self.combo_text_font.show()
                self.combo_text_size.show()
                self.btn_text_bold.show()
                self.btn_text_italic.show()
                self.btn_text_outline.show()
                self.btn_text_bg.show()
                self.combo_text_font.blockSignals(True)
                f_idx = self.combo_text_font.findData(style.text_font_family)
                if f_idx < 0:
                    self.combo_text_font.insertItem(0, style.text_font_family, style.text_font_family)
                    f_idx = 0
                self.combo_text_font.setCurrentIndex(f_idx)
                self.combo_text_font.blockSignals(False)
                self.combo_text_size.blockSignals(True)
                s_idx = self.combo_text_size.findData(int(style.font_size))
                if s_idx < 0:
                    insert_pos = self.combo_text_size.count()
                    for idx_sz in range(self.combo_text_size.count()):
                        item_val = self.combo_text_size.itemData(idx_sz)
                        if isinstance(item_val, int) and item_val > int(style.font_size):
                            insert_pos = idx_sz
                            break
                    self.combo_text_size.insertItem(insert_pos, str(int(style.font_size)), int(style.font_size))
                    s_idx = insert_pos
                self.combo_text_size.setCurrentIndex(s_idx)
                self.combo_text_size.blockSignals(False)
                self.btn_text_bold.set_selected(style.text_bold)
                self.btn_text_italic.set_selected(style.text_italic)
                self.btn_text_outline.set_selected(style.text_outline)
                self.btn_text_bg.set_selected(style.text_background)
            has_mode_section = True
        elif slot == "mosaic":
            self.btn_mosaic_rect.show()
            self.btn_mosaic_ellipse.show()
            self.btn_mosaic_brush.show()
            self.btn_mosaic_auto.show()
            self.div_mosaic_mid.show()
            self.btn_mosaic_rect.set_selected(style.mosaic_draw_mode == "rect")
            self.btn_mosaic_ellipse.set_selected(style.mosaic_draw_mode == "ellipse")
            self.btn_mosaic_brush.set_selected(style.mosaic_draw_mode == "brush")
            self.btn_mosaic_auto.set_selected(is_auto_mosaic)
            if is_auto_mosaic:
                self._sync_auto_mosaic_controls()
                self.combo_auto_mosaic_mode.show()
                self.slider_auto_mosaic_strength.setVisible(self._auto_mosaic_state.mode != "smart_erase")
                self.div_auto_mosaic_sync.show()
                self.btn_auto_mosaic_sync.show()
            else:
                self.btn_pixelate.show()
                self.btn_blur.show()
                self.btn_smart_erase.show()
                self.btn_pixelate.set_selected(style.mosaic_mode == "pixelate")
                self.btn_blur.set_selected(style.mosaic_mode == "blur")
                self.btn_smart_erase.set_selected(style.mosaic_mode == "smart_erase")
            has_mode_section = True
        elif slot == "eraser":
            self.btn_eraser_brush.show()
            self.btn_eraser_rect.show()
            self.div_eraser_mid.show()
            self.btn_clear.show()
            self.btn_eraser_brush.set_selected(style.eraser_mode == "brush")
            self.btn_eraser_rect.set_selected(style.eraser_mode == "rect")
            has_mode_section = True
        elif slot == "spotlight":
            self.btn_spotlight_mag.show()
            self.btn_spotlight_dim.show()
            self.div_spotlight_mid1.show()
            self.btn_spotlight_ellipse.show()
            self.btn_spotlight_rect.show()
            self.div_spotlight_mid2.show()
            self.combo_spotlight_mag.show()
            self.btn_spotlight_shadow.show()
            self.btn_spotlight_erase_mark.show()
            self.btn_spotlight_mag.set_selected(style.spotlight_mode == "magnifier")
            self.btn_spotlight_dim.set_selected(style.spotlight_mode == "spotlight")
            self.btn_spotlight_ellipse.set_selected(style.spotlight_shape == "ellipse")
            self.btn_spotlight_rect.set_selected(style.spotlight_shape == "rect")
            self.btn_spotlight_shadow.set_selected(style.spotlight_shadow)
            self.btn_spotlight_erase_mark.set_selected(style.spotlight_erase_mark)
            best_idx = 0
            best_diff = 999.0
            for idx in range(self.combo_spotlight_mag.count()):
                diff = abs(float(self.combo_spotlight_mag.itemData(idx)) - float(style.spotlight_magnification))
                if diff < best_diff:
                    best_diff = diff
                    best_idx = idx
            self.combo_spotlight_mag.blockSignals(True)
            self.combo_spotlight_mag.setCurrentIndex(best_idx)
            self.combo_spotlight_mag.blockSignals(False)
            has_mode_section = True

        show_sizes = not is_watermark and not is_auto_mosaic and slot != "text"
        self.div_left.setVisible(has_mode_section and show_sizes)
        for idx, dot in enumerate(self.size_buttons):
            dot.setVisible(show_sizes)
            dot.set_selected(idx == style.size_index)

        uses_color = slot in ("geometry", "pencil", "arrow", "text", "serial", "spotlight")
        self.div_right.setVisible(uses_color)
        for swatch in self.color_buttons:
            swatch.setVisible(uses_color)
            swatch.set_selected(swatch.color_hex.casefold() == style.color.casefold())
        self.adjustSize()
        self.update()

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        paint_frosted_overlay_panel(
            painter,
            self,
            self.rect(),
            effect=_resolve_widget_glass_effect(self),
            radius=8.0,
            dark=False,
        )
        painter.end()


class CaptureSecondaryBar(QWidget):
    """Expandable secondary function button panel (`DotLabelWidthFloatPanel`, REA `0x1401e0a90`)."""

    def __init__(self, parent: QWidget) -> None:
        super().__init__(parent)
        self.setObjectName("captureSecondaryBar")
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self._scale = 1.0
        self._layout = QHBoxLayout(self)
        self._layout.setContentsMargins(6, 3, 6, 3)
        self._layout.setSpacing(0)
        self._layout.setSizeConstraint(QLayout.SizeConstraint.SetFixedSize)

    def set_icon_scale(self, scale: float) -> None:
        self._scale = float(scale)
        mx = round(6 * self._scale)
        my = round(3 * self._scale)
        self._layout.setContentsMargins(mx, my, mx, my)
        self.adjustSize()
        self.update()

    def set_buttons(self, buttons: list[CaptureActionButton]) -> None:
        while self._layout.count():
            self._layout.takeAt(0)
        for btn in buttons:
            btn.setParent(self)
            btn.setProperty("BtnActionArea", 0x200)
            btn.setVisible(True)
            self._layout.addWidget(btn)
        self.adjustSize()
        self.update()

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        paint_frosted_overlay_panel(
            painter,
            self,
            self.rect(),
            effect=_resolve_widget_glass_effect(self),
            radius=8.0,
            dark=False,
        )
        painter.end()


class CaptureToolbar(QWidget):
    action_requested = Signal(str)
    customize_requested = Signal(str)
    tool_selected = Signal(object)
    undo_requested = Signal()
    clear_requested = Signal()
    style_changed = Signal(object)
    qrcode_toggled = Signal()
    watermark_text_requested = Signal()
    watermark_state_changed = Signal(object)
    auto_mosaic_state_changed = Signal(object)

    def __init__(self, parent: QWidget, *, icon_size_level: int | None = None) -> None:
        super().__init__(parent)
        self.setObjectName("captureToolbar")
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.ArrowCursor)
        self._active_tool: str | None = None
        self._style = AnnotationStyle()
        self._icon_size_level = 1
        self._icon_scale = 1.0

        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(4)
        root.setSizeConstraint(QLayout.SizeConstraint.SetFixedSize)

        main_row = QHBoxLayout()
        self._main_row = main_row
        main_row.setContentsMargins(6, 4, 6, 4)
        main_row.setSpacing(0)
        root.addLayout(main_row)

        self.grip = ToolbarGrip(self)
        main_row.addWidget(self.grip)

        self.tool_buttons: dict[str, AnnotationToolButton] = {}
        self._visible_tool_slots: tuple[str, ...] = TOOL_SLOTS
        self._tool_columns: tuple[tuple[str, ...], ...] = tuple((s,) for s in TOOL_SLOTS)
        self._column_selected_slot: dict[int, str] = {i: s for i, s in enumerate(TOOL_SLOTS)}
        for slot, label, hint, has_caret in (
            ("geometry", "矩形 / 椭圆", "Shift+1", True),
            ("pencil", "画笔 / 荧光笔", "Shift+5 / Shift+6", True),
            ("arrow", "箭头 / 直线", "Shift+3 / Shift+2", True),
            ("text", "文字 / 水印", "Shift+8 / Shift+J", True),
            ("serial", "递增序号", "Shift+4", False),
            ("mosaic", "马赛克 / 自动马赛克", "Shift+7 / Shift+S", True),
            ("eraser", "橡皮擦", "Shift+9", True),
            ("spotlight", "聚光灯 / 局部放大", "Shift+0", True),
        ):
            btn = AnnotationToolButton(slot, label, hint, has_caret, self, main_bar_style=True)
            btn.clicked.connect(lambda checked=False, value=slot: self._on_tool_clicked(value))
            btn.submode_cycle_requested.connect(self._on_submode_cycled)
            self.tool_buttons[slot] = btn
            main_row.addWidget(btn)

        div1 = _ToolbarDivider(self)
        main_row.addWidget(div1)

        self.undo_button = CaptureActionButton("undo", "撤销标注", "Ctrl+Z", self)
        self.undo_button.setProperty("BtnActionArea", _MAIN_ACTION_AREA)
        self.undo_button.setToolTip(self.undo_button.toolTip() + "\n右键自定义截图工具栏")
        self.undo_button.setEnabled(False)
        self.undo_button.clicked.connect(lambda checked=False: self.undo_requested.emit())
        main_row.addWidget(self.undo_button)

        div2 = _ToolbarDivider(self)
        main_row.addWidget(div2)
        self._main_dividers = (div1, div2)

        self.qrcode_button = CaptureActionButton("qrcode", "识别二维码", "", self)
        self.qrcode_button.setProperty("BtnActionArea", _MAIN_ACTION_AREA)
        self.qrcode_button.hide()
        self.qrcode_button.clicked.connect(lambda checked=False: self.qrcode_toggled.emit())
        main_row.addWidget(self.qrcode_button)

        self.buttons: dict[str, CaptureActionButton] = {}
        for action, label, hint, _default_vis in CAPTURE_FUNCTION_SPECS:
            button = CaptureActionButton(action, label, hint, self)
            button.setToolTip(button.toolTip() + "\n右键自定义截图工具栏")
            button.clicked.connect(lambda checked=False, value=action: self._on_function_action_clicked(value))
            self.buttons[action] = button

        self.more_button = CaptureActionButton("more", "更多功能", "", self)
        self.more_button.setProperty("BtnActionArea", _MAIN_ACTION_AREA)
        self.more_button.setToolTip("更多功能\n右键自定义截图工具栏")
        self.more_button.clicked.connect(lambda checked=False: self.toggle_secondary_bar())

        sub_row = QHBoxLayout()
        sub_row.setContentsMargins(0, 0, 0, 0)
        sub_row.setSpacing(6)
        root.addLayout(sub_row)

        self.subbar = AnnotationSubBar(self)
        self.subbar.hide()
        self.subbar.style_changed.connect(self._on_subbar_style_changed)
        self.subbar.clear_requested.connect(self.clear_requested.emit)
        self.subbar.watermark_text_requested.connect(self.watermark_text_requested.emit)
        self.subbar.watermark_state_changed.connect(self.watermark_state_changed.emit)
        self.subbar.auto_mosaic_state_changed.connect(self.auto_mosaic_state_changed.emit)
        sub_row.addWidget(self.subbar, 0, Qt.AlignmentFlag.AlignLeft)
        sub_row.addStretch(1)

        self.secondary_bar = CaptureSecondaryBar(self)
        self.secondary_bar.hide()
        sub_row.addWidget(self.secondary_bar, 0, Qt.AlignmentFlag.AlignRight)

        self._function_config_raw = ""
        self._display_secondary = True
        self._always_show_actions: tuple[str, ...] = ()
        self._secondary_actions: tuple[str, ...] = ()
        self.set_function_buttons_config(DEFAULT_CAPTURE_FUNCTION_BUTTONS, display_secondary=True)

        if icon_size_level is None:
            app = QApplication.instance()
            prop = app.property("toolbarIconSizeLevel") if app is not None else None
            icon_size_level = prop if type(prop) is int and prop in VALID_TOOLBAR_ICON_SIZES else 1
        self.set_icon_size_level(icon_size_level)

    @property
    def icon_size_level(self) -> int:
        return self._icon_size_level

    @property
    def icon_scale(self) -> float:
        return self._icon_scale

    def set_icon_size_level(self, level: int) -> None:
        normalized = level if type(level) is int and level in VALID_TOOLBAR_ICON_SIZES else 1
        scale = toolbar_icon_scale(normalized)
        self._icon_size_level = normalized
        self._icon_scale = scale
        mx = round(6 * scale)
        my = round(4 * scale)
        self._main_row.setContentsMargins(mx, my, mx, my)
        self.grip.set_icon_scale(scale)
        for btn in self.tool_buttons.values():
            btn.set_icon_scale(scale)
        for div in self._main_dividers:
            div.set_icon_scale(scale)
        self.undo_button.set_icon_scale(scale)
        self.qrcode_button.set_icon_scale(scale)
        for button in self.buttons.values():
            button.set_icon_scale(scale)
        self.more_button.set_icon_scale(scale)
        self.subbar.set_icon_scale(scale)
        self.secondary_bar.set_icon_scale(scale)
        self.adjustSize()
        self.update()

    @property
    def active_tool(self) -> str | None:
        return self._active_tool

    def _on_tool_clicked(self, slot: str) -> None:
        target = None if self._active_tool == slot else slot
        self.tool_selected.emit(target)

    def _find_column_for_slot(self, slot: str) -> tuple[int, tuple[str, ...]] | None:
        for idx, col in enumerate(self._tool_columns):
            if slot in col:
                return idx, col
        return None

    def _on_submode_cycled(self, slot: str) -> None:
        col_info = self._find_column_for_slot(slot)
        multi_col = col_info[1] if col_info is not None and len(col_info[1]) > 1 else None
        style = self._style
        wrapped_to_next_slot = False
        if slot == "geometry":
            if multi_col and style.geometry_shape == "ellipse":
                wrapped_to_next_slot = True
                style = replace(style, geometry_shape="rect")
            else:
                style = replace(style, geometry_shape="ellipse" if style.geometry_shape == "rect" else "rect")
        elif slot == "pencil":
            if multi_col and style.pencil_mode == "marker":
                wrapped_to_next_slot = True
                style = replace(style, pencil_mode="pencil")
            else:
                style = replace(style, pencil_mode="marker" if style.pencil_mode == "pencil" else "pencil")
        elif slot == "arrow":
            if multi_col and style.arrow_mode == "polyline":
                wrapped_to_next_slot = True
                style = replace(style, arrow_mode="arrow")
            else:
                next_arr = {"arrow": "line", "line": "polyline", "polyline": "arrow"}.get(style.arrow_mode, "arrow")
                style = replace(style, arrow_mode=next_arr)
        elif slot == "text":
            if multi_col and style.text_mode == "watermark":
                wrapped_to_next_slot = True
                style = replace(style, text_mode="text")
            else:
                style = replace(style, text_mode="watermark" if style.text_mode == "text" else "text")
        elif slot == "mosaic":
            if multi_col and style.mosaic_draw_mode == "auto":
                wrapped_to_next_slot = True
                style = replace(style, mosaic_draw_mode="rect")
            else:
                next_draw = {"rect": "ellipse", "ellipse": "brush", "brush": "auto", "auto": "rect"}.get(
                    style.mosaic_draw_mode, "rect"
                )
                style = replace(style, mosaic_draw_mode=next_draw)
        elif slot == "eraser":
            if multi_col and style.eraser_mode == "rect":
                wrapped_to_next_slot = True
                style = replace(style, eraser_mode="brush")
            else:
                style = replace(style, eraser_mode="rect" if style.eraser_mode == "brush" else "brush")
        elif slot == "spotlight":
            if multi_col and style.spotlight_mode == "spotlight":
                wrapped_to_next_slot = True
                style = replace(style, spotlight_mode="magnifier")
            else:
                style = replace(
                    style,
                    spotlight_mode="spotlight" if style.spotlight_mode == "magnifier" else "magnifier",
                )
        elif multi_col:
            wrapped_to_next_slot = True

        target_slot = slot
        if wrapped_to_next_slot and col_info is not None and multi_col is not None:
            col_idx, col_slots = col_info
            next_slot = col_slots[(col_slots.index(slot) + 1) % len(col_slots)]
            self._column_selected_slot[col_idx] = next_slot
            target_slot = next_slot
            self._relayout_tool_columns()

        self.style_changed.emit(style.normalized())
        if self._active_tool != target_slot:
            self.tool_selected.emit(target_slot)

    def _on_subbar_style_changed(self, style: AnnotationStyle) -> None:
        self._style = style
        for btn in self.tool_buttons.values():
            btn.set_annotation_style(style)
        self.style_changed.emit(style)

    @property
    def visible_tool_slots(self) -> tuple[str, ...]:
        return self._visible_tool_slots

    @property
    def tool_columns(self) -> tuple[tuple[str, ...], ...]:
        return self._tool_columns

    def _relayout_tool_columns(self) -> None:
        for slot, btn in self.tool_buttons.items():
            self._main_row.removeWidget(btn)
            btn.setVisible(False)
            btn.has_caret = btn._base_has_caret
        for col_idx, col in enumerate(self._tool_columns):
            head = self._column_selected_slot.get(col_idx, col[0])
            if head not in col:
                head = col[0]
                self._column_selected_slot[col_idx] = head
            btn = self.tool_buttons[head]
            if len(col) > 1:
                btn.has_caret = True
            self._main_row.insertWidget(1 + col_idx, btn)
            btn.setVisible(True)
        self._main_dividers[0].setVisible(bool(self._tool_columns))

    def set_visible_tool_slots(
        self,
        raw_or_slots: str | tuple[str, ...] | list[str] | tuple[tuple[str, ...], ...],
    ) -> None:
        if isinstance(raw_or_slots, str):
            cols = parse_mark_toolbar_columns(raw_or_slots)
        else:
            norm_cols: list[tuple[str, ...]] = []
            seen: set[str] = set()
            for item in raw_or_slots:
                if isinstance(item, str):
                    if item in self.tool_buttons and item not in seen:
                        seen.add(item)
                        norm_cols.append((item,))
                else:
                    sub = tuple(s for s in item if s in self.tool_buttons and s not in seen)
                    for s in sub:
                        seen.add(s)
                    if sub:
                        norm_cols.append(sub)
            cols = tuple(norm_cols)
        ordered = tuple(s for col in cols for s in col)
        self._tool_columns = cols
        self._visible_tool_slots = ordered
        new_heads: dict[int, str] = {}
        for idx, col in enumerate(cols):
            if self._active_tool in col:
                new_heads[idx] = self._active_tool
            else:
                prev = self._column_selected_slot.get(idx)
                new_heads[idx] = prev if prev in col else col[0]
        self._column_selected_slot = new_heads
        self._relayout_tool_columns()
        if self._active_tool is not None and self._active_tool not in ordered:
            self._active_tool = None
            self.subbar.hide()
        self.adjustSize()
        self.update()

    def _on_function_action_clicked(self, action: str) -> None:
        self.close_secondary_bar()
        self.action_requested.emit(action)

    @property
    def always_show_actions(self) -> tuple[str, ...]:
        return self._always_show_actions

    @property
    def secondary_actions(self) -> tuple[str, ...]:
        return self._secondary_actions

    def _update_right_divider_visibility(self) -> None:
        has_right = (
            bool(self._always_show_actions)
            or not self.more_button.isHidden()
            or not self.qrcode_button.isHidden()
        )
        self._main_dividers[1].setVisible(has_right)

    def set_function_buttons_config(
        self,
        raw_config: str = DEFAULT_CAPTURE_FUNCTION_BUTTONS,
        *,
        display_secondary: bool = True,
    ) -> None:
        always_show, in_more, _hidden = partition_capture_function_buttons(raw_config)
        show_secondary_entry = bool(display_secondary) and bool(in_more)
        self._function_config_raw = str(raw_config)
        self._display_secondary = bool(display_secondary)
        self._always_show_actions = always_show
        self._secondary_actions = in_more

        for btn in self.buttons.values():
            self._main_row.removeWidget(btn)
        self._main_row.removeWidget(self.more_button)
        self.secondary_bar.set_buttons([])

        for btn in self.buttons.values():
            btn.setParent(self)
            btn.setProperty("BtnActionArea", 0x400)
            btn.setVisible(False)

        for action in always_show:
            btn = self.buttons[action]
            btn.setParent(self)
            btn.setProperty("BtnActionArea", _MAIN_ACTION_AREA)
            self._main_row.addWidget(btn)
            btn.setVisible(True)

        if show_secondary_entry:
            self._main_row.addWidget(self.more_button)
            self.more_button.setVisible(True)
            self.secondary_bar.set_buttons([self.buttons[act] for act in in_more])
        else:
            self.more_button.setVisible(False)
            self.more_button.set_active(False)
            self.secondary_bar.hide()

        self._update_right_divider_visibility()
        self.adjustSize()
        self.update()

    def toggle_secondary_bar(self) -> None:
        if self.more_button.isHidden() or not self._secondary_actions:
            self.close_secondary_bar()
            return
        target = self.secondary_bar.isHidden()
        self.secondary_bar.setVisible(target)
        self.more_button.set_active(target)
        self.adjustSize()
        self.update()

    def close_secondary_bar(self) -> None:
        if not self.secondary_bar.isHidden() or self.more_button.active:
            self.secondary_bar.hide()
            self.more_button.set_active(False)
            self.adjustSize()
            self.update()

    def sync_qrcode_state(self, visible: bool, active: bool) -> None:
        self.qrcode_button.set_active(active)
        if self.qrcode_button.isHidden() == bool(visible):
            self.qrcode_button.setVisible(bool(visible))
            self._update_right_divider_visibility()
            self.adjustSize()
            self.update()

    def sync_watermark_state(self, wm_state: WatermarkState) -> None:
        self.subbar.sync_watermark_state(wm_state)

    def sync_auto_mosaic_state(self, am_state: AutoMosaicState) -> None:
        self.subbar.sync_auto_mosaic_state(am_state)

    def sync_annotation_state(
        self,
        active_tool: str | None,
        style: AnnotationStyle,
        can_undo: bool,
    ) -> None:
        self._active_tool = active_tool
        self._style = style
        self.undo_button.setEnabled(bool(can_undo))
        if active_tool is not None:
            col_info = self._find_column_for_slot(active_tool)
            if col_info is not None and self._column_selected_slot.get(col_info[0]) != active_tool:
                self._column_selected_slot[col_info[0]] = active_tool
                self._relayout_tool_columns()
        for slot, btn in self.tool_buttons.items():
            btn.set_annotation_style(style)
            btn.set_active(slot == active_tool)
        if active_tool is None:
            self.subbar._style = style
            self.subbar.hide()
        else:
            self.subbar.sync(active_tool, style)
            self.subbar.show()
        self.adjustSize()
        self.update()

    def main_bar_rect(self) -> QRectF:
        bar_h = float(2 * round(4 * self._icon_scale) + round(34 * self._icon_scale) - 1)
        return QRectF(0.5, 0.5, max(1.0, self.width() - 1.0), bar_h)

    def contains_local_point(self, toolbar_local: QPointF) -> bool:
        if self.main_bar_rect().contains(toolbar_local):
            return True
        if self.subbar.isVisible() and QRectF(self.subbar.geometry()).contains(toolbar_local):
            return True
        if self.secondary_bar.isVisible() and QRectF(self.secondary_bar.geometry()).contains(toolbar_local):
            return True
        return False

    def moveEvent(self, event) -> None:
        super().moveEvent(event)
        self.update()
        if self.subbar.isVisible():
            self.subbar.update()
        if self.secondary_bar.isVisible():
            self.secondary_bar.update()

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        paint_frosted_overlay_panel(
            painter,
            self,
            self.main_bar_rect(),
            effect=_resolve_widget_glass_effect(self),
            radius=9.0,
            dark=False,
        )
        painter.end()

    def mousePressEvent(self, event) -> None:
        if not self.contains_local_point(event.position()):
            event.ignore()
            return
        event.accept()

    def mouseMoveEvent(self, event) -> None:
        if not self.contains_local_point(event.position()):
            event.ignore()
            return
        event.accept()

    def mouseReleaseEvent(self, event) -> None:
        if not self.contains_local_point(event.position()):
            event.ignore()
            return
        event.accept()

    def mouseDoubleClickEvent(self, event) -> None:
        if not self.contains_local_point(event.position()):
            event.ignore()
            return
        event.accept()

    def contextMenuEvent(self, event) -> None:
        if self.contains_local_point(QPointF(event.pos())):
            widget = self.childAt(event.pos())
            if isinstance(widget, CaptureActionButton):
                action = widget.action
                self.customize_requested.emit(action if action in self.buttons else "")
                event.accept()
                return
            if widget is None:
                self.customize_requested.emit("")
                event.accept()
                return
        event.ignore()
