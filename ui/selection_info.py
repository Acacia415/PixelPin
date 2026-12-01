"""Independent selection measurements, custom capture presets and numeric editing, in physical pixels."""
from pathlib import Path

from PySide6.QtCore import QPoint, QPointF, QRectF, Qt, Signal
from PySide6.QtGui import QColor, QFontMetrics, QIcon, QPainter, QPen, QPixmap
from PySide6.QtWidgets import (
    QAbstractButton,
    QDialog,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QListWidget,
    QListWidgetItem,
    QMenu,
    QPushButton,
    QSpinBox,
    QVBoxLayout,
    QWidget,
)

from core.geometry import PixelRect
from core.measurements import measurement_text
from core.presets import CapturePreset, PresetStore, auto_preset_title
from core.selection import fit_rect


SELECTION_BLUE = "#3288ff"


def _card_dialog_stylesheet(root_id: str) -> str:
    return f"""
        #{root_id} {{background:white; border:1px solid #d5d5d5; border-radius:8px;}}
        #{root_id} QWidget {{color:#272727; background:transparent; font-size:13px;}}
        #{root_id} QPushButton {{background:white; color:#333; border:1px solid #e2e2e2;
            border-radius:5px; padding:4px 14px; min-height:20px;}}
        #{root_id} QPushButton:hover {{background:#f0f5ff; border-color:#3288ff;}}
        #{root_id} QPushButton:disabled {{color:#aaa; background:#f7f7f7; border-color:#ececec;}}
        #{root_id} QPushButton#applySelection {{background:#3288ff; color:white; border-color:#3288ff; padding:4px 20px;}}
        #{root_id} QPushButton#applySelection:hover {{background:#2678eb; border-color:#2678eb;}}
        #{root_id} QPushButton#swapDimensions, #{root_id} QPushButton#closeEditor {{
            border:0; padding:0; min-height:24px;}}
        #{root_id} QLineEdit {{background:white; border:1px solid #dedede; border-radius:4px;
            padding:4px 8px; min-height:20px; color:#333;}}
        #{root_id} QLineEdit:focus {{border-color:#3288ff;}}
        #{root_id} QListWidget {{background:white; border:1px solid #e2e2e2; border-radius:5px;
            padding:4px; outline:none;}}
        #{root_id} QListWidget::item {{padding:6px 8px; border-radius:4px; color:#272727;}}
        #{root_id} QListWidget::item:selected {{background:#eef5ff; color:#1f6feb;}}
    """


class Switch(QAbstractButton):
    def __init__(self, name, checked=False):
        super().__init__()
        self.setAccessibleName(name)
        self.setCheckable(True)
        self.setChecked(checked)
        self.setFixedSize(32, 20)
        self.setCursor(Qt.CursorShape.PointingHandCursor)

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor(SELECTION_BLUE if self.isChecked() else "#dddddd"))
        painter.drawRoundedRect(0, 1, 32, 18, 9, 9)
        painter.setBrush(QColor("white"))
        painter.drawEllipse(16 if self.isChecked() else 2, 3, 14, 14)
        painter.end()


class DashedDivider(QWidget):
    def __init__(self, parent=None):
        super().__init__(parent)
        self.setFixedHeight(6)

    def paintEvent(self, event):
        painter = QPainter(self)
        pen = QPen(QColor("#e5e5e5"), 1, Qt.PenStyle.DashLine)
        painter.setPen(pen)
        y = self.height() // 2
        painter.drawLine(0, y, self.width(), y)
        painter.end()


