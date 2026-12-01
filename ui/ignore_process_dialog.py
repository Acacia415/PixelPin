"""Clean-room Ignore Process List selector & running-process picker (`ConfWidgetGlobalMouseIgnoreProcessList`).

Grounded in REA `0x140021380` / `0x1400215a0` / `0x1400219c0`:
- Displays a danger-styled button `忽略进程列表(N)` (`objectName="AddAction"`, `color: #e63f32;`),
  with tooltip showing the full comma-separated process list.
- Clicking opens `ProcessIgnoreListDialog` allowing users to check running `.exe` processes
  or manually add/remove executable names.
"""
from __future__ import annotations

from typing import Callable, Sequence

from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import (
    QDialog,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QListWidget,
    QListWidgetItem,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

from core.global_mouse import (
    enumerate_running_process_names,
    format_ignore_process_list,
    parse_ignore_process_list,
)


class ProcessIgnoreListDialog(QDialog):
    """Clean-room process picker & editor dialog (`PixProcessSelectDialog`, REA `0x1400219c0`)."""

    def __init__(
        self,
        initial_raw: str = "",
        parent: QWidget | None = None,
        *,
        process_enumerator: Callable[[], Sequence[str]] | None = None,
    ) -> None:
        super().__init__(parent)
        self.setObjectName("processIgnoreListDialog")
        self.setWindowTitle("忽略进程列表")
        self.setMinimumSize(440, 420)
        self._enumerator = process_enumerator or enumerate_running_process_names
        self._initial_normalized = format_ignore_process_list(parse_ignore_process_list(initial_raw))

        root = QVBoxLayout(self)
        root.setContentsMargins(16, 14, 16, 14)
        root.setSpacing(10)

        hint = QLabel("勾选当前运行中的程序或手动输入进程文件名（如 acad.exe），在其处于前台时禁用全局鼠标截图：", self)
        hint.setWordWrap(True)
        root.addWidget(hint)

        add_row = QHBoxLayout()
        add_row.setSpacing(8)
        self.input_edit = QLineEdit(self)
        self.input_edit.setPlaceholderText("输入进程名，例如 acad.exe 或 game.exe")
        self.add_button = QPushButton("添加", self)
        self.refresh_button = QPushButton("刷新进程", self)
        add_row.addWidget(self.input_edit, 1)
        add_row.addWidget(self.add_button)
        add_row.addWidget(self.refresh_button)
        root.addLayout(add_row)

        self.list_widget = QListWidget(self)
        self.list_widget.setObjectName("ignoreProcessListWidget")
        root.addWidget(self.list_widget, 1)

        footer = QHBoxLayout()
        self.clear_button = QPushButton("清空全部", self)
        footer.addWidget(self.clear_button)
        footer.addStretch(1)
        self.cancel_button = QPushButton("取消", self)
        self.ok_button = QPushButton("确定", self)
        self.ok_button.setDefault(True)
        footer.addWidget(self.cancel_button)
        footer.addWidget(self.ok_button)
        root.addLayout(footer)

        self.add_button.clicked.connect(self._add_manual_entry)
        self.input_edit.returnPressed.connect(self._add_manual_entry)
        self.refresh_button.clicked.connect(self.refresh_running_processes)
        self.clear_button.clicked.connect(self._clear_checked)
        self.cancel_button.clicked.connect(self.reject)
        self.ok_button.clicked.connect(self.accept)

        self._populate(parse_ignore_process_list(initial_raw))

    def _populate(self, selected_entries: Sequence[str]) -> None:
        self.list_widget.clear()
        selected_map = {e.casefold(): e for e in selected_entries}
        running = list(self._enumerator())

        # Put already-checked entries at the top so user immediately sees active exclusions
        added_keys: set[str] = set()
        for entry in selected_entries:
            key = entry.casefold()
            if key in added_keys:
                continue
            added_keys.add(key)
            item = QListWidgetItem(entry)
            item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
            item.setCheckState(Qt.CheckState.Checked)
            self.list_widget.addItem(item)

        for proc in running:
            key = proc.casefold()
            if key in added_keys or key in selected_map:
                continue
            added_keys.add(key)
            item = QListWidgetItem(proc)
            item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
            item.setCheckState(Qt.CheckState.Unchecked)
            self.list_widget.addItem(item)

    def _current_checked_entries(self) -> list[str]:
        checked: list[str] = []
        for idx in range(self.list_widget.count()):
            item = self.list_widget.item(idx)
            if item is not None and item.checkState() == Qt.CheckState.Checked:
                checked.append(item.text())
        return checked

    def _add_manual_entry(self) -> None:
        raw = self.input_edit.text().strip()
        if not raw:
            return
        tokens = parse_ignore_process_list(raw)
        if not tokens:
            return
        existing_map: dict[str, QListWidgetItem] = {}
        for idx in range(self.list_widget.count()):
            it = self.list_widget.item(idx)
            if it is not None:
                existing_map[it.text().casefold()] = it
        for token in tokens:
            key = token.casefold()
            if key in existing_map:
                existing_map[key].setCheckState(Qt.CheckState.Checked)
            else:
                new_item = QListWidgetItem(token)
                new_item.setFlags(new_item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
                new_item.setCheckState(Qt.CheckState.Checked)
                self.list_widget.insertItem(0, new_item)
                existing_map[key] = new_item
        self.input_edit.clear()

    def refresh_running_processes(self) -> None:
        self._populate(self._current_checked_entries())

    def _clear_checked(self) -> None:
        for idx in range(self.list_widget.count()):
            it = self.list_widget.item(idx)
            if it is not None:
                it.setCheckState(Qt.CheckState.Unchecked)

    def process_list_string(self) -> str:
        return format_ignore_process_list(self._current_checked_entries())

    def is_changed(self) -> bool:
        return self.process_list_string() != self._initial_normalized


class IgnoreProcessListSelector(QWidget):
    """Settings row widget matching `ConfWidgetGlobalMouseIgnoreProcessList` (`0x140021380` / `0x1400215a0`)."""

    valueChanged = Signal(str)

    def __init__(
        self,
        value: str = "",
        parent: QWidget | None = None,
        *,
        process_enumerator: Callable[[], Sequence[str]] | None = None,
    ) -> None:
        super().__init__(parent)
        self._enumerator = process_enumerator
        self._value = format_ignore_process_list(parse_ignore_process_list(value))

        layout = QHBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)

        self.button = QPushButton(self)
        self.button.setObjectName("AddAction")
        self.button.setProperty("DangerButton", True)
        self.button.setProperty("settingsInternalControl", True)
        self.button.setStyleSheet("color: #e63f32;")
        self.button.clicked.connect(self._open_dialog)
        layout.addWidget(self.button)
        layout.addStretch(1)

        self._refresh_button_text()

    def _refresh_button_text(self) -> None:
        entries = parse_ignore_process_list(self._value)
        self.button.setText(f"忽略进程列表({len(entries)})")
        self.button.setToolTip(self._value)

    def value(self) -> str:
        return self._value

    def setValue(self, value: str) -> None:
        normalized = format_ignore_process_list(parse_ignore_process_list(str(value or "")))
        self._value = normalized
        self._refresh_button_text()

    def _open_dialog(self) -> None:
        dlg = ProcessIgnoreListDialog(self._value, self, process_enumerator=self._enumerator)
        if dlg.exec() == QDialog.DialogCode.Accepted and dlg.is_changed():
            self.setValue(dlg.process_list_string())
            self.valueChanged.emit(self._value)
