"""Independently drawn configuration rows, groups and navigation glyphs."""
from PySide6.QtCore import QPointF, QRectF, QSize, Qt
from PySide6.QtGui import QColor, QIcon, QPainter, QPainterPath, QPen, QPixmap
from PySide6.QtWidgets import (QApplication, QCheckBox, QComboBox, QFrame, QHBoxLayout, QLabel,
                               QLineEdit, QScrollArea, QSpinBox, QSizePolicy, QVBoxLayout, QWidget)
from PySide6.QtCore import QSignalBlocker

from ui.glass import GlassCard
from ui.theme import DEFAULT_THEME_COLOR, derive_accent_tokens


def navigation_icon(name, accent_color=DEFAULT_THEME_COLOR, *, dark: bool | None = None):
    if dark is None:
        app = QApplication.instance()
        dark = bool(app.property("effectiveDarkMode")) if app is not None else False
    accent_hex = derive_accent_tokens(accent_color, dark=dark)["accent"]
    normal_stroke = '#d0d4dc' if dark else '#555555'
    knob_fill = '#242528' if dark else 'white'
    icon = QIcon()
    for mode, color in ((QIcon.Mode.Normal, normal_stroke), (QIcon.Mode.Selected, '#ffffff')):
        pixmap = QPixmap(48, 48)
        pixmap.setDevicePixelRatio(2)
        pixmap.fill(Qt.GlobalColor.transparent)
        p = QPainter(pixmap)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setPen(QPen(QColor(color), 1.7, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap,
                      Qt.PenJoinStyle.RoundJoin))
        if name == '系统':
            for y, x in ((6, 9), (12, 16), (18, 8)):
                p.drawLine(3, y, 21, y)
                p.setBrush(QColor(accent_hex if mode == QIcon.Mode.Selected else knob_fill))
                p.drawEllipse(QPointF(x, y), 2, 2)
        elif name == '外观':
            p.drawEllipse(QRectF(3, 3, 18, 18))
            for x, y in ((8, 7), (15, 7), (6, 13)):
                p.drawEllipse(QPointF(x, y), 1, 1)
            p.drawLine(17, 14, 13, 19)
        elif name == '截图':
            for x, y, dx, dy in ((4, 4, 5, 5), (20, 4, -5, 5),
                                  (4, 20, 5, -5), (20, 20, -5, -5)):
                p.drawLine(x, y, x + dx, y)
                p.drawLine(x, y, x, y + dy)
        elif name == '标注':
            path = QPainterPath(QPointF(5, 19))
            path.lineTo(8.5, 18)
            path.lineTo(18.5, 8)
            path.lineTo(16, 5.5)
            path.lineTo(6, 15.5)
            path.closeSubpath()
            p.drawPath(path)
            p.drawLine(14, 7.5, 16.5, 10)
        elif name == '贴图':
            path = QPainterPath(QPointF(8, 4))
            for x, y in ((16, 4), (15, 7), (15, 12), (18, 15), (6, 15), (9, 12), (9, 7), (8, 4)):
                path.lineTo(x, y)
            p.drawPath(path)
            p.drawLine(12, 15, 12, 22)
        elif name == '保存':
            p.drawLine(12, 3, 12, 17)
            p.drawLine(7, 12, 12, 17)
            p.drawLine(17, 12, 12, 17)
            p.drawLine(4, 21, 20, 21)
        elif name == '鼠标':
            p.drawRoundedRect(QRectF(6, 3, 12, 18), 6, 6)
            p.drawLine(6, 10, 18, 10)
            p.drawLine(12, 5.5, 12, 8.5)
        else:
            p.drawRoundedRect(QRectF(2, 5, 20, 14), 2, 2)
            for y in (9, 12):
                for x in (6, 10, 14, 18):
                    p.drawPoint(x, y)
            p.drawLine(7, 16, 17, 16)
        p.end()
        icon.addPixmap(pixmap, mode)
    return icon