class PresetSelectButton(QPushButton):
    def __init__(self, text="预设...", parent=None):
        super().__init__(text, parent)
        self.setObjectName("presetButton")
        self.setAccessibleName("预设菜单")
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setFixedSize(124, 28)

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        hovered = self.underMouse() and self.isEnabled()
        border_color = QColor(SELECTION_BLUE if hovered else "#dedede")
        bg_color = QColor("#f5f8ff" if hovered else "white")
        rect = QRectF(0.5, 0.5, self.width() - 1.0, self.height() - 1.0)
        painter.setPen(QPen(border_color, 1.0))
        painter.setBrush(bg_color)
        painter.drawRoundedRect(rect, 5.0, 5.0)

        text_rect = QRectF(10.0, 0.0, self.width() - 34.0, float(self.height()))
        metrics = QFontMetrics(self.font())
        elided = metrics.elidedText(self.text(), Qt.TextElideMode.ElideRight, int(text_rect.width()))
        painter.setPen(QColor("#333333"))
        painter.drawText(text_rect, Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft, elided)

        cx = self.width() - 15.0
        cy = self.height() / 2.0
        chevron_pen = QPen(QColor(SELECTION_BLUE if hovered else "#777777"), 1.5)
        chevron_pen.setCapStyle(Qt.PenCapStyle.RoundCap)
        chevron_pen.setJoinStyle(Qt.PenJoinStyle.RoundJoin)
        painter.setPen(chevron_pen)
        painter.drawPolyline([QPointF(cx - 4.0, cy - 2.0), QPointF(cx, cy + 2.5), QPointF(cx + 4.0, cy - 2.0)])
        painter.end()


class PresetMessageDialog(QDialog):
    def __init__(self, title_text: str, message: str, *, confirm: bool = False, parent=None):
        super().__init__(
            parent,
            Qt.WindowType.Dialog | Qt.WindowType.FramelessWindowHint | Qt.WindowType.WindowStaysOnTopHint,
        )
        self.setObjectName("presetMessageDialog")
        self.setWindowTitle(title_text)
        self.setFixedWidth(320)
        self.setStyleSheet(_card_dialog_stylesheet("presetMessageDialog"))

        layout = QVBoxLayout(self)
        layout.setContentsMargins(16, 12, 16, 14)
        layout.setSpacing(12)

        header = QHBoxLayout()
        header.addSpacing(24)
        header.addWidget(QLabel(title_text), 1, Qt.AlignmentFlag.AlignCenter)
        close_btn = QPushButton("×")
        close_btn.setObjectName("closeEditor")
        close_btn.setFixedWidth(24)
        close_btn.clicked.connect(self.reject)
        header.addWidget(close_btn)
        layout.addLayout(header)

        body = QLabel(message)
        body.setWordWrap(True)
        layout.addWidget(body)

        footer = QHBoxLayout()
        footer.addStretch()
        if confirm:
            cancel_btn = QPushButton("取消")
            cancel_btn.clicked.connect(self.reject)
            footer.addWidget(cancel_btn)
        ok_btn = QPushButton("确定")
        ok_btn.setObjectName("applySelection")
        ok_btn.setDefault(True)
        ok_btn.clicked.connect(self.accept)
        footer.addWidget(ok_btn)
        layout.addLayout(footer)


