"""Screenshot toolbar function buttons order & visibility editor (`AdjustmentFunctionButtons`, REA `0x1401e2ee0` / `0x1401e24e0` / `0x1401e4390` / `0x1401e47c0`)."""
from __future__ import annotations

from PySide6.QtCore import QPoint, QPointF, QSignalBlocker, Qt, Signal
from PySide6.QtGui import QColor, QPainter, QPen
from PySide6.QtWidgets import (
    QApplication,
    QComboBox,
    QFrame,
    QHBoxLayout,
    QLabel,
    QPushButton,
    QScrollArea,
    QVBoxLayout,
    QWidget,
)

from core.capture_function_buttons import (
    CAPTURE_FUNCTION_LABELS,
    DEFAULT_CAPTURE_FUNCTION_BUTTONS,
    FUNCTION_BUTTON_VISIBILITY_CHOICES,
    format_capture_function_buttons,
    parse_capture_function_buttons,
)
from ui.capture_toolbar import render_capture_action_pixmap
from ui.glass import GlassCard, GlassDialog

DRAG_PLACEHOLDER_STYLESHEET = "background-color: rgba(0, 120, 215, 0.3); border-radius: 4px;"


class _DragHandleLabel(QWidget):
    """`HandleIcon` (`20x20`, `Qt::SizeAllCursor` = 9) matching REA `0x1401e24e0`."""

    drag_started = Signal(QPoint)
    drag_moved = Signal(QPoint)
    drag_finished = Signal()

    def __init__(self, parent: QWidget) -> None:
        super().__init__(parent)
        self.setObjectName("HandleIcon")
        self.setFixedSize(20, 20)
        self.setCursor(Qt.CursorShape.SizeAllCursor)
        self._press_global: QPoint | None = None
        self._dragging = False

    def mousePressEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton:
            self._press_global = event.globalPosition().toPoint()
            self._dragging = False
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event) -> None:
        if self._press_global is not None and (event.buttons() & Qt.MouseButton.LeftButton):
            gp = event.globalPosition().toPoint()
            if not self._dragging and (gp - self._press_global).manhattanLength() >= max(3, QApplication.startDragDistance() // 2):
                self._dragging = True
                self.drag_started.emit(gp)
            if self._dragging:
                self.drag_moved.emit(gp)
            event.accept()
            return
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton and self._press_global is not None:
            was_dragging = self._dragging
            self._press_global = None
            self._dragging = False
            if was_dragging:
                self.drag_finished.emit()
            event.accept()
            return
        super().mouseReleaseEvent(event)

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor("#8c939d"))
        for gx in (7.0, 13.0):
            for gy in (5.0, 10.0, 15.0):
                painter.drawEllipse(QPointF(gx, gy), 1.35, 1.35)
        painter.end()


