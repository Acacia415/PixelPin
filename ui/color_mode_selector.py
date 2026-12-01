"""Theme/custom radios and live-preview color button; no original assets."""
from PySide6.QtCore import QSize, Signal, QSignalBlocker
from PySide6.QtGui import QColor
from PySide6.QtWidgets import QColorDialog, QHBoxLayout, QMessageBox, QPushButton, QRadioButton, QWidget
from core.color_picker_state import argb_color, configure_qt_color_storage
from ui.color_picker import ModernColorDialog, color_icon
from ui.theme import DEFAULT_THEME_COLOR, app_icon


class ColorSelectButton(QPushButton):
    valueChanged=Signal(str)

    def __init__(self,color,parent=None):
        super().__init__('更改颜色',parent);self._color=argb_color(color)
        self.dialog_style=lambda:1;self.material=lambda:'liquid'
        self.setIcon(color_icon(self._color,self.iconSize()));self.clicked.connect(self.choose)

    def sizeHint(self):
        hint=super().sizeHint();return QSize(hint.width()+self.iconSize().width(),hint.height())

    def value(self):return self._color.name(QColor.NameFormat.HexArgb)

    def setValue(self,value):
        color=argb_color(value)
        if color!=self._color:
            self._color=color;self.setIcon(color_icon(color,self.iconSize()));self.valueChanged.emit(self.value())

    def choose(self):
        initial=QColor(self._color)
        configure_qt_color_storage()
        if self.dialog_style()==0:
            dialog=QColorDialog(initial,self.window());dialog.setWindowTitle('选择颜色')
            # Keep the Qt classic widget rather than platform-owned dialogs and
            # their independent persistence. Qt 6.12 widget stores custom colors
            # in memory; the reviewed implementation creates no QSettings object.
            dialog.setOptions(QColorDialog.ColorDialogOption.ShowAlphaChannel |
                              QColorDialog.ColorDialogOption.DontUseNativeDialog)
            from PySide6.QtCore import Qt
            dialog.setWindowFlag(Qt.WindowType.WindowStaysOnTopHint,True)
            dialog.setWindowModality(Qt.WindowModality.WindowModal)
        else:dialog=ModernColorDialog(initial,self.window(),self.material())
        dialog.currentColorChanged.connect(lambda color:self.setValue(color.name(QColor.NameFormat.HexArgb)))
        try:
            accepted=dialog.exec()==dialog.DialogCode.Accepted
            color=dialog.selectedColor() if accepted else initial
            self.setValue((color if color.isValid() else initial).name(QColor.NameFormat.HexArgb))
        finally:dialog.deleteLater()


class ColorModeSelector(QWidget):
    valueChanged=Signal(str)

    def __init__(self,mode,color,parent=None):
        super().__init__(parent)
        self.theme=QRadioButton('跟随主题');self.custom=QRadioButton()
        self.custom.setAccessibleName('自定义颜色')
        self.color_button=ColorSelectButton(color)
        layout=QHBoxLayout(self);layout.setContentsMargins(0,0,0,0);layout.setSpacing(8)
        for widget in (self.theme,self.custom,self.color_button):layout.addWidget(widget)
        layout.addStretch();self._mode=mode;self.setValue(mode)
        self.theme.clicked.connect(lambda:self.change('auto'));self.custom.clicked.connect(lambda:self.change('color'))

    def value(self):return self._mode

    def setValue(self,mode):
        if mode not in ('auto','color'):raise ValueError('未知颜色模式')
        blockers=[QSignalBlocker(widget) for widget in (self.theme,self.custom,self.color_button)]
        self._mode=mode;self.theme.setChecked(mode=='auto');self.custom.setChecked(mode=='color')
        self.color_button.setEnabled(mode=='color');del blockers

    def change(self,mode):
        before=self._mode;self.setValue(mode)
        if mode!=before:self.valueChanged.emit(mode)


