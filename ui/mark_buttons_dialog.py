"""Annotation toolbar multi-column & recycle editor (`BtnEditItemGroupConfigWidget`, REA `0x1401ea170` / `0x1401ea5b0` / `0x1401ebb20` / `0x1401f00c0`)."""
from __future__ import annotations

from typing import Sequence

from PySide6.QtCore import QMimeData, QPoint, QPointF, Qt, Signal
from PySide6.QtGui import QColor, QDrag, QPainter, QPen
from PySide6.QtWidgets import (
    QApplication,
    QFrame,
    QHBoxLayout,
    QLabel,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

from core.annotations import (
    DEFAULT_MARK_TOOLBAR_BUTTONS,
    MARK_TOOL_LABELS,
    TOOL_SLOTS,
    format_mark_toolbar_columns,
    parse_mark_toolbar_columns,
)
from ui.capture_toolbar import render_annotation_tool_pixmap
from ui.glass import GlassCard, GlassDialog

MIME_MARK_SLOT = "application/x-pixelpin-mark-slot"
MIME_MARK_COLUMN = "application/x-pixelpin-mark-column"


class _ColumnHandleWidget(QWidget):
    """`ColumnHandle` (`20x20`, `Qt::SizeAllCursor` = 9, rotated 90 deg) matching REA `0x1401f00c0`."""

    def __init__(self, column_index: int, parent: QWidget) -> None:
        super().__init__(parent)
        self.column_index = column_index
        self.setObjectName("ColumnHandle")
        self.setFixedSize(24, 20)
        self.setCursor(Qt.CursorShape.SizeAllCursor)
        self.setToolTip("左右拖动调整整列顺序")
        self._press_pos: QPoint | None = None

    def mousePressEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton:
            self._press_pos = event.position().toPoint()
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event) -> None:
        if self._press_pos is not None and (event.buttons() & Qt.MouseButton.LeftButton):
            if (event.position().toPoint() - self._press_pos).manhattanLength() >= max(
                4, QApplication.startDragDistance() // 2
            ):
                self._press_pos = None
                drag = QDrag(self)
                mime = QMimeData()
                mime.setData(MIME_MARK_COLUMN, str(self.column_index).encode("utf-8"))
                drag.setMimeData(mime)
                col_widget = self.parentWidget()
                if col_widget is not None and col_widget.parentWidget() is not None:
                    drag.setPixmap(col_widget.parentWidget().grab())
                drag.exec(Qt.DropAction.MoveAction)
            event.accept()
            return
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event) -> None:
        self._press_pos = None
        super().mouseReleaseEvent(event)

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor("#8c939d"))
        for gx in (7.0, 12.0, 17.0):
            for gy in (7.0, 13.0):
                painter.drawEllipse(QPointF(gx, gy), 1.35, 1.35)
        painter.end()