class _ActionItemRow(QFrame):
    """`ActionItemWidget` (`0x1401e24e0`) with `HandleIcon`, `ActionIcon`, `NameLabel` & `VisibilityCombo`."""

    drag_started = Signal(object, QPoint)
    drag_moved = Signal(object, QPoint)
    drag_finished = Signal(object)

    def __init__(self, action: str, vis: int, idx: int, total: int, editor: "FunctionButtonsEditorDialog", parent: QWidget) -> None:
        super().__init__(parent)
        self.action = action
        self._press_global: QPoint | None = None
        self._dragging = False
        self.setObjectName(f"ActionItemWidget_{action}")
        row_layout = QHBoxLayout(self)
        row_layout.setContentsMargins(8, 4, 8, 4)
        row_layout.setSpacing(8)

        self.handle_icon = _DragHandleLabel(self)
        self.handle_icon.drag_started.connect(lambda gp: self.drag_started.emit(self, gp))
        self.handle_icon.drag_moved.connect(lambda gp: self.drag_moved.emit(self, gp))
        self.handle_icon.drag_finished.connect(lambda: self.drag_finished.emit(self))
        row_layout.addWidget(self.handle_icon)

        self.action_icon = QLabel(self)
        self.action_icon.setObjectName("ActionIcon")
        self.action_icon.setFixedSize(24, 24)
        self.action_icon.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.action_icon.setPixmap(render_capture_action_pixmap(action, 20))
        row_layout.addWidget(self.action_icon)

        self.name_label = QLabel(CAPTURE_FUNCTION_LABELS.get(action, action), self)
        self.name_label.setObjectName("NameLabel")
        row_layout.addWidget(self.name_label, 1)

        up_btn = QPushButton("↑", self)
        up_btn.setObjectName("BtnMoveUp")
        up_btn.setToolTip("上移")
        up_btn.setFixedWidth(28)
        up_btn.setEnabled(idx > 0)
        up_btn.clicked.connect(lambda _=False, a=action: editor.move_action(a, -1))
        row_layout.addWidget(up_btn)

        down_btn = QPushButton("↓", self)
        down_btn.setObjectName("BtnMoveDown")
        down_btn.setToolTip("下移")
        down_btn.setFixedWidth(28)
        down_btn.setEnabled(idx < total - 1)
        down_btn.clicked.connect(lambda _=False, a=action: editor.move_action(a, 1))
        row_layout.addWidget(down_btn)

        self.combo = QComboBox(self)
        self.combo.setObjectName("VisibilityCombo")
        self.combo.setSizeAdjustPolicy(QComboBox.SizeAdjustPolicy.AdjustToContents)
        self.combo.setMaxVisibleItems(3)
        for label, code in FUNCTION_BUTTON_VISIBILITY_CHOICES:
            self.combo.addItem(label, code)
        with QSignalBlocker(self.combo):
            self.combo.setCurrentIndex(max(0, self.combo.findData(vis)))
        self.combo.currentIndexChanged.connect(
            lambda _i=0, cb=self.combo, a=action: editor.set_action_visibility(a, int(cb.currentData()))
        )
        row_layout.addWidget(self.combo)

    def mousePressEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton:
            self._press_global = event.globalPosition().toPoint()
            self._dragging = False
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event) -> None:
        if self._press_global is not None and (event.buttons() & Qt.MouseButton.LeftButton):
            gp = event.globalPosition().toPoint()
            if not self._dragging and (gp - self._press_global).manhattanLength() >= max(4, QApplication.startDragDistance()):
                self._dragging = True
                self.drag_started.emit(self, gp)
            if self._dragging:
                self.drag_moved.emit(self, gp)
            event.accept()
            return
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton and self._press_global is not None:
            was_dragging = self._dragging
            self._press_global = None
            self._dragging = False
            if was_dragging:
                self.drag_finished.emit(self)
            event.accept()
            return
        super().mouseReleaseEvent(event)


