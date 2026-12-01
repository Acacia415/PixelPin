"""Floating annotation toolbar for PinWindow (`ActionsBar` mode 2, REA `0x1400c3900`)."""
from __future__ import annotations

from dataclasses import replace

from PySide6.QtCore import QPoint, QRect, QRectF, Qt, Signal
from PySide6.QtGui import QColor, QPainter, QPen
from PySide6.QtWidgets import QApplication, QHBoxLayout, QLayout, QVBoxLayout, QWidget

from core.annotations import (
    DEFAULT_MARK_TOOLBAR_BUTTONS,
    TOOL_SLOTS,
    AnnotationStyle,
    parse_mark_toolbar_columns,
)
from core.auto_mosaic import AutoMosaicState
from core.watermark import WatermarkState
from ui.capture_toolbar import (
    AnnotationSubBar,
    AnnotationToolButton,
    CaptureActionButton,
    _ToolbarDivider,
    _resolve_widget_glass_effect,
)
from ui.glass import paint_glass
from ui.theme import VALID_TOOLBAR_ICON_SIZES, toolbar_icon_scale


class PinMarkupToolbar(QWidget):
    """Top-level floating markup bar attached below/above a `PinWindow` (`0x1400c3900`)."""

    tool_selected = Signal(object)
    style_changed = Signal(object)
    undo_requested = Signal()
    clear_requested = Signal()
    save_requested = Signal()
    done_requested = Signal()
    watermark_text_requested = Signal()
    watermark_state_changed = Signal(object)
    auto_mosaic_state_changed = Signal(object)

    def __init__(self, pin: QWidget, *, icon_size_level: int | None = None) -> None:
        super().__init__(
            None,
            Qt.WindowType.Tool
            | Qt.WindowType.FramelessWindowHint,
        )
        self.pin = pin
        self.setObjectName("pinMarkupToolbar")
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating)
        self._active_tool: str | None = None
        self._style = AnnotationStyle()
        self._icon_size_level = 1
        self._icon_scale = 1.0
        self._visible_tool_slots: tuple[str, ...] = TOOL_SLOTS
        self._tool_columns: tuple[tuple[str, ...], ...] = tuple((s,) for s in TOOL_SLOTS)
        self._column_selected_slot: dict[int, str] = {i: s for i, s in enumerate(TOOL_SLOTS)}

        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        root.setSpacing(4)
        root.setSizeConstraint(QLayout.SizeConstraint.SetFixedSize)

        main_row = QHBoxLayout()
        self._main_row = main_row
        main_row.setContentsMargins(6, 4, 6, 4)
        main_row.setSpacing(0)
        root.addLayout(main_row)

        self.tool_buttons: dict[str, AnnotationToolButton] = {}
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
            btn = AnnotationToolButton(slot, label, hint, has_caret, self)
            btn.clicked.connect(lambda checked=False, value=slot: self._on_tool_clicked(value))
            btn.submode_cycle_requested.connect(self._on_submode_cycled)
            self.tool_buttons[slot] = btn
            main_row.addWidget(btn)

        div1 = _ToolbarDivider(self)
        main_row.addWidget(div1)

        self.undo_button = CaptureActionButton("undo", "撤销标注", "Ctrl+Z", self)
        self.undo_button.setEnabled(False)
        self.undo_button.clicked.connect(lambda checked=False: self.undo_requested.emit())
        main_row.addWidget(self.undo_button)

        div2 = _ToolbarDivider(self)
        main_row.addWidget(div2)
        self._dividers = (div1, div2)

        self.save_button = CaptureActionButton("save", "保存图像", "Ctrl+S", self)
        self.save_button.clicked.connect(lambda checked=False: self.save_requested.emit())
        main_row.addWidget(self.save_button)

        self.done_button = CaptureActionButton("done", "完成", "Esc", self)
        self.done_button.clicked.connect(lambda checked=False: self.done_requested.emit())
        main_row.addWidget(self.done_button)

        self.subbar = AnnotationSubBar(self)
        self.subbar.hide()
        self.subbar.style_changed.connect(self._on_subbar_style_changed)
        self.subbar.clear_requested.connect(self.clear_requested.emit)
        self.subbar.watermark_text_requested.connect(self.watermark_text_requested.emit)
        self.subbar.watermark_state_changed.connect(self.watermark_state_changed.emit)
        self.subbar.auto_mosaic_state_changed.connect(self.auto_mosaic_state_changed.emit)
        root.addWidget(self.subbar, 0, Qt.AlignmentFlag.AlignLeft)

        if icon_size_level is None:
            app = QApplication.instance()
            prop = app.property("toolbarIconSizeLevel") if app is not None else None
            icon_size_level = prop if type(prop) is int and prop in VALID_TOOLBAR_ICON_SIZES else 1
        self.set_icon_size_level(icon_size_level)

    def set_icon_size_level(self, level: int) -> None:
        normalized = level if type(level) is int and level in VALID_TOOLBAR_ICON_SIZES else 1
        scale = toolbar_icon_scale(normalized)
        self._icon_size_level = normalized
        self._icon_scale = scale
        mx = round(6 * scale)
        my = round(4 * scale)
        self._main_row.setContentsMargins(mx, my, mx, my)
        for btn in self.tool_buttons.values():
            btn.set_icon_scale(scale)
        for div in self._dividers:
            div.set_icon_scale(scale)
        self.undo_button.set_icon_scale(scale)
        self.save_button.set_icon_scale(scale)
        self.done_button.set_icon_scale(scale)
        self.subbar.set_icon_scale(scale)
        self.adjustSize()
        self.update()

    @property
    def visible_tool_slots(self) -> tuple[str, ...]:
        return self._visible_tool_slots

    @property
    def tool_columns(self) -> tuple[tuple[str, ...], ...]:
        return self._tool_columns

    def _find_column_for_slot(self, slot: str) -> tuple[int, tuple[str, ...]] | None:
        for idx, col in enumerate(self._tool_columns):
            if slot in col:
                return idx, col
        return None

    def _relayout_tool_columns(self) -> None:
        for btn in self.tool_buttons.values():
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
            self._main_row.insertWidget(col_idx, btn)
            btn.setVisible(True)
        self._dividers[0].setVisible(bool(self._tool_columns))

    def set_visible_tool_slots(
        self,
        raw_or_slots: str | tuple[str, ...] | list[str] | tuple[tuple[str, ...], ...] = DEFAULT_MARK_TOOLBAR_BUTTONS,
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

    def _on_tool_clicked(self, slot: str) -> None:
        target = None if self._active_tool == slot else slot
        self.tool_selected.emit(target)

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

    def sync_watermark_state(self, wm_state: WatermarkState) -> None:
        self.subbar.sync_watermark_state(wm_state)
        self.adjustSize()
        self.reposition()
        self.update()

    def sync_auto_mosaic_state(self, am_state: AutoMosaicState) -> None:
        self.subbar.sync_auto_mosaic_state(am_state)
        self.adjustSize()
        self.reposition()
        self.update()

    def sync_state(self, active_tool: str | None, style: AnnotationStyle, can_undo: bool) -> None:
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
        self.reposition()
        self.update()

    def sync_topmost(self, topmost: bool) -> None:
        was_vis = self.isVisible()
        flags = self.windowFlags()
        if topmost:
            flags |= Qt.WindowType.WindowStaysOnTopHint
        else:
            flags &= ~Qt.WindowType.WindowStaysOnTopHint
        if flags != self.windowFlags():
            self.setWindowFlags(flags)
            if was_vis:
                self.show()

    def main_bar_rect(self) -> QRectF:
        bar_h = float(2 * round(4 * self._icon_scale) + round(34 * self._icon_scale) - 1)
        return QRectF(0.5, 0.5, max(1.0, self.width() - 1.0), bar_h)

    def reposition(self) -> None:
        if not self.pin.isVisible():
            return
        self.adjustSize()
        pin_geo: QRect = self.pin.geometry()
        margin = int(getattr(self.pin, "MARGIN", 18))
        content = pin_geo.adjusted(margin, margin, -margin, -margin)
        screen = QApplication.screenAt(content.center()) or QApplication.primaryScreen()
        avail = screen.availableGeometry() if screen is not None else QRect(-10000, -10000, 20000, 20000)

        gap = 6
        x = content.right() - self.width() + 1
        x = max(avail.left() + 4, min(x, avail.right() - self.width() - 4))
        below_y = content.bottom() + 1 + gap
        above_y = content.top() - gap - self.height()
        if below_y + self.height() <= avail.bottom() - 4:
            y = below_y
        elif above_y >= avail.top() + 4:
            y = above_y
        else:
            y = max(avail.top() + 4, min(below_y, avail.bottom() - self.height() - 4))
        self.move(QPoint(x, y))

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        paint_glass(
            painter,
            self.main_bar_rect(),
            effect=_resolve_widget_glass_effect(self),
            radius=9,
            card=True,
            dark=False,
        )
        painter.end()
