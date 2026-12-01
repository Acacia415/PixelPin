"""Nonmodal information display choices, independent Qt controls and layout."""
from dataclasses import replace

from PySide6.QtCore import Qt, Signal, QSignalBlocker
from PySide6.QtWidgets import QButtonGroup, QHBoxLayout, QLabel, QRadioButton, QVBoxLayout, QWidget

from ui.selection_info import Switch


class InformationOptionsPanel(QWidget):
    options_changed = Signal(object)
    cancel_capture = Signal()

    def __init__(self, options, parent):
        super().__init__(parent)
        self._options = None
        self.setObjectName("informationOptions")
        self.setAccessibleName("截图信息显示选项")
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.ArrowCursor)
        self.setFixedWidth(240)
        self.setAttribute(Qt.WidgetAttribute.WA_StyledBackground)
        self.setStyleSheet("""
            #informationOptions {background:white; border:1px solid #d8d8d8; border-radius:7px;}
            #informationOptions QWidget {color:#272727; background:transparent; font-size:13px;}
            #informationOptions QRadioButton {spacing:5px;}
            #informationOptions QRadioButton::indicator {width:12px; height:12px;
                border:1px solid #bcbcbc; border-radius:7px; background:white;}
            #informationOptions QRadioButton::indicator:checked {background:#3288ff; border-color:#3288ff;}
            #informationOptions QLabel#scaleExplanation {color:#777; font-size:11px;}
        """)
        layout = QVBoxLayout(self)
        layout.setContentsMargins(12, 10, 12, 10)
        layout.setSpacing(8)
        self.unit_section = QWidget(self)
        section = QVBoxLayout(self.unit_section)
        section.setContentsMargins(0, 0, 0, 0)
        section.setSpacing(2)
        units = QHBoxLayout()
        self.px_button = QRadioButton("px")
        self.dp_button = QRadioButton("dp")
        group = QButtonGroup(self)
        for button, name in ((self.px_button, "物理像素 px"), (self.dp_button, "缩放后尺寸 dp")):
            button.setAccessibleName(name)
            button.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            group.addButton(button)
            units.addWidget(button)
        units.addStretch()
        section.addLayout(units)
        description = QLabel("* dp = px（像素）÷ 屏幕缩放")
        description.setObjectName("scaleExplanation")
        section.addWidget(description)
        layout.addWidget(self.unit_section)
        self.position_switch = Switch("显示位置")
        self.unit_switch = Switch("显示单位")
        for label, switch in (("位置", self.position_switch), ("单位", self.unit_switch)):
            row = QHBoxLayout()
            row.setSpacing(8)
            row.addWidget(QLabel(label))
            row.addStretch()
            row.addWidget(switch)
            switch.setFocusPolicy(Qt.FocusPolicy.NoFocus)
            layout.addLayout(row)
        self.set_options(options)
        self.px_button.toggled.connect(lambda checked: checked and self.choose(unit="px"))
        self.dp_button.toggled.connect(lambda checked: checked and self.choose(unit="dp"))
        self.position_switch.toggled.connect(lambda checked: self.choose(show_position=checked))
        self.unit_switch.toggled.connect(lambda checked: self.choose(show_unit=checked))
        self.hide()

    def set_options(self, options):
        if options == self._options:
            return
        self._options = options
        controls = (self.px_button, self.dp_button, self.position_switch, self.unit_switch)
        blockers = [QSignalBlocker(control) for control in controls]
        try:
            self.px_button.setChecked(options.unit == "px")
            self.dp_button.setChecked(options.unit == "dp")
            self.position_switch.setChecked(options.show_position)
            self.unit_switch.setChecked(options.show_unit)
        finally:
            del blockers
        self.unit_section.setVisible(options.show_unit)
        self.layout().activate()
        self.adjustSize()

    def choose(self, **changes):
        options = replace(self._options, **changes)
        if options != self._options:
            self.set_options(options)
            self.options_changed.emit(options)

    def mousePressEvent(self, event):
        if event.button() == Qt.MouseButton.RightButton:
            self.cancel_capture.emit()
        event.accept()

    def mouseMoveEvent(self, event):
        event.accept()

    def mouseReleaseEvent(self, event):
        event.accept()

    def mouseDoubleClickEvent(self, event):
        event.accept()
