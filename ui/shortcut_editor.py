"""Shortcut recording and editors for application actions."""
from __future__ import annotations

from dataclasses import replace
from uuid import uuid4

from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import (
    QAbstractItemView, QCheckBox, QComboBox, QDialog, QDialogButtonBox,
    QFormLayout, QHBoxLayout, QLabel, QLineEdit, QMessageBox, QPushButton, QTabWidget,
    QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget,
)

from core.builtin_shortcuts import (
    BUILTIN_BY_ID, BUILTIN_GROUPS, BUILTIN_SHORTCUTS, builtin_shortcut_conflicts,
    canonical_builtin_shortcut,
    parse_builtin_shortcuts, serialize_builtin_shortcuts,
)
from core.custom_actions import (
    ACTION_COMMANDS, COMMAND_BY_ID, CustomAction, parse_custom_actions,
    serialize_custom_actions,
)
from core.hotkeys import Hotkey
from core.shortcut_policies import MODIFIER_KEY_NAMES, portable_shortcut_from_event
from ui.glass import GlassDialog


class ShortcutKeyEdit(QLineEdit):
    recorded = Signal(str)
    rejected = Signal(str)

    def __init__(self, value="", *, global_key=False, parent=None):
        super().__init__(value, parent)
        self.global_key = global_key
        self.setReadOnly(True)
        self.setPlaceholderText("点击后按键")
        self._modifier_only = None
        self._has_recorded_key = False

    def _record(self, text):
        try:
            if self.global_key and text:
                Hotkey.parse(text)
            elif text:
                text = canonical_builtin_shortcut(text)
        except ValueError as exc:
            self.rejected.emit(str(exc))
            return
        if self.text() != text:
            self.setText(text)
            self.recorded.emit(text)

    def accept_registered_hotkey(self, text):
        self._modifier_only = None
        self._record(text)

    def keyPressEvent(self, event):
        if event.isAutoRepeat():
            event.accept()
            return
        if event.key() in MODIFIER_KEY_NAMES:
            self._modifier_only = event.key()
            self._has_recorded_key = False
        else:
            self._has_recorded_key = True
            if self.global_key and event.key() == Qt.Key.Key_Escape:
                self.rejected.emit("Esc 只用于窗口内退出")
            else:
                portable = portable_shortcut_from_event(event.key(), event.modifiers())
                if portable:
                    self._record(portable)
        event.accept()

    def keyReleaseEvent(self, event):
        if event.key() == self._modifier_only and not self._has_recorded_key and not self.global_key:
            self._record(MODIFIER_KEY_NAMES[event.key()])
        self._modifier_only = None
        event.accept()


class _ActionDialog(GlassDialog):
    def __init__(self, action, parent):
        super().__init__(parent)
        self.setWindowTitle("编辑动作" if action else "新增动作")
        self._original = action
        self.result_action = None
        layout = QFormLayout(self)
        self.name = QLineEdit(action.name if action else "")
        self.name.setMaxLength(48)
        self.key = ShortcutKeyEdit(action.shortcut if action else "", global_key=True)
        self.enabled = QCheckBox("启用动作")
        self.enabled.setChecked(action.enabled if action else True)
        self.show_in_tray = QCheckBox("加入托盘菜单")
        self.show_in_tray.setChecked(action.show_in_tray if action else False)
        self.command = QComboBox()
        self.variant = QComboBox()
        for command in ACTION_COMMANDS:
            self.command.addItem(command.label, command.id)
        if action is not None:
            self.command.setCurrentIndex(self.command.findData(action.command))
        self.command.currentIndexChanged.connect(self._update_variants)
        self._update_variants()
        if action is not None:
            self.variant.setCurrentIndex(self.variant.findData(action.variant))
        self.error = QLabel()
        self.error.setWordWrap(True)
        self.key.rejected.connect(self.error.setText)
        clear = QPushButton("清除")
        clear.clicked.connect(self.key.clear)
        key_row = QWidget()
        row = QHBoxLayout(key_row)
        row.setContentsMargins(0, 0, 0, 0)
        row.addWidget(self.key, 1)
        row.addWidget(clear)
        for name, widget in (
            ("名称", self.name), ("快捷键", key_row), ("动作", self.command), ("子动作", self.variant),
        ):
            layout.addRow(name, widget)
        layout.addRow(self.enabled)
        layout.addRow(self.show_in_tray)
        layout.addRow(self.error)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
        buttons.accepted.connect(self.accept)
        buttons.rejected.connect(self.reject)
        layout.addRow(buttons)

    def _update_variants(self):
        options = COMMAND_BY_ID[self.command.currentData()].variants
        self.variant.clear()
        for value, label in options:
            self.variant.addItem(label, value)
        self.variant.setEnabled(len(options) > 1)

    def accept(self):
        action = CustomAction(
            self._original.id if self._original else uuid4().hex,
            self.name.text().strip(), self.key.text(), self.command.currentData(),
            self.variant.currentData(), self.enabled.isChecked(), self.show_in_tray.isChecked(),
        )
        try:
            parse_custom_actions(serialize_custom_actions([action]))
        except ValueError as exc:
            self.error.setText(str(exc))
            return
        self.result_action = action
        super().accept()