class SettingsGroup(GlassCard):
    def __init__(self, parent=None):
        super().__init__(parent)
        self.rows = []
        self._layout = QVBoxLayout(self)
        self._layout.setContentsMargins(12, 12, 12, 12)
        self._layout.setSpacing(0)

    def addRow(self, label, field=None):
        separator = None
        if self.rows:
            separator = QFrame(self)
            separator.setObjectName('settingsSeparator')
            separator.setFixedHeight(1)
            self._layout.addWidget(separator)
        row = QWidget(self)
        row.setMinimumHeight(46)
        layout = QHBoxLayout(row)
        layout.setContentsMargins(8, 8, 8, 8)
        layout.setSpacing(14)
        if field is None:
            widget = QLabel(label) if isinstance(label, str) else label
            widget._settings_row = row
            widget._settings_separator = separator
            if isinstance(widget, SettingsFields):
                layout.setContentsMargins(0, 0, 0, 0)
            layout.addWidget(widget)
        else:
            title = QLabel(label)
            title.setWordWrap(True)
            field._settings_label=title
            field._settings_row = row
            field._settings_separator = separator
            layout.addWidget(title, 1)
            right = QWidget(row)
            right_layout = QHBoxLayout(right)
            right_layout.setContentsMargins(0, 0, 0, 0)
            field.setMinimumWidth(0)
            field.setMaximumWidth(260)
            field.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)
            if isinstance(field, (QComboBox, QLineEdit, QSpinBox)):
                field.setFixedWidth(200)
            right_layout.addWidget(field)
            right_layout.addStretch()
            layout.addWidget(right, 1)
        self.rows.append(row)
        self._layout.addWidget(row)


class SettingsFields(QWidget):
    """Rows inside an existing group, without a second card or label column."""
    addRow = SettingsGroup.addRow

    def __init__(self, parent=None):
        super().__init__(parent)
        self.rows = []
        self._layout = QVBoxLayout(self)
        self._layout.setContentsMargins(0, 0, 0, 0)
        self._layout.setSpacing(0)


class SettingsCheckBox(QCheckBox):
    """Standard checkbox behavior with an independently drawn light indicator."""
    def sizeHint(self):
        return QSize(self.fontMetrics().horizontalAdvance(self.text()) + 24,
                     max(22, self.fontMetrics().height()))

    def paintEvent(self, event):
        app = QApplication.instance()
        dark = bool(app.property("effectiveDarkMode")) if app is not None else False
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        y = (self.height() - 15) / 2
        enabled = self.isEnabled()
        blue = QColor('#3388ff' if enabled else ('#3b5984' if dark else '#b4cbee'))
        unchecked_border = QColor('#5f6368' if dark else '#c7c7c7')
        unchecked_fill = QColor('#2c2d31' if dark else 'white')
        p.setPen(QPen(blue if self.isChecked() else unchecked_border, 1))
        p.setBrush(blue if self.isChecked() else unchecked_fill)
        p.drawRoundedRect(QRectF(.5, y, 15, 15), 2, 2)
        if self.isChecked():
            path = QPainterPath(QPointF(3.5, y + 7.5))
            path.lineTo(6.5, y + 11)
            path.lineTo(12, y + 4)
            p.setPen(QPen(QColor('white'), 1.7, Qt.PenStyle.SolidLine,
                          Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
            p.drawPath(path)
        if self.hasFocus():
            p.setBrush(Qt.BrushStyle.NoBrush)
            p.setPen(QPen(QColor('#3388ff'), 1, Qt.PenStyle.DotLine))
            p.drawRoundedRect(QRectF(0, y - 2, 18, 19), 3, 3)
        text_fg = ('#e8eaed' if enabled else '#757980') if dark else ('#202020' if enabled else '#999999')
        p.setPen(QColor(text_fg))
        p.drawText(QRectF(24, 0, self.width() - 24, self.height()),
                   Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignVCenter, self.text())
        p.end()


class SettingsFlags(QWidget):
    def __init__(self,choices,value,parent=None):
        super().__init__(parent)
        self.checks=[]
        layout=QVBoxLayout(self)
        layout.setContentsMargins(0,0,0,0)
        for label,flag in choices:
            check=SettingsCheckBox(label,self)
            check.setChecked(bool(value & flag))
            self.checks.append((check,flag))
            layout.addWidget(check)

    def value(self):
        return sum(flag for check,flag in self.checks if check.isChecked())

    def setValue(self,value):
        for check,flag in self.checks:
            with QSignalBlocker(check):
                check.setChecked(bool(value & flag))


class SettingsPage(QScrollArea):
    def __init__(self, parent=None):
        super().__init__(parent)
        self.setWidgetResizable(True)
        self.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.content = QWidget()
        self.content.setAutoFillBackground(False)
        self.viewport().setAutoFillBackground(False)
        self.body = QVBoxLayout(self.content)
        self.body.setContentsMargins(16, 12, 16, 16)
        self.body.setSpacing(16)
        self.body.setAlignment(Qt.AlignmentFlag.AlignTop)
        self.groups = []
        self.setWidget(self.content)

    def add_group(self, title):
        heading = QLabel(title)
        heading.setStyleSheet('font-size:20px; font-weight:400; padding:0;')
        self.body.addWidget(heading)
        group = SettingsGroup(self.content)
        self.groups.append(group)
        self.body.addWidget(group)
        return group