class _MarkToolChip(QFrame):
    """Draggable tool icon chip inside `EditItemColumn` or `RecycleIconsWidget`."""

    clicked = Signal(str)
    hide_requested = Signal(str)

    def __init__(self, slot: str, *, in_recycle: bool = False, is_primary: bool = True, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.slot = slot
        self.in_recycle = in_recycle
        self._press_pos: QPoint | None = None
        label_txt = MARK_TOOL_LABELS.get(slot, slot)
        self.setObjectName(f"recycleSlot_{slot}" if in_recycle else f"activeSlot_{slot}")
        self.setCursor(Qt.CursorShape.PointingHandCursor if in_recycle else Qt.CursorShape.OpenHandCursor)
        tip = f"{label_txt}\n点击恢复至工具栏，或直接拖动到上方任意列" if in_recycle else (
            f"{label_txt}（{'列主按钮' if is_primary else '列内折叠子按钮'}）\n可拖动到其他列合并、拖到右侧 + 号新建独立列，或拖入下方回收区隐藏"
        )
        self.setToolTip(tip)
        self.setFixedSize(50 if not in_recycle else 52, 46 if not in_recycle else 44)
        border_col = "#bfd7ff" if (is_primary and not in_recycle) else "#e5e7eb"
        bg_col = "#f8fbff" if (is_primary and not in_recycle) else "#ffffff"
        self.setStyleSheet(
            f"QFrame {{ background: {bg_col}; border: 1px solid {border_col}; border-radius: 6px; }}"
            f"QFrame:hover {{ border-color: #3b82f6; background: #eff6ff; }}"
        )

        lay = QVBoxLayout(self)
        lay.setContentsMargins(2, 3, 2, 2)
        lay.setSpacing(1)
        icon_lbl = QLabel(self)
        icon_lbl.setAlignment(Qt.AlignmentFlag.AlignCenter)
        icon_lbl.setPixmap(render_annotation_tool_pixmap(slot, 18))
        icon_lbl.setStyleSheet("border: none; background: transparent;")
        lay.addWidget(icon_lbl)

        short_name = label_txt.split("/")[0].strip()[:4]
        txt_lbl = QLabel(short_name, self)
        txt_lbl.setAlignment(Qt.AlignmentFlag.AlignCenter)
        txt_lbl.setStyleSheet("border: none; background: transparent; font-size: 10px; color: #374151;")
        lay.addWidget(txt_lbl)

        if not in_recycle:
            close_btn = QPushButton("×", self)
            close_btn.setObjectName(f"btnHide_{slot}")
            close_btn.setToolTip(f"移入回收区：{label_txt}")
            close_btn.setFixedSize(14, 14)
            close_btn.move(self.width() - 15, 1)
            close_btn.setCursor(Qt.CursorShape.PointingHandCursor)
            close_btn.setStyleSheet(
                "QPushButton { background: transparent; border: none; color: #9ca3af; font-size: 11px; font-weight: bold; padding: 0px; }"
                "QPushButton:hover { color: #ef4444; background: #fee2e2; border-radius: 7px; }"
            )
            close_btn.clicked.connect(lambda _=False, s=slot: self.hide_requested.emit(s))

    def mousePressEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton:
            self._press_pos = event.position().toPoint()
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event) -> None:
        if self._press_pos is not None and (event.buttons() & Qt.MouseButton.LeftButton):
            if (event.position().toPoint() - self._press_pos).manhattanLength() >= max(
                4, QApplication.startDragDistance() // 2
            ):
                self._press_pos = None
                drag = QDrag(self)
                mime = QMimeData()
                mime.setData(MIME_MARK_SLOT, self.slot.encode("utf-8"))
                drag.setMimeData(mime)
                drag.setPixmap(self.grab())
                drag.exec(Qt.DropAction.MoveAction)
            event.accept()
            return
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton and self._press_pos is not None:
            self._press_pos = None
            if self.in_recycle:
                self.clicked.emit(self.slot)
            event.accept()
            return
        super().mouseReleaseEvent(event)