class GlobalActionsEditor(QWidget):
    valueChanged = Signal()

    def __init__(self, value, validate, parent=None):
        super().__init__(parent)
        self._validate = validate
        self._actions = ()
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        self.table = QTableWidget(0, 4)
        self.table.setHorizontalHeaderLabels(["启用", "名称", "快捷键", "动作"])
        self.table.setSelectionBehavior(QAbstractItemView.SelectionBehavior.SelectRows)
        self.table.setSelectionMode(QAbstractItemView.SelectionMode.SingleSelection)
        self.table.setEditTriggers(QAbstractItemView.EditTrigger.NoEditTriggers)
        self.table.verticalHeader().hide()
        self.table.horizontalHeader().setStretchLastSection(True)
        self.table.setMinimumHeight(145)
        self.table.cellDoubleClicked.connect(lambda *_: self.edit_action())
        layout.addWidget(self.table)
        buttons = QHBoxLayout()
        for label, callback in (
            ("新增", self.add_action), ("编辑", self.edit_action), ("删除", self.delete_action),
            ("清除按键", self.clear_action_key), ("还原动作列表", self.restore_defaults),
        ):
            control = QPushButton(label)
            control.clicked.connect(callback)
            buttons.addWidget(control)
        buttons.addStretch()
        layout.addLayout(buttons)
        self.error = QLabel()
        self.error.setWordWrap(True)
        layout.addWidget(self.error)
        self.setValue(value)

    def value(self):
        return serialize_custom_actions(self._actions)

    def setValue(self, value):
        self._actions = parse_custom_actions(value)
        selected = self.table.currentRow()
        self.table.setRowCount(len(self._actions))
        for i, action in enumerate(self._actions):
            command = COMMAND_BY_ID[action.command]
            title = dict(command.variants)[action.variant] if action.variant else command.label
            for j, label in enumerate((
                "启用" if action.enabled else "停用", action.name, action.shortcut, title,
            )):
                self.table.setItem(i, j, QTableWidgetItem(label))
        if self._actions:
            self.table.selectRow(max(0, min(selected, len(self._actions) - 1)))
        self.error.clear()

    def _commit(self, actions):
        value = serialize_custom_actions(actions)
        try:
            self._validate(value)
        except ValueError as exc:
            self.error.setText(str(exc))
            return False
        self.setValue(value)
        self.valueChanged.emit()
        return True

    def _dialogs(self, row):
        actions = list(self._actions)
        dialog = _ActionDialog(actions[row] if row >= 0 else None, self)
        try:
            if dialog.exec() != QDialog.DialogCode.Accepted:
                return
            if row >= 0:
                actions[row] = dialog.result_action
            else:
                actions.append(dialog.result_action)
            self._commit(actions)
        finally:
            dialog.deleteLater()

    def add_action(self):
        self._dialogs(-1)

    def edit_action(self):
        if self.table.currentRow() >= 0:
            self._dialogs(self.table.currentRow())

    def delete_action(self):
        row = self.table.currentRow()
        if row >= 0:
            self._commit(self._actions[:row] + self._actions[row + 1:])

    def clear_action_key(self):
        row = self.table.currentRow()
        if row >= 0:
            actions = list(self._actions)
            actions[row] = replace(actions[row], shortcut="")
            self._commit(actions)

    def restore_defaults(self):
        self._commit(())