class ColorValueSelector(QWidget):
    """A direct QColor setting: color button plus per-field restore button."""
    valueChanged=Signal(str)

    def __init__(self,color,default,parent=None):
        super().__init__(parent)
        self.default=argb_color(default).name(QColor.NameFormat.HexArgb)
        self.color_button=ColorSelectButton(color)
        self.restore_button=QPushButton('恢复默认')
        layout=QHBoxLayout(self);layout.setContentsMargins(0,0,0,0)
        from PySide6.QtCore import Qt
        layout.setAlignment(Qt.AlignmentFlag.AlignLeft)
        layout.addWidget(self.color_button);layout.addWidget(self.restore_button)
        self.color_button.valueChanged.connect(self.changed)
        self.restore_button.clicked.connect(lambda:self.setValue(self.default))
        self.refresh_restore()

    def value(self):return self.color_button.value()

    def setValue(self,color):
        self.color_button.setValue(color);self.refresh_restore()

    def refresh_restore(self):
        self.restore_button.setEnabled(QColor(self.value())!=QColor(self.default))

    def changed(self,value):
        self.refresh_restore();self.valueChanged.emit(value)


class TrayIconConfigSelector(QWidget):
    """Four-option tray icon config (auto / src / color+picker / hide with warning)."""
    valueChanged = Signal(str)

    HIDE_WARNING_TEXT = (
        "托盘图标是程序的主要入口，隐藏后将不便于打开配置、退出程序等操作。确定要隐藏托盘图标吗？\n\n"
        "*隐藏后仍可通过贴图或桌面悬浮球右键菜单打开配置页面。"
    )

    def __init__(self, mode: str, color: str, accent_color: str = DEFAULT_THEME_COLOR, parent=None):
        super().__init__(parent)
        self.auto_radio = QRadioButton("自动", self)
        self.src_radio = QRadioButton("彩色", self)
        self.src_radio.setIconSize(QSize(20, 20))
        self.refresh_preview_icon(accent_color)
        self.color_radio = QRadioButton("纯色", self)
        self.color_button = ColorSelectButton(color, self)
        self.hide_radio = QRadioButton("隐藏", self)

        layout = QHBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(6)
        for widget in (self.auto_radio, self.src_radio, self.color_radio, self.color_button, self.hide_radio):
            layout.addWidget(widget)
        layout.addStretch()

        self._mode = mode
        self.setValue(mode)
        self.auto_radio.clicked.connect(lambda: self._select("auto"))
        self.src_radio.clicked.connect(lambda: self._select("src"))
        self.color_radio.clicked.connect(lambda: self._select("color"))
        self.hide_radio.clicked.connect(self._request_hide)

    def refresh_preview_icon(self, accent_color: str = DEFAULT_THEME_COLOR) -> None:
        self.src_radio.setIcon(app_icon(accent_color))

    def value(self) -> str:
        return self._mode

    def setValue(self, mode: str) -> None:
        if not isinstance(mode, str) or not mode.strip():
            raise ValueError("托盘图标模式无效")
        radios = (self.auto_radio, self.src_radio, self.color_radio, self.hide_radio)
        blockers = [QSignalBlocker(w) for w in (*radios, self.color_button)]
        self._mode = mode
        for r in radios:
            r.setAutoExclusive(False)
            r.setChecked(False)
        mapping = {
            "auto": self.auto_radio,
            "src": self.src_radio,
            "color": self.color_radio,
            "hide": self.hide_radio,
        }
        target = mapping.get(mode)
        if target is not None:
            target.setChecked(True)
        for r in radios:
            r.setAutoExclusive(True)
        self.color_button.setEnabled(mode == "color")
        del blockers

    def _select(self, mode: str) -> None:
        before = self._mode
        self.setValue(mode)
        if mode != before:
            self.valueChanged.emit(mode)

    def _request_hide(self) -> None:
        if self._mode == "hide":
            self.setValue("hide")
            return
        reply = QMessageBox.warning(
            self.window(),
            "警告",
            self.HIDE_WARNING_TEXT,
            QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
            QMessageBox.StandardButton.No,
        )
        if reply == QMessageBox.StandardButton.Yes:
            self._select("hide")
        else:
            self.setValue(self._mode)