class FunctionButtonsEditorDialog(GlassDialog):
    """Clean-room implementation of `EditButtonsDialog` (`0x1401e2ee0` / `0x1401e32e0` / `0x1401e4390` / `0x1401e47c0`)."""

    _themed_caption = True
    buttons_changed = Signal(str)

    def __init__(
        self,
        initial_value: str = DEFAULT_CAPTURE_FUNCTION_BUTTONS,
        parent: QWidget | None = None,
        *,
        effect: str = "liquid",
        theme_color: str = "#ff3388ff",
        confirm_changes: bool = False,
    ) -> None:
        super().__init__(parent, effect, theme_color)
        self.setObjectName("EditButtonsDialog")
        self.setWindowTitle("自定义截图工具栏")
        self.setWindowFlag(Qt.WindowType.WindowStaysOnTopHint, True)
        self.setMinimumWidth(490)

        self._entries: list[tuple[str, int]] = list(parse_capture_function_buttons(initial_value))
        self._row_widgets: list[_ActionItemRow] = []
        self._dragged_row: _ActionItemRow | None = None
        self._drag_origin_index: int = -1
        self._drag_placeholder_index: int = -1
        self._drag_placeholder: QWidget | None = None
        self._drag_floating_label: QLabel | None = None
        self._drag_grab_offset = QPoint(10, 14)

        root = QVBoxLayout(self)
        root.setContentsMargins(16, 16, 16, 14)
        root.setSpacing(10)

        items_card = GlassCard(self, effect)
        items_card.setObjectName("ActionItemsContainer")
        items_layout = QVBoxLayout(items_card)
        items_layout.setContentsMargins(8, 8, 8, 8)
        items_layout.setSpacing(4)
        self._rows_view = QScrollArea(items_card)
        self._rows_view.setFrameShape(QFrame.Shape.NoFrame)
        self._rows_view.setWidgetResizable(True)
        self._rows_view.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self._rows_host = QWidget()
        self._rows_layout = QVBoxLayout(self._rows_host)
        self._rows_layout.setContentsMargins(0, 0, 0, 0)
        self._rows_layout.setSpacing(4)
        self._rows_view.setWidget(self._rows_host)
        items_layout.addWidget(self._rows_view)
        root.addWidget(items_card)

        tips = QLabel("拖动调整顺序。选择主工具栏、更多功能或隐藏。", self)
        tips.setObjectName("DragTipsLabel")
        tips.setStyleSheet("color: #6b7280; font-size: 12px;")
        root.addWidget(tips)

        footer = QWidget(self)
        footer.setObjectName("ButtonsContainer")
        footer_layout = QHBoxLayout(footer)
        footer_layout.setContentsMargins(0, 4, 0, 0)
        footer_layout.setSpacing(8)
        footer_layout.addStretch(1)
        self.restore_button = QPushButton("恢复默认", footer)
        self.restore_button.setObjectName("BtnRestore")
        self.restore_button.clicked.connect(self.restore_defaults)
        footer_layout.addWidget(self.restore_button)
        if confirm_changes:
            cancel_button = QPushButton("取消", footer)
            cancel_button.clicked.connect(self.reject)
            footer_layout.addWidget(cancel_button)
        self.close_button = QPushButton("完成", footer)
        self.close_button.clicked.connect(self.accept)
        footer_layout.addWidget(self.close_button)
        root.addWidget(footer)

        self._rebuild_rows()

    def value(self) -> str:
        return format_capture_function_buttons(self._entries)

    def entries(self) -> tuple[tuple[str, int], ...]:
        return tuple(self._entries)

    def focus_action(self, action: str) -> None:
        row = next((row for row in self._row_widgets if row.action == action), None)
        if row is not None:
            self._rows_view.ensureWidgetVisible(row)
            row.combo.setFocus()

    def setValue(self, raw: str) -> None:
        parsed = list(parse_capture_function_buttons(raw))
        if parsed != self._entries:
            self._entries = parsed
            self._rebuild_rows()

    def drag_move_action(self, action: str, target_index: int) -> bool:
        """Move `action` directly to `target_index` (matching `0x1401e47c0` `FUN_1401e5880`)."""
        idx = next((i for i, (act, _) in enumerate(self._entries) if act == action), -1)
        if idx < 0:
            return False
        clamped = max(0, min(len(self._entries) - 1, int(target_index)))
        if clamped == idx:
            return False
        item = self._entries.pop(idx)
        self._entries.insert(clamped, item)
        self._rebuild_rows()
        self._rows_view.ensureWidgetVisible(self._row_widgets[clamped])
        self.buttons_changed.emit(self.value())
        return True

    def move_action(self, action: str, delta: int) -> bool:
        if delta == 0:
            return False
        idx = next((i for i, (act, _) in enumerate(self._entries) if act == action), -1)
        if idx < 0:
            return False
        return self.drag_move_action(action, idx + int(delta))

    def set_action_visibility(self, action: str, visibility: int) -> bool:
        vis = int(visibility)
        if vis not in (0, 1, 2):
            return False
        idx = next((i for i, (act, _) in enumerate(self._entries) if act == action), -1)
        if idx < 0:
            return False
        cur_act, cur_vis = self._entries[idx]
        if cur_vis == vis:
            return False
        self._entries[idx] = (cur_act, vis)
        self.restore_button.setEnabled(self.value() != DEFAULT_CAPTURE_FUNCTION_BUTTONS)
        self.buttons_changed.emit(self.value())
        return True

    def restore_defaults(self) -> None:
        default_entries = list(parse_capture_function_buttons(DEFAULT_CAPTURE_FUNCTION_BUTTONS))
        if self._entries != default_entries:
            self._entries = default_entries
            self._rebuild_rows()
            self.buttons_changed.emit(self.value())

    def _cleanup_drag_visuals(self) -> None:
        if self._drag_floating_label is not None:
            self._drag_floating_label.hide()
            self._drag_floating_label.deleteLater()
            self._drag_floating_label = None
        if self._drag_placeholder is not None:
            self._rows_layout.removeWidget(self._drag_placeholder)
            self._drag_placeholder.hide()
            self._drag_placeholder.deleteLater()
            self._drag_placeholder = None
        self._dragged_row = None
        self._drag_origin_index = -1
        self._drag_placeholder_index = -1

    def _on_row_drag_started(self, row: _ActionItemRow, global_pos: QPoint) -> None:
        if row not in self._row_widgets:
            return
        self._cleanup_drag_visuals()
        idx = self._row_widgets.index(row)
        self._dragged_row = row
        self._drag_origin_index = idx
        self._drag_placeholder_index = idx
        self._drag_grab_offset = row.mapFromGlobal(global_pos)

        snap = row.grab()
        floating = QLabel(None, Qt.WindowType.ToolTip | Qt.WindowType.FramelessWindowHint)
        floating.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, True)
        floating.setPixmap(snap)
        floating.setWindowOpacity(0.9)
        floating.move(global_pos - self._drag_grab_offset)
        floating.show()
        self._drag_floating_label = floating

        placeholder = QWidget(self._rows_host)
        placeholder.setObjectName("DragPlaceholder")
        placeholder.setFixedHeight(max(28, row.height()))
        placeholder.setStyleSheet(DRAG_PLACEHOLDER_STYLESHEET)
        self._drag_placeholder = placeholder

        row.hide()
        self._rows_layout.insertWidget(idx, placeholder)

    def _on_row_drag_moved(self, row: _ActionItemRow, global_pos: QPoint) -> None:
        if row is not self._dragged_row or self._drag_placeholder is None:
            return
        if self._drag_floating_label is not None:
            self._drag_floating_label.move(global_pos - self._drag_grab_offset)

        local_y = self._rows_host.mapFromGlobal(global_pos).y()
        other_rows = [w for w in self._row_widgets if w is not row]
        insert_idx = len(other_rows)
        for i, w in enumerate(other_rows):
            mid_y = w.geometry().center().y()
            if local_y < mid_y:
                insert_idx = i
                break

        if insert_idx != self._drag_placeholder_index:
            self._drag_placeholder_index = insert_idx
            while self._rows_layout.count():
                self._rows_layout.takeAt(0)
            pos = 0
            for w in other_rows:
                if pos == insert_idx:
                    self._rows_layout.addWidget(self._drag_placeholder)
                self._rows_layout.addWidget(w)
                pos += 1
            if insert_idx >= len(other_rows):
                self._rows_layout.addWidget(self._drag_placeholder)

    def _on_row_drag_finished(self, row: _ActionItemRow) -> None:
        if row is not self._dragged_row:
            return
        target_idx = self._drag_placeholder_index
        origin_idx = self._drag_origin_index
        action = row.action
        row.show()
        self._cleanup_drag_visuals()
        if target_idx >= 0 and target_idx != origin_idx:
            self.drag_move_action(action, target_idx)
        else:
            self._rebuild_rows()

    def closeEvent(self, event) -> None:
        self._cleanup_drag_visuals()
        super().closeEvent(event)

    @staticmethod
    def _clear_layout(layout) -> None:
        while layout.count():
            item = layout.takeAt(0)
            widget = item.widget()
            if widget is not None:
                widget.hide()
                widget.deleteLater()

    def _rebuild_rows(self) -> None:
        self._cleanup_drag_visuals()
        self._row_widgets.clear()
        self._clear_layout(self._rows_layout)
        total = len(self._entries)
        for idx, (action, vis) in enumerate(self._entries):
            row = _ActionItemRow(action, vis, idx, total, self, self._rows_host)
            row.drag_started.connect(self._on_row_drag_started)
            row.drag_moved.connect(self._on_row_drag_moved)
            row.drag_finished.connect(self._on_row_drag_finished)
            self._row_widgets.append(row)
            self._rows_layout.addWidget(row)

        self.restore_button.setEnabled(self.value() != DEFAULT_CAPTURE_FUNCTION_BUTTONS)
        minimum_row_width = max(row.minimumSizeHint().width() for row in self._row_widgets)
        self._rows_view.setMinimumWidth(
            minimum_row_width + self._rows_view.verticalScrollBar().sizeHint().width()
        )
        screen = self.screen()
        if screen is not None:
            height = max(100, screen.availableGeometry().height() - 150)
            self._rows_view.setFixedHeight(min(height, self._rows_layout.sizeHint().height()))
        self.adjustSize()