class _EditItemColumnWidget(QFrame):
    """`EditItemColumn` (`0x1401ebb20` / `0x1401f00c0`) accepting both slot drops and column swaps."""

    def __init__(self, col_index: int, slots: Sequence[str], editor: "MarkButtonsEditorDialog", parent: QWidget) -> None:
        super().__init__(parent)
        self.col_index = col_index
        self.slots = tuple(slots)
        self.editor = editor
        self.setObjectName("EditItemColumn")
        self.setAcceptDrops(True)
        self.setFixedWidth(60)
        self.setStyleSheet(
            "QFrame#EditItemColumn { background: rgba(243, 244, 246, 0.75); border: 1px solid #e5e7eb; border-radius: 8px; }"
        )

        root = QVBoxLayout(self)
        root.setContentsMargins(4, 0, 4, 6)
        root.setSpacing(0)
        root.setAlignment(Qt.AlignmentFlag.AlignTop | Qt.AlignmentFlag.AlignHCenter)

        handle_box = QWidget(self)
        handle_box.setObjectName("HandleContainer")
        hb_lay = QVBoxLayout(handle_box)
        hb_lay.setContentsMargins(0, 4, 0, 4)
        hb_lay.setSpacing(0)
        self.column_handle = _ColumnHandleWidget(col_index, handle_box)
        hb_lay.addWidget(self.column_handle, 0, Qt.AlignmentFlag.AlignHCenter)
        root.addWidget(handle_box)

        icons_box = QWidget(self)
        icons_box.setObjectName("IconsContainer")
        self.icons_layout = QVBoxLayout(icons_box)
        self.icons_layout.setContentsMargins(0, 4, 0, 4)
        self.icons_layout.setSpacing(6)
        self.icons_layout.setAlignment(Qt.AlignmentFlag.AlignTop | Qt.AlignmentFlag.AlignHCenter)
        self.chips: list[_MarkToolChip] = []
        for row_idx, slot in enumerate(slots):
            chip = _MarkToolChip(slot, in_recycle=False, is_primary=(row_idx == 0), parent=icons_box)
            chip.hide_requested.connect(editor.hide_slot)
            self.chips.append(chip)
            self.icons_layout.addWidget(chip)
        root.addWidget(icons_box)

    def dragEnterEvent(self, event) -> None:
        md = event.mimeData()
        if md.hasFormat(MIME_MARK_SLOT) or md.hasFormat(MIME_MARK_COLUMN):
            event.acceptProposedAction()
            return
        event.ignore()

    def dragMoveEvent(self, event) -> None:
        md = event.mimeData()
        if md.hasFormat(MIME_MARK_SLOT) or md.hasFormat(MIME_MARK_COLUMN):
            event.acceptProposedAction()
            return
        event.ignore()

    def dropEvent(self, event) -> None:
        md = event.mimeData()
        if md.hasFormat(MIME_MARK_COLUMN):
            try:
                src_col = int(bytes(md.data(MIME_MARK_COLUMN)).decode("utf-8"))
            except ValueError:
                event.ignore()
                return
            self.editor.move_column(src_col, self.col_index)
            event.acceptProposedAction()
            return
        if md.hasFormat(MIME_MARK_SLOT):
            slot = bytes(md.data(MIME_MARK_SLOT)).decode("utf-8")
            local_y = event.position().y()
            row_idx = len(self.chips)
            for i, chip in enumerate(self.chips):
                chip_mid = chip.mapTo(self, chip.rect().center()).y()
                if local_y < chip_mid:
                    row_idx = i
                    break
            self.editor.move_slot_to_column(slot, self.col_index, row_index=row_idx)
            event.acceptProposedAction()
            return
        event.ignore()


class _NewEditItemColumnWidget(QFrame):
    """`NewEditItemColumn` (`56 * dpr` wide with `PlusIconLabel`, `acceptDrops=true`) matching REA `0x1401ea5b0`."""

    def __init__(self, editor: "MarkButtonsEditorDialog", parent: QWidget) -> None:
        super().__init__(parent)
        self.editor = editor
        self.setObjectName("NewEditItemColumn")
        self.setFixedWidth(56)
        self.setMinimumHeight(82)
        self.setAcceptDrops(True)
        self.setToolTip("将标注工具图标拖放到此处，拆分为独立新列")
        self.setStyleSheet(
            "QFrame#NewEditItemColumn { background: rgba(249, 250, 251, 0.6); border: 1px dashed #cbd5e1; border-radius: 8px; }"
        )

        lay = QVBoxLayout(self)
        lay.setContentsMargins(2, 5, 2, 5)
        lay.setSpacing(0)

        top_spacer = QWidget(self)
        top_spacer.setObjectName("TopSpacer")
        top_spacer.setFixedHeight(24)
        lay.addWidget(top_spacer)

        icon_host = QWidget(self)
        icon_host.setObjectName("NewColumnIconsContainer")
        ih_lay = QVBoxLayout(icon_host)
        ih_lay.setContentsMargins(0, 0, 0, 0)
        ih_lay.setAlignment(Qt.AlignmentFlag.AlignCenter)
        plus_lbl = QLabel("+", icon_host)
        plus_lbl.setObjectName("PlusIconLabel")
        plus_lbl.setFixedSize(24, 24)
        plus_lbl.setAlignment(Qt.AlignmentFlag.AlignCenter)
        plus_lbl.setStyleSheet("color: #64748b; font-size: 20px; font-weight: 600; border: none; background: transparent;")
        ih_lay.addWidget(plus_lbl)
        lay.addWidget(icon_host, 1)

    def dragEnterEvent(self, event) -> None:
        if event.mimeData().hasFormat(MIME_MARK_SLOT):
            event.acceptProposedAction()
            return
        event.ignore()

    def dragMoveEvent(self, event) -> None:
        if event.mimeData().hasFormat(MIME_MARK_SLOT):
            event.acceptProposedAction()
            return
        event.ignore()

    def dropEvent(self, event) -> None:
        if event.mimeData().hasFormat(MIME_MARK_SLOT):
            slot = bytes(event.mimeData().data(MIME_MARK_SLOT)).decode("utf-8")
            self.editor.split_slot_to_new_column(slot)
            event.acceptProposedAction()
            return
        event.ignore()