class BuiltinShortcutsEditor(QWidget):
    valueChanged = Signal()

    def __init__(self, value, parent=None):
        super().__init__(parent)
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        self._overrides = {}
        self._inputs = {}
        tabs = QTabWidget()
        layout.addWidget(tabs)
        for group, label in BUILTIN_GROUPS:
            page = QWidget()
            form = QFormLayout(page)
            for spec in (item for item in BUILTIN_SHORTCUTS if item.group == group):
                entry = ShortcutKeyEdit(spec.default)
                entry.setEnabled(not spec.fixed)
                entry.setProperty("settingsInternalControl", True)
                entry.recorded.connect(lambda value, id=spec.id: self.update_binding(id, value))
                self._inputs[spec.id] = entry
                slot = QWidget()
                row = QHBoxLayout(slot)
                row.setContentsMargins(0, 0, 0, 0)
                row.addWidget(entry, 1)
                if not spec.fixed:
                    clear = QPushButton("清除")
                    clear.clicked.connect(lambda _, id=spec.id: self.update_binding(id, ""))
                    row.addWidget(clear)
                    reset = QPushButton("还原")
                    reset.clicked.connect(lambda _, id=spec.id: self.update_binding(id, BUILTIN_BY_ID[id].default))
                    row.addWidget(reset)
                form.addRow(spec.label, slot)
            tabs.addTab(page, label)
        self.error = QLabel()
        self.error.setWordWrap(True)
        for entry in self._inputs.values():
            entry.rejected.connect(self.error.setText)
        layout.addWidget(self.error)
        reset_all = QPushButton("还原内置快捷键")
        reset_all.clicked.connect(self.restore_defaults)
        layout.addWidget(reset_all, 0, Qt.AlignmentFlag.AlignLeft)
        self.setValue(value)

    def value(self):
        return serialize_builtin_shortcuts(self._overrides)

    def setValue(self, raw):
        self._overrides = parse_builtin_shortcuts(raw)
        for id, control in self._inputs.items():
            control.setText(self._overrides.get(id, BUILTIN_BY_ID[id].default))
        self.error.clear()

    def update_binding(self, id, value):
        try:
            key = canonical_builtin_shortcut(value)
            conflicts = builtin_shortcut_conflicts(self._overrides, id, key)
            if any(other.fixed for other in conflicts):
                raise ValueError("此按键是窗口保留键")
            changes = {**self._overrides, id: key}
            if conflicts:
                names = "、".join(other.label for other in conflicts)
                reply = QMessageBox.question(
                    self, "快捷键冲突", f"{key} 已分配给{names}。清除旧绑定并改为当前动作？",
                    QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.Cancel,
                    QMessageBox.StandardButton.Cancel,
                )
                if reply != QMessageBox.StandardButton.Yes:
                    self.setValue(self.value())
                    return False
                changes.update({other.id: "" for other in conflicts})
            self.setValue(serialize_builtin_shortcuts(changes))
        except ValueError as exc:
            self._inputs[id].setText(self._overrides.get(id, BUILTIN_BY_ID[id].default))
            self.error.setText(str(exc))
            return False
        self.valueChanged.emit()
        return True

    def restore_defaults(self):
        self.setValue("")
        self.valueChanged.emit()