class AddPresetDialog(QDialog):
    def __init__(self, preset_kwargs: dict, parent=None):
        super().__init__(
            parent,
            Qt.WindowType.Dialog | Qt.WindowType.FramelessWindowHint | Qt.WindowType.WindowStaysOnTopHint,
        )
        self._preset_kwargs = dict(preset_kwargs)
        self.default_title = auto_preset_title(
            self._preset_kwargs["size_enabled"],
            self._preset_kwargs["width"],
            self._preset_kwargs["height"],
            self._preset_kwargs["position_enabled"],
            self._preset_kwargs["x"],
            self._preset_kwargs["y"],
        )
        self.setObjectName("addPresetDialog")
        self.setWindowTitle("添加到预设列表")
        self.setFixedWidth(340)
        self.setStyleSheet(_card_dialog_stylesheet("addPresetDialog"))

        layout = QVBoxLayout(self)
        layout.setContentsMargins(16, 12, 16, 14)
        layout.setSpacing(10)

        header = QHBoxLayout()
        header.addSpacing(24)
        header.addWidget(QLabel("添加到预设列表"), 1, Qt.AlignmentFlag.AlignCenter)
        close_btn = QPushButton("×")
        close_btn.setObjectName("closeEditor")
        close_btn.setFixedWidth(24)
        close_btn.clicked.connect(self.reject)
        header.addWidget(close_btn)
        layout.addLayout(header)

        preview = CapturePreset(title=self.default_title, **self._preset_kwargs)
        summary = QLabel(f"当前参数：{preview.summary_text()}")
        summary.setStyleSheet("color:#666666; font-size:12px;")
        layout.addWidget(summary)

        layout.addWidget(QLabel("预设名称"))
        self.title_input = QLineEdit()
        self.title_input.setAccessibleName("预设名称")
        self.title_input.setPlaceholderText(f"留空默认：{self.default_title}")
        layout.addWidget(self.title_input)

        layout.addWidget(QLabel("备注说明（可选）"))
        self.description_input = QLineEdit()
        self.description_input.setAccessibleName("预设备注")
        self.description_input.setPlaceholderText("例如：16:9 或封面比例")
        layout.addWidget(self.description_input)

        footer = QHBoxLayout()
        footer.addStretch()
        cancel_btn = QPushButton("取消")
        cancel_btn.clicked.connect(self.reject)
        self.save_button = QPushButton("保存")
        self.save_button.setObjectName("applySelection")
        self.save_button.setDefault(True)
        self.save_button.clicked.connect(self.accept)
        footer.addWidget(cancel_btn)
        footer.addWidget(self.save_button)
        layout.addLayout(footer)

    def created_preset(self) -> CapturePreset:
        return CapturePreset(
            title=self.title_input.text(),
            description=self.description_input.text(),
            **self._preset_kwargs,
        )


class ManagePresetsDialog(QDialog):
    def __init__(self, preset_store: PresetStore, parent=None):
        super().__init__(
            parent,
            Qt.WindowType.Dialog | Qt.WindowType.FramelessWindowHint | Qt.WindowType.WindowStaysOnTopHint,
        )
        self.preset_store = preset_store
        self.setObjectName("managePresetsDialog")
        self.setWindowTitle("管理预设列表")
        self.setFixedWidth(380)
        self.setStyleSheet(_card_dialog_stylesheet("managePresetsDialog"))

        layout = QVBoxLayout(self)
        layout.setContentsMargins(16, 12, 16, 14)
        layout.setSpacing(10)

        header = QHBoxLayout()
        header.addSpacing(24)
        header.addWidget(QLabel("管理预设列表"), 1, Qt.AlignmentFlag.AlignCenter)
        close_btn = QPushButton("×")
        close_btn.setObjectName("closeEditor")
        close_btn.setFixedWidth(24)
        close_btn.clicked.connect(self.reject)
        header.addWidget(close_btn)
        layout.addLayout(header)

        self.list_widget = QListWidget()
        self.list_widget.setAccessibleName("预设列表")
        self.list_widget.setMinimumHeight(180)
        self.list_widget.currentRowChanged.connect(self._update_buttons)
        layout.addWidget(self.list_widget)

        footer = QHBoxLayout()
        self.restore_button = QPushButton("恢复默认预设")
        self.restore_button.clicked.connect(self.confirm_restore_defaults)
        footer.addWidget(self.restore_button)
        footer.addStretch()
        self.delete_button = QPushButton("删除")
        self.delete_button.clicked.connect(self.delete_selected)
        self.done_button = QPushButton("完成")
        self.done_button.setObjectName("applySelection")
        self.done_button.setDefault(True)
        self.done_button.clicked.connect(self.accept)
        footer.addWidget(self.delete_button)
        footer.addWidget(self.done_button)
        layout.addLayout(footer)

        self.refresh_list()

    def refresh_list(self):
        presets = self.preset_store.load()
        current = self.list_widget.currentRow()
        self.list_widget.clear()
        for preset in presets:
            item = QListWidgetItem(f"{preset.title}   {preset.summary_text()}")
            self.list_widget.addItem(item)
        if presets:
            self.list_widget.setCurrentRow(min(max(0, current), len(presets) - 1))
        self._update_buttons()

    def _update_buttons(self):
        self.delete_button.setEnabled(self.list_widget.currentRow() >= 0)

    def delete_selected(self):
        row = self.list_widget.currentRow()
        if row < 0:
            return
        self.preset_store.delete_at(row)
        self.refresh_list()

    def confirm_restore_defaults(self) -> bool:
        dialog = PresetMessageDialog(
            "恢复默认预设",
            "将清除所有自定义预设并恢复默认预设，此操作不可撤销。",
            confirm=True,
            parent=self,
        )
        if dialog.exec() == QDialog.DialogCode.Accepted:
            self.preset_store.restore_defaults()
            self.refresh_list()
            return True
        return False