class _RecycleDropCard(GlassCard):
    """`RecycleColumn` (`acceptDrops=true`) matching REA `0x1401ea5b0`."""

    def __init__(self, editor: "MarkButtonsEditorDialog", parent: QWidget, effect: str) -> None:
        super().__init__(parent, effect)
        self.editor = editor
        self.setObjectName("RecycleColumn")
        self.setAcceptDrops(True)

    def dragEnterEvent(self, event) -> None:
        if event.mimeData().hasFormat(MIME_MARK_SLOT):
            event.acceptProposedAction()
            return
        event.ignore()

    def dragMoveEvent(self, event) -> None:
        if event.mimeData().hasFormat(MIME_MARK_SLOT):
            event.acceptProposedAction()
            return
        event.ignore()

    def dropEvent(self, event) -> None:
        if event.mimeData().hasFormat(MIME_MARK_SLOT):
            slot = bytes(event.mimeData().data(MIME_MARK_SLOT)).decode("utf-8")
            self.editor.hide_slot(slot)
            event.acceptProposedAction()
            return
        event.ignore()


class MarkButtonsEditorDialog(GlassDialog):
    """Clean-room implementation of `BtnEditItemGroupConfigWidget` (`0x1401ea170` / `0x1401ea5b0` / `0x1401ebb20`)."""

    buttons_changed = Signal(str)

    def __init__(
        self,
        initial_value: str = DEFAULT_MARK_TOOLBAR_BUTTONS,
        parent: QWidget | None = None,
        *,
        effect: str = "liquid",
        theme_color: str = "#ff3388ff",
    ) -> None:
        super().__init__(parent, effect, theme_color)
        self.setObjectName("BtnEditItemGroupConfigWidget")
        self.setWindowTitle("编辑标注工具栏配置")
        self.setWindowFlag(Qt.WindowType.WindowStaysOnTopHint, True)
        self.setMinimumWidth(560)

        self._columns: list[list[str]] = [list(col) for col in parse_mark_toolbar_columns(initial_value)]

        root = QVBoxLayout(self)
        root.setContentsMargins(16, 16, 16, 14)
        root.setSpacing(12)

        active_card = GlassCard(self, effect)
        active_card_layout = QVBoxLayout(active_card)
        active_card_layout.setContentsMargins(12, 10, 12, 12)
        active_card_layout.setSpacing(8)
        active_title = QLabel("工具栏显示列（拖住列顶手柄调整列序；拖动图标可合并同列折叠组或拖至右侧 + 新建列）")
        active_title.setStyleSheet("color: #4b5563; font-size: 12px;")
        active_card_layout.addWidget(active_title)

        self._columns_container = QWidget(active_card)
        self._columns_container.setObjectName("ColumnsContainer")
        self._columns_layout = QHBoxLayout(self._columns_container)
        self._columns_layout.setContentsMargins(4, 4, 4, 4)
        self._columns_layout.setSpacing(8)
        self._columns_layout.setAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignTop)
        active_card_layout.addWidget(self._columns_container)
        root.addWidget(active_card)

        recycle_card = _RecycleDropCard(self, self, effect)
        recycle_card_layout = QVBoxLayout(recycle_card)
        recycle_card_layout.setContentsMargins(12, 10, 12, 12)
        recycle_card_layout.setSpacing(8)
        recycle_title = QLabel("隐藏按钮（回收区：将上方图标拖入此处隐藏，点击或拖回上方恢复）")
        recycle_title.setStyleSheet("color: #4b5563; font-size: 12px;")
        recycle_card_layout.addWidget(recycle_title)
        self._recycle_host = QWidget(recycle_card)
        self._recycle_host.setObjectName("RecycleIconsWidget")
        self._recycle_layout = QHBoxLayout(self._recycle_host)
        self._recycle_layout.setContentsMargins(0, 0, 0, 0)
        self._recycle_layout.setSpacing(8)
        recycle_card_layout.addWidget(self._recycle_host)
        root.addWidget(recycle_card)

        footer = QWidget(self)
        footer.setObjectName("FooterWidget")
        footer_layout = QHBoxLayout(footer)
        footer_layout.setContentsMargins(0, 4, 0, 0)
        footer_layout.setSpacing(8)
        footer_layout.addStretch(1)
        self.restore_button = QPushButton("恢复默认", footer)
        self.restore_button.setObjectName("BtnRestore")
        self.restore_button.clicked.connect(self.restore_defaults)
        footer_layout.addWidget(self.restore_button)
        self.close_button = QPushButton("完成", footer)
        self.close_button.clicked.connect(self.accept)
        footer_layout.addWidget(self.close_button)
        root.addWidget(footer)

        self._column_widgets: list[_EditItemColumnWidget] = []
        self._new_column_widget: _NewEditItemColumnWidget | None = None
        self._rebuild_lists()

    def value(self) -> str:
        return format_mark_toolbar_columns(self._columns)

    def columns(self) -> tuple[tuple[str, ...], ...]:
        return tuple(tuple(col) for col in self._columns if col)

    def active_slots(self) -> tuple[str, ...]:
        return tuple(slot for col in self._columns for slot in col)

    def recycled_slots(self) -> tuple[str, ...]:
        active = set(self.active_slots())
        return tuple(slot for slot in TOOL_SLOTS if slot not in active)

    def setValue(self, raw: str) -> None:
        parsed = [list(col) for col in parse_mark_toolbar_columns(raw)]
        if parsed != self._columns:
            self._columns = parsed
            self._rebuild_lists()

    def _prune_empty_columns(self) -> None:
        self._columns = [col for col in self._columns if col]

    def move_column(self, from_index: int, to_index: int) -> bool:
        if not (0 <= from_index < len(self._columns)):
            return False
        target = max(0, min(len(self._columns) - 1, int(to_index)))
        if target == from_index:
            return False
        col = self._columns.pop(from_index)
        self._columns.insert(target, col)
        self._rebuild_lists()
        self.buttons_changed.emit(self.value())
        return True

    def move_slot_to_column(self, slot: str, target_col_index: int, *, row_index: int | None = None) -> bool:
        if slot not in TOOL_SLOTS or not self._columns:
            return False
        target_col = max(0, min(len(self._columns) - 1, int(target_col_index)))
        before = [list(c) for c in self._columns]
        # Locate and remove from existing column if present
        src_col_idx = -1
        src_row_idx = -1
        for ci, col in enumerate(self._columns):
            if slot in col:
                src_col_idx = ci
                src_row_idx = col.index(slot)
                col.remove(slot)
                break
        # Adjust target column index if removing emptied an earlier column
        if src_col_idx >= 0 and not self._columns[src_col_idx]:
            self._columns.pop(src_col_idx)
            if target_col > src_col_idx:
                target_col -= 1
            elif target_col == src_col_idx:
                # Dropped back onto its own singleton column -> restore singleton
                self._columns.insert(src_col_idx, [slot])
                if self._columns == before:
                    return False
                self._rebuild_lists()
                self.buttons_changed.emit(self.value())
                return True
        if not self._columns:
            self._columns.append([slot])
        else:
            target_col = max(0, min(len(self._columns) - 1, target_col))
            dest = self._columns[target_col]
            if row_index is None:
                dest.append(slot)
            else:
                adj_row = int(row_index)
                if src_col_idx == target_col and src_row_idx >= 0 and adj_row > src_row_idx:
                    adj_row -= 1
                adj_row = max(0, min(len(dest), adj_row))
                dest.insert(adj_row, slot)
        self._prune_empty_columns()
        if self._columns == before:
            return False
        self._rebuild_lists()
        self.buttons_changed.emit(self.value())
        return True

    def split_slot_to_new_column(self, slot: str) -> bool:
        """Drop `slot` onto `NewEditItemColumn` (`+`) to append it as a standalone column at right."""
        if slot not in TOOL_SLOTS:
            return False
        before = [list(c) for c in self._columns]
        for col in self._columns:
            if slot in col:
                col.remove(slot)
        self._prune_empty_columns()
        self._columns.append([slot])
        if self._columns == before:
            return False
        self._rebuild_lists()
        self.buttons_changed.emit(self.value())
        return True

    def move_slot(self, slot: str, delta: int) -> bool:
        """Move `slot`'s column left/right (or reorder when stacked) by `delta`."""
        if delta == 0:
            return False
        for ci, col in enumerate(self._columns):
            if slot in col:
                if len(col) == 1:
                    return self.move_column(ci, ci + int(delta))
                ri = col.index(slot)
                new_ri = max(0, min(len(col) - 1, ri + int(delta)))
                if new_ri != ri:
                    col.pop(ri)
                    col.insert(new_ri, slot)
                    self._rebuild_lists()
                    self.buttons_changed.emit(self.value())
                    return True
                return False
        return False

    def hide_slot(self, slot: str) -> bool:
        changed = False
        for col in self._columns:
            if slot in col:
                col.remove(slot)
                changed = True
        if not changed:
            return False
        self._prune_empty_columns()
        self._rebuild_lists()
        self.buttons_changed.emit(self.value())
        return True

    def restore_slot(self, slot: str) -> bool:
        if slot not in TOOL_SLOTS or slot in self.active_slots():
            return False
        self._columns.append([slot])
        self._rebuild_lists()
        self.buttons_changed.emit(self.value())
        return True

    def restore_defaults(self) -> None:
        default_cols = [[slot] for slot in TOOL_SLOTS]
        if self._columns != default_cols:
            self._columns = default_cols
            self._rebuild_lists()
            self.buttons_changed.emit(self.value())

    @staticmethod
    def _clear_layout(layout) -> None:
        while layout.count():
            item = layout.takeAt(0)
            widget = item.widget()
            if widget is not None:
                widget.hide()
                widget.deleteLater()

    def _rebuild_lists(self) -> None:
        self._column_widgets.clear()
        self._new_column_widget = None
        self._clear_layout(self._columns_layout)
        self._clear_layout(self._recycle_layout)

        for col_idx, col_slots in enumerate(self._columns):
            col_w = _EditItemColumnWidget(col_idx, col_slots, self, self._columns_container)
            self._column_widgets.append(col_w)
            self._columns_layout.addWidget(col_w)

        new_col_w = _NewEditItemColumnWidget(self, self._columns_container)
        self._new_column_widget = new_col_w
        self._columns_layout.addWidget(new_col_w)
        self._columns_layout.addStretch(1)

        recycled: Sequence[str] = self.recycled_slots()
        if not recycled:
            none_label = QLabel("暂无隐藏按钮", self._recycle_host)
            none_label.setStyleSheet("color: #6b7280;")
            self._recycle_layout.addWidget(none_label)
        else:
            for slot in recycled:
                chip = _MarkToolChip(slot, in_recycle=True, is_primary=False, parent=self._recycle_host)
                chip.clicked.connect(self.restore_slot)
                self._recycle_layout.addWidget(chip)
        self._recycle_layout.addStretch(1)
        self.restore_button.setEnabled(self.value() != DEFAULT_MARK_TOOLBAR_BUTTONS)
        self.adjustSize()


