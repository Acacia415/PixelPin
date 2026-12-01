"""Local editor for the formats used by the screenshot color picker."""
from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import (
    QDialogButtonBox, QHBoxLayout, QHeaderView, QLabel, QPushButton, QTableWidget,
    QTableWidgetItem, QVBoxLayout,
)

from core.magnifier import ColorFormatSpec, DEFAULT_COLOR_FORMATS, parse_color_formats, serialize_color_formats
from ui.glass import GlassDialog


class MagnifierFormatsDialog(GlassDialog):
    def __init__(self, value, parent=None):
        super().__init__(parent, effect=getattr(parent, 'effect', 'liquid'))
        self.setWindowTitle('管理取色格式')
        self.resize(610, 400)
        self.saved_value = value
        root = QVBoxLayout(self)
        self.table = QTableWidget(0, 3, self)
        self.table.setHorizontalHeaderLabels(['启用', '名称', '文本模板'])
        self.table.horizontalHeader().setSectionResizeMode(0, QHeaderView.ResizeMode.ResizeToContents)
        self.table.horizontalHeader().setSectionResizeMode(2, QHeaderView.ResizeMode.Stretch)
        self.table.verticalHeader().hide()
        self.table.setSelectionBehavior(QTableWidget.SelectionBehavior.SelectRows)
        self.table.setSelectionMode(QTableWidget.SelectionMode.SingleSelection)
        root.addWidget(self.table, 1)
        for item in parse_color_formats(value):
            self.add_row(item)

        actions = QHBoxLayout()
        for title, callback in (
            ('添加', self.add_format), ('移除', self.remove_format),
            ('上移', lambda: self.move_format(-1)), ('下移', lambda: self.move_format(1)),
            ('恢复默认', self.restore_defaults),
        ):
            button = QPushButton(title)
            button.setAutoDefault(False)
            button.clicked.connect(callback)
            actions.addWidget(button)
        actions.addStretch()
        root.addLayout(actions)
        hint = QLabel('可用变量包括 %Re、%Gr、%Bl、%Mx、%My。十六进制用 %Rex 或 %ReX。')
        hint.setWordWrap(True)
        root.addWidget(hint)
        self.error = QLabel()
        self.error.setTextFormat(Qt.TextFormat.PlainText)
        self.error.setWordWrap(True)
        self.error.hide()
        root.addWidget(self.error)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
        buttons.button(QDialogButtonBox.StandardButton.Ok).setText('确定')
        buttons.button(QDialogButtonBox.StandardButton.Cancel).setText('取消')
        buttons.accepted.connect(self.accept)
        buttons.rejected.connect(self.reject)
        root.addWidget(buttons)

    def add_row(self, item):
        row = self.table.rowCount()
        self.table.insertRow(row)
        enabled = QTableWidgetItem()
        enabled.setFlags(enabled.flags() & ~Qt.ItemFlag.ItemIsEditable)
        enabled.setCheckState(Qt.CheckState.Checked if item.enabled else Qt.CheckState.Unchecked)
        self.table.setItem(row, 0, enabled)
        self.table.setItem(row, 1, QTableWidgetItem(item.name))
        self.table.setItem(row, 2, QTableWidgetItem(item.template))

    def add_format(self):
        if self.table.rowCount() >= 32:
            self.error.setText('最多可以保存 32 个取色格式。')
            self.error.show()
            return
        self.add_row(ColorFormatSpec('', 'rgb(%Re, %Gr, %Bl)', True))
        row = self.table.rowCount() - 1
        self.table.setCurrentCell(row, 1)
        self.table.editItem(self.table.item(row, 1))

    def remove_format(self):
        if self.table.currentRow() >= 0:
            self.table.removeRow(self.table.currentRow())

    def move_format(self, direction):
        row = self.table.currentRow()
        destination = row + direction
        if row < 0 or not 0 <= destination < self.table.rowCount():
            return
        items = [self.table.takeItem(row, col) for col in range(3)]
        self.table.removeRow(row)
        self.table.insertRow(destination)
        for col, item in enumerate(items):
            self.table.setItem(destination, col, item)
        self.table.selectRow(destination)

    def restore_defaults(self):
        self.table.setRowCount(0)
        for item in DEFAULT_COLOR_FORMATS:
            self.add_row(item)

    def accept(self):
        formats = []
        for row in range(self.table.rowCount()):
            enabled, name, template = (self.table.item(row, col) for col in range(3))
            formats.append(ColorFormatSpec(name.text().strip(), template.text(),
                                           enabled.checkState() == Qt.CheckState.Checked))
        try:
            self.saved_value = serialize_color_formats(formats)
        except ValueError as exc:
            self.error.setText(str(exc))
            self.error.show()
            return
        super().accept()


class MagnifierFormatsButton(QPushButton):
    valueChanged = Signal(str)

    def __init__(self, value):
        super().__init__('管理取色格式…')
        self._value = value
        self.setAutoDefault(False)
        self.clicked.connect(self.edit_formats)

    def value(self):
        return self._value

    def setValue(self, value):
        self._value = value

    def edit_formats(self):
        dialog = MagnifierFormatsDialog(self._value, self.window())
        try:
            if dialog.exec() and dialog.saved_value != self._value:
                self._value = dialog.saved_value
                self.valueChanged.emit(self._value)
        finally:
            dialog.deleteLater()