class FunctionButtonsConfigButton(QWidget):
    """Settings row widget for `AdjustmentFunctionButtons` (`ConfActionGroupEdit`, REA `0x140034700`)."""

    valueChanged = Signal(str)

    def __init__(
        self,
        value: str = DEFAULT_CAPTURE_FUNCTION_BUTTONS,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self._value = format_capture_function_buttons(parse_capture_function_buttons(value))
        self._dialog: FunctionButtonsEditorDialog | None = None
        self.material = lambda: "liquid"
        self.theme_color_provider = lambda: "#ff3388ff"

        layout = QHBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(8)
        self.edit_button = QPushButton("编辑按钮", self)
        self.edit_button.setObjectName("editFunctionButtons")
        self.edit_button.clicked.connect(self.open_editor)
        layout.addWidget(self.edit_button)
        layout.addStretch(1)

    def value(self) -> str:
        return self._value

    def setValue(self, value: str) -> None:
        normalized = format_capture_function_buttons(parse_capture_function_buttons(value))
        self._value = normalized
        if self._dialog is not None:
            self._dialog.setValue(normalized)

    def open_editor(self) -> FunctionButtonsEditorDialog:
        if self._dialog is not None:
            if self._dialog.isMinimized():
                self._dialog.showNormal()
            else:
                self._dialog.show()
            self._dialog.raise_()
            self._dialog.activateWindow()
            return self._dialog
        dlg = FunctionButtonsEditorDialog(
            self._value,
            self.window(),
            effect=self.material(),
            theme_color=self.theme_color_provider(),
        )
        dlg.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        dlg.buttons_changed.connect(self._on_dialog_changed)
        dlg.destroyed.connect(self._on_dialog_destroyed)
        self._dialog = dlg
        dlg.show()
        dlg.raise_()
        dlg.activateWindow()
        return dlg

    def _on_dialog_changed(self, updated: str) -> None:
        if updated != self._value:
            self._value = updated
            self.valueChanged.emit(updated)

    def _on_dialog_destroyed(self, *_) -> None:
        self._dialog = None

    def shutdown(self) -> None:
        if self._dialog is not None:
            self._dialog.close()
            self._dialog = None