class MarkButtonsConfigButton(QWidget):
    """Settings row widget for `AdjustmentMarkButtons` (`ConfActionGroupEdit`, REA `0x140023ae0` / `0x140016fc0`)."""

    valueChanged = Signal(str)

    def __init__(
        self,
        value: str = DEFAULT_MARK_TOOLBAR_BUTTONS,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self._value = format_mark_toolbar_columns(parse_mark_toolbar_columns(value))
        self._dialog: MarkButtonsEditorDialog | None = None
        self.material = lambda: "liquid"
        self.theme_color_provider = lambda: "#ff3388ff"

        layout = QHBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(8)
        self.edit_button = QPushButton("编辑按钮", self)
        self.edit_button.setObjectName("editMarkButtons")
        self.edit_button.clicked.connect(self.open_editor)
        layout.addWidget(self.edit_button)
        layout.addStretch(1)

    def value(self) -> str:
        return self._value

    def setValue(self, value: str) -> None:
        normalized = format_mark_toolbar_columns(parse_mark_toolbar_columns(value))
        self._value = normalized
        if self._dialog is not None:
            self._dialog.setValue(normalized)

    def open_editor(self) -> MarkButtonsEditorDialog:
        if self._dialog is not None:
            if self._dialog.isMinimized():
                self._dialog.showNormal()
            else:
                self._dialog.show()
            self._dialog.raise_()
            self._dialog.activateWindow()
            return self._dialog
        dlg = MarkButtonsEditorDialog(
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