class SelectionEditor(QDialog):
    cancel_capture = Signal()

    def __init__(
        self,
        selection,
        bounds,
        parent=None,
        *,
        locked_aspect_ratio=None,
        last_selection=None,
        preset_store=None,
    ):
        super().__init__(
            parent,
            Qt.WindowType.Dialog | Qt.WindowType.FramelessWindowHint | Qt.WindowType.WindowStaysOnTopHint,
        )
        self.original, self.bounds = selection, bounds
        self.last_selection = last_selection
        self.preset_store = preset_store or PresetStore()
        self.last_warning = ""
        self._active_preset_menu = None
        initial_locked = locked_aspect_ratio is not None and locked_aspect_ratio > 0
        self._ratio = (float(locked_aspect_ratio), 1.0) if initial_locked else (selection.width, selection.height)
        self._updating = False

        self.setObjectName("selectionEditor")
        self.setWindowTitle("自定义截图")
        self.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        self.setFixedWidth(380)
        icons = Path(__file__).with_name("icons").as_posix()
        self.setStyleSheet(
            _card_dialog_stylesheet("selectionEditor")
            + f'''
            #selectionEditor QSpinBox {{background:white; border:1px solid #dedede;
                border-radius:4px; padding:2px 18px 2px 6px; min-height:20px; color:#333;}}
            #selectionEditor QSpinBox:disabled {{color:#aaa; background:#f5f5f5;}}
            #selectionEditor QSpinBox::up-button {{subcontrol-origin:border;
                subcontrol-position:top right; width:16px; border:0;}}
            #selectionEditor QSpinBox::down-button {{subcontrol-origin:border;
                subcontrol-position:bottom right; width:16px; border:0;}}
            #selectionEditor QSpinBox::up-arrow {{image:url("{icons}/spin-up.svg"); width:8px; height:5px;}}
            #selectionEditor QSpinBox::down-arrow {{image:url("{icons}/spin-down.svg"); width:8px; height:5px;}}
            '''
        )

        layout = QVBoxLayout(self)
        layout.setContentsMargins(16, 10, 16, 16)
        layout.setSpacing(12)
        title = QHBoxLayout()
        title.addSpacing(24)
        title.addWidget(QLabel("自定义截图"), 1, Qt.AlignmentFlag.AlignCenter)
        close = QPushButton("×")
        close.setObjectName("closeEditor")
        close.setAccessibleName("关闭尺寸编辑")
        close.setFixedWidth(24)
        close.clicked.connect(self.reject)
        title.addWidget(close)
        layout.addLayout(title)

        self.size_enabled = Switch("启用截图尺寸", True)
        layout.addLayout(self.heading("截图尺寸（像素）", self.size_enabled))
        self.width_input = self.spin("宽度（物理像素）", 1, bounds.width, selection.width)
        self.height_input = self.spin("高度（物理像素）", 1, bounds.height, selection.height)
        self.swap_button = QPushButton()
        self.swap_button.setObjectName("swapDimensions")
        self.swap_button.setAccessibleName("交换宽高")
        self.swap_button.setFixedWidth(24)
        icon = QPixmap(24, 24)
        icon.fill(Qt.GlobalColor.transparent)
        painter = QPainter(icon)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(QPen(QColor("#777777"), 1.3))
        painter.drawLine(4, 8, 20, 8)
        painter.drawPolyline([QPoint(16, 4), QPoint(20, 8), QPoint(16, 12)])
        painter.drawLine(4, 16, 20, 16)
        painter.drawPolyline([QPoint(8, 12), QPoint(4, 16), QPoint(8, 20)])
        painter.end()
        self.swap_button.setIcon(QIcon(icon))
        self.swap_button.clicked.connect(self.swap_dimensions)
        self.size_fields = QWidget()
        size_row = QHBoxLayout(self.size_fields)
        size_row.setContentsMargins(0, 0, 0, 0)
        size_row.addWidget(QLabel("宽 × 高"))
        size_row.addStretch()
        size_row.addWidget(self.width_input)
        size_row.addWidget(self.swap_button)
        size_row.addWidget(self.height_input)
        layout.addWidget(self.size_fields)
        self.lock_ratio = Switch("锁定纵横比", initial_locked)
        layout.addLayout(self.heading("锁定纵横比", self.lock_ratio))

        self.divider = DashedDivider(self)
        layout.addWidget(self.divider)

        self.position_enabled = Switch("启用截图位置", True)
        layout.addLayout(self.heading("截图位置", self.position_enabled))
        self.x_input = self.spin("左上角 X（物理像素）", bounds.x, bounds.right - 1, selection.x)
        self.y_input = self.spin("左上角 Y（物理像素）", bounds.y, bounds.bottom - 1, selection.y)
        self.position_fields = QWidget()
        position_row = QHBoxLayout(self.position_fields)
        position_row.setContentsMargins(0, 0, 0, 0)
        position_row.addWidget(QLabel("左上角坐标 (X, Y)"))
        position_row.addStretch()
        position_row.addWidget(self.x_input)
        position_row.addWidget(QLabel(","))
        position_row.addWidget(self.y_input)
        layout.addWidget(self.position_fields)

        footer = QHBoxLayout()
        self.preset_button = PresetSelectButton("预设...", self)
        self.preset_button.clicked.connect(self.open_preset_menu)
        footer.addWidget(self.preset_button)
        footer.addStretch()
        cancel = QPushButton("取消")
        cancel.clicked.connect(self.reject)
        self.apply_button = QPushButton("开始")
        self.apply_button.setObjectName("applySelection")
        self.apply_button.clicked.connect(self.accept)
        self.apply_button.setDefault(True)
        footer.addWidget(cancel)
        footer.addWidget(self.apply_button)
        layout.addLayout(footer)

        self.size_enabled.toggled.connect(self.size_fields.setEnabled)
        self.size_enabled.toggled.connect(self.lock_ratio.setEnabled)
        self.position_enabled.toggled.connect(self.position_fields.setEnabled)
        self.lock_ratio.toggled.connect(self.capture_ratio)
        self.width_input.valueChanged.connect(lambda value: self.adjust_ratio("width", value))
        self.height_input.valueChanged.connect(lambda value: self.adjust_ratio("height", value))

        for signal in (
            self.size_enabled.toggled,
            self.position_enabled.toggled,
            self.lock_ratio.toggled,
            self.width_input.valueChanged,
            self.height_input.valueChanged,
            self.x_input.valueChanged,
            self.y_input.valueChanged,
        ):
            signal.connect(self._on_manual_change)

    @staticmethod
    def heading(text, control):
        row = QHBoxLayout()
        row.addWidget(QLabel(text))
        row.addStretch()
        row.addWidget(control)
        return row

    @staticmethod
    def spin(name, minimum, maximum, value):
        spin = QSpinBox()
        spin.setAccessibleName(name)
        spin.setRange(minimum, maximum)
        spin.setValue(value)
        spin.setFixedWidth(86)
        spin.setAlignment(Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter)
        spin.setKeyboardTracking(False)
        return spin

    def _on_manual_change(self, *_args):
        if not self._updating:
            self.preset_button.setText("预设...")

    def capture_ratio(self, checked):
        if checked and not self._updating:
            self._ratio = (self.width_input.value(), self.height_input.value())

    def adjust_ratio(self, axis, value):
        if self._updating or not self.lock_ratio.isChecked():
            return
        width, height = self._ratio
        scale = min(
            value / (width if axis == "width" else height),
            self.bounds.width / width,
            self.bounds.height / height,
        )
        self._updating = True
        try:
            self.width_input.setValue(max(1, round(width * scale)))
            self.height_input.setValue(max(1, round(height * scale)))
        finally:
            self._updating = False

    def swap_dimensions(self):
        width, height = self.width_input.value(), self.height_input.value()
        self._updating = True
        try:
            self.width_input.setValue(height)
            self.height_input.setValue(width)
            self._ratio = (self.width_input.value(), self.height_input.value())
        finally:
            self._updating = False
        self.preset_button.setText("预设...")

    def build_preset_menu(self) -> QMenu:
        menu = QMenu(self)
        menu.setWindowFlags(menu.windowFlags() | Qt.WindowType.WindowStaysOnTopHint)
        menu.setStyleSheet("""
            QMenu {background:white; border:1px solid #dcdcdc; border-radius:6px; padding:4px; color:#272727; font-size:13px;}
            QMenu::item {padding:6px 16px; border-radius:4px;}
            QMenu::item:selected {background:#f0f5ff; color:#3288ff;}
            QMenu::separator {height:1px; background:#ebebeb; margin:4px 8px;}
        """)
        if self.last_selection is not None:
            last_action = menu.addAction("上次截图区域")
            last_action.setData("last_selection")
            last_action.triggered.connect(self.apply_last_selection)

        add_action = menu.addAction("添加到预设列表...")
        add_action.setData("add_preset")
        add_action.triggered.connect(self.prompt_add_preset)

        manage_action = menu.addAction("管理预设列表...")
        manage_action.setData("manage_presets")
        manage_action.triggered.connect(self.open_manage_presets)

        presets = self.preset_store.load()
        if presets:
            menu.addSeparator()
            for index, preset in enumerate(presets):
                label = f"{preset.title}   {preset.summary_text()}".strip()
                action = menu.addAction(label)
                action.setData(("preset", index))
                action.triggered.connect(lambda _checked=False, item=preset: self.apply_preset(item))
        return menu

    def open_preset_menu(self):
        menu = self.build_preset_menu()
        self._active_preset_menu = menu
        menu.popup(self.preset_button.mapToGlobal(QPoint(0, self.preset_button.height() + 2)))
        return menu

    def apply_preset(self, preset: CapturePreset):
        self._updating = True
        try:
            self.size_enabled.setChecked(preset.size_enabled)
            self.size_fields.setEnabled(preset.size_enabled)
            self.lock_ratio.setEnabled(preset.size_enabled)
            if preset.size_enabled:
                self.width_input.setValue(max(1, min(self.bounds.width, preset.width)))
                self.height_input.setValue(max(1, min(self.bounds.height, preset.height)))
                self.lock_ratio.setChecked(preset.lock_ratio)
                self._ratio = (preset.width, preset.height)
            else:
                self.lock_ratio.setChecked(False)

            self.position_enabled.setChecked(preset.position_enabled)
            self.position_fields.setEnabled(preset.position_enabled)
            if preset.position_enabled:
                self.x_input.setValue(max(self.bounds.x, min(self.bounds.right - 1, preset.x)))
                self.y_input.setValue(max(self.bounds.y, min(self.bounds.bottom - 1, preset.y)))
            self.preset_button.setText(preset.title)
        finally:
            self._updating = False

    def apply_last_selection(self) -> bool:
        if self.last_selection is None:
            return False
        self._updating = True
        try:
            self.size_enabled.setChecked(True)
            self.size_fields.setEnabled(True)
            self.lock_ratio.setEnabled(True)
            self.lock_ratio.setChecked(False)
            self.position_enabled.setChecked(True)
            self.position_fields.setEnabled(True)
            self.width_input.setValue(max(1, min(self.bounds.width, self.last_selection.width)))
            self.height_input.setValue(max(1, min(self.bounds.height, self.last_selection.height)))
            self.x_input.setValue(max(self.bounds.x, min(self.bounds.right - 1, self.last_selection.x)))
            self.y_input.setValue(max(self.bounds.y, min(self.bounds.bottom - 1, self.last_selection.y)))
            self._ratio = (self.width_input.value(), self.height_input.value())
            self.preset_button.setText("上次截图区域")
        finally:
            self._updating = False
        return True

    def current_preset_kwargs(self) -> dict | None:
        for field in (self.width_input, self.height_input, self.x_input, self.y_input):
            field.interpretText()
        size_on = self.size_enabled.isChecked()
        pos_on = self.position_enabled.isChecked()
        if not size_on and not pos_on:
            return None
        return {
            "size_enabled": size_on,
            "width": self.width_input.value() if size_on else 800,
            "height": self.height_input.value() if size_on else 600,
            "position_enabled": pos_on,
            "x": self.x_input.value() if pos_on else 0,
            "y": self.y_input.value() if pos_on else 0,
            "lock_ratio": bool(size_on and self.lock_ratio.isChecked()),
        }

    def prompt_add_preset(self) -> CapturePreset | None:
        preset_kwargs = self.current_preset_kwargs()
        if preset_kwargs is None:
            self.last_warning = "保存预设前请至少启用截图尺寸或截图位置。"
            notice = PresetMessageDialog("提示", self.last_warning, confirm=False, parent=self)
            notice.exec()
            return None
        self.last_warning = ""
        dialog = AddPresetDialog(preset_kwargs, parent=self)
        if dialog.exec() == QDialog.DialogCode.Accepted:
            preset = dialog.created_preset()
            self.preset_store.add_preset(preset)
            self.preset_button.setText(preset.title)
            return preset
        return None

    def open_manage_presets(self):
        before_titles = {item.title for item in self.preset_store.load()}
        dialog = ManagePresetsDialog(self.preset_store, parent=self)
        dialog.exec()
        after_titles = {item.title for item in self.preset_store.load()}
        current_text = self.preset_button.text()
        if current_text in before_titles and current_text not in after_titles:
            self.preset_button.setText("预设...")

    def requested_rect(self):
        for field in (self.width_input, self.height_input, self.x_input, self.y_input):
            field.interpretText()
        width, height = (
            (self.width_input.value(), self.height_input.value())
            if self.size_enabled.isChecked()
            else (self.original.width, self.original.height)
        )
        x, y = (
            (self.x_input.value(), self.y_input.value())
            if self.position_enabled.isChecked()
            else (self.original.x, self.original.y)
        )
        return fit_rect(PixelRect(x, y, width, height), self.bounds)

    def locked_ratio_value(self) -> float | None:
        if not (self.size_enabled.isChecked() and self.lock_ratio.isChecked()):
            return None
        rect = self.requested_rect()
        return (rect.width / rect.height) if rect.height > 0 else None

    def keyPressEvent(self, event):
        if event.key() == Qt.Key.Key_Escape:
            self.cancel_capture.emit()
        else:
            super().keyPressEvent(event)
