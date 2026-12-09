"""Standalone Image Edit & Strip Delete window (`ImageEditWindow`, REA `0x1400761de` / `0x14007da70`).

Supports:
- Horizontal (`mode=1`) & Vertical (`mode=2`) Strip Delete with floating `stripDeleteCropButton` (`0x14007c3b0`)
- Multi-step Undo (`Ctrl+Z`) / Redo (`Ctrl+Y`) / Reset (`commitStripDeleteHistory` / `restoreImageFromHistory`)
- Zoomable viewport & `ImageEditStatusBar` (`W × H px` + zoom + history state)
- Full `initActionsBar` (`0x140079f20`): Pin, OCR, Document Recognition, Table Recognition, Translate, Print,
  Quick Save, Save, and Copy & Close.
"""
from __future__ import annotations

from dataclasses import replace

from PySide6.QtCore import QMargins, QPoint, QPointF, QRectF, QSignalBlocker, QSize, Qt, Signal
from PySide6.QtGui import QColor, QImage, QKeySequence, QPainter, QPen, QShortcut
from PySide6.QtWidgets import (
    QButtonGroup,
    QCheckBox,
    QColorDialog,
    QComboBox,
    QDialog,
    QDialogButtonBox,
    QFormLayout,
    QFrame,
    QHBoxLayout,
    QLabel,
    QPushButton,
    QScrollArea,
    QSizeGrip,
    QSpinBox,
    QVBoxLayout,
    QWidget,
)

from core.builtin_shortcuts import builtin_shortcut_key, match_builtin_shortcut
from core.color_picker_state import configure_qt_color_storage
from core.image_edit import StripDeleteMode, StripEditHistory, apply_strip_delete, flip_image, pad_image, rotate_image_90
from core.image_resize import ImageResizeState, resize_image, validate_edit_size
from ui.capture_toolbar import capture_icon_button
from ui.color_picker import ModernColorDialog, color_icon
from ui.glass import GLASS_STYLE, GlassDialog
from utils.settings import Settings


class _EditTitleBar(QWidget):
    def mousePressEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton and self.window().windowHandle():
            self.window().windowHandle().startSystemMove()
        super().mousePressEvent(event)

    def mouseDoubleClickEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton:
            win = self.window()
            win.showNormal() if win.isMaximized() else win.showMaximized()
            event.accept()


class _StripEditCanvas(QWidget):
    """Interactive canvas supporting strip band selection and floating `stripDeleteCropButton` (`0x14007c3b0`)."""

    crop_requested = Signal(QRectF, int)
    selection_changed = Signal()
    zoom_step_requested = Signal(int)

    def __init__(self, image: QImage, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setObjectName("imageEditBodyWidget")
        self._image = image
        self._zoom = 1.0
        self._mode = StripDeleteMode.HORIZONTAL
        self._dragging = False
        self._start_img_pt: QPointF | None = None
        self._selection_img_rect: QRectF | None = None

        self.setMouseTracking(True)
        self.setCursor(Qt.CursorShape.CrossCursor)

        self.crop_button = QPushButton("裁切", self)
        self.crop_button.setObjectName("stripDeleteCropButton")
        self.crop_button.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.crop_button.setCursor(Qt.CursorShape.PointingHandCursor)
        self.crop_button.setStyleSheet(
            "QPushButton#stripDeleteCropButton {"
            "  background:#ef4444; color:#ffffff; border:none; border-radius:5px;"
            "  padding:4px 12px; font-weight:600; font-size:12px;"
            "}"
            "QPushButton#stripDeleteCropButton:hover { background:#dc2626; }"
        )
        self.crop_button.hide()
        self.crop_button.clicked.connect(self.trigger_crop)
        self._update_canvas_size()

    @property
    def image(self) -> QImage:
        return self._image

    @property
    def zoom(self) -> float:
        return self._zoom

    @property
    def strip_mode(self) -> StripDeleteMode:
        return self._mode

    @property
    def selection_image_rect(self) -> QRectF | None:
        return self._selection_img_rect

    def _logical_image_size(self) -> tuple[float, float]:
        dpr = max(1.0, float(self._image.devicePixelRatio()))
        return (self._image.width() / dpr, self._image.height() / dpr)

    def _update_canvas_size(self) -> None:
        lw, lh = self._logical_image_size()
        pad = 32
        w = max(200, int(round(lw * self._zoom)) + pad * 2)
        h = max(160, int(round(lh * self._zoom)) + pad * 2)
        self.setMinimumSize(QSize(w, h))
        self.resize(w, h)
        self._reposition_crop_button()
        self.update()

    def _image_target_rect(self) -> QRectF:
        lw, lh = self._logical_image_size()
        dw = lw * self._zoom
        dh = lh * self._zoom
        ox = max(16.0, (self.width() - dw) * 0.5)
        oy = max(16.0, (self.height() - dh) * 0.5)
        return QRectF(ox, oy, dw, dh)

    def set_image(self, image: QImage) -> None:
        self._image = image
        self.clear_selection()
        self._update_canvas_size()

    def set_zoom(self, zoom: float) -> None:
        clamped = max(0.2, min(4.0, float(zoom)))
        if abs(clamped - self._zoom) > 1e-4:
            self._zoom = clamped
            self._update_canvas_size()

    def set_strip_mode(self, mode: StripDeleteMode) -> None:
        if mode != self._mode:
            self._mode = mode
            self.clear_selection()

    def clear_selection(self) -> None:
        self._dragging = False
        self._start_img_pt = None
        self._selection_img_rect = None
        self.crop_button.hide()
        self.selection_changed.emit()
        self.update()

    def set_strip_selection(self, rect_in_logical_img: QRectF) -> None:
        lw, lh = self._logical_image_size()
        norm = rect_in_logical_img.normalized()
        if self._mode == StripDeleteMode.HORIZONTAL:
            y0 = max(0.0, min(lh, norm.top()))
            y1 = max(0.0, min(lh, norm.bottom()))
            if y1 - y0 < 2.0 or (y1 - y0) >= lh - 1.0:
                self.clear_selection()
                return
            self._selection_img_rect = QRectF(0.0, y0, lw, y1 - y0)
        else:
            x0 = max(0.0, min(lw, norm.left()))
            x1 = max(0.0, min(lw, norm.right()))
            if x1 - x0 < 2.0 or (x1 - x0) >= lw - 1.0:
                self.clear_selection()
                return
            self._selection_img_rect = QRectF(x0, 0.0, x1 - x0, lh)
        self._reposition_crop_button()
        self.crop_button.show()
        self.crop_button.raise_()
        self.selection_changed.emit()
        self.update()

    def _widget_to_image_pt(self, pt: QPointF) -> QPointF:
        target = self._image_target_rect()
        lw, lh = self._logical_image_size()
        if target.width() <= 0.0 or target.height() <= 0.0:
            return QPointF(0.0, 0.0)
        ix = max(0.0, min(lw, (pt.x() - target.x()) / self._zoom))
        iy = max(0.0, min(lh, (pt.y() - target.y()) / self._zoom))
        return QPointF(ix, iy)

    def _selection_widget_rect(self) -> QRectF | None:
        if self._selection_img_rect is None:
            return None
        target = self._image_target_rect()
        r = self._selection_img_rect
        return QRectF(
            target.x() + r.x() * self._zoom,
            target.y() + r.y() * self._zoom,
            r.width() * self._zoom,
            r.height() * self._zoom,
        )

    def _reposition_crop_button(self) -> None:
        w_rect = self._selection_widget_rect()
        if w_rect is None:
            self.crop_button.hide()
            return
        self.crop_button.adjustSize()
        bw, bh = self.crop_button.width(), self.crop_button.height()
        if self._mode == StripDeleteMode.HORIZONTAL:
            bx = min(self.width() - bw - 8, int(w_rect.right()) - bw - 8)
            by = int(w_rect.center().y() - bh * 0.5)
        else:
            bx = int(w_rect.center().x() - bw * 0.5)
            by = min(self.height() - bh - 8, int(w_rect.bottom()) - bh - 8)
        self.crop_button.move(max(8, bx), max(8, by))

    def trigger_crop(self) -> None:
        if self._selection_img_rect is not None:
            self.crop_requested.emit(QRectF(self._selection_img_rect), int(self._mode))

    def resizeEvent(self, event) -> None:
        self._reposition_crop_button()
        super().resizeEvent(event)

    def wheelEvent(self, event) -> None:
        if event.modifiers() & Qt.KeyboardModifier.ControlModifier:
            delta = event.angleDelta().y()
            if delta != 0:
                self.zoom_step_requested.emit(1 if delta > 0 else -1)
                event.accept()
                return
        super().wheelEvent(event)

    def mousePressEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton:
            self._dragging = True
            self._start_img_pt = self._widget_to_image_pt(event.position())
            self._selection_img_rect = None
            self.crop_button.hide()
            self.update()
            event.accept()
            return
        if event.button() == Qt.MouseButton.RightButton and self._selection_img_rect is not None:
            self.clear_selection()
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event) -> None:
        if self._dragging and self._start_img_pt is not None:
            cur = self._widget_to_image_pt(event.position())
            lw, lh = self._logical_image_size()
            if self._mode == StripDeleteMode.HORIZONTAL:
                y0 = min(self._start_img_pt.y(), cur.y())
                y1 = max(self._start_img_pt.y(), cur.y())
                self._selection_img_rect = QRectF(0.0, y0, lw, max(1.0, y1 - y0))
            else:
                x0 = min(self._start_img_pt.x(), cur.x())
                x1 = max(self._start_img_pt.x(), cur.x())
                self._selection_img_rect = QRectF(x0, 0.0, max(1.0, x1 - x0), lh)
            self.update()
            event.accept()
            return
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton and self._dragging:
            self._dragging = False
            if self._selection_img_rect is not None:
                self.set_strip_selection(self._selection_img_rect)
            event.accept()
            return
        super().mouseReleaseEvent(event)

    def paintEvent(self, event) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)
        painter.fillRect(self.rect(), QColor("#f2f3f5"))

        target = self._image_target_rect()
        # Subtle card shadow & white backing
        painter.setPen(QPen(QColor("#dcdfe6"), 1.0))
        painter.setBrush(QColor("#ffffff"))
        painter.drawRect(target.adjusted(-0.5, -0.5, 0.5, 0.5))
        painter.drawImage(target, self._image)

        sel_w = self._selection_widget_rect()
        if sel_w is not None:
            painter.fillRect(sel_w, QColor(239, 68, 68, 72))
            pen = QPen(QColor("#ef4444"), 1.6, Qt.PenStyle.DashLine)
            painter.setPen(pen)
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawRect(sel_w)
        painter.end()


class _ResizeDialog(GlassDialog):
    def __init__(self, image: QImage, max_pixels: int, parent: ImageEditWindow):
        super().__init__(parent, parent.settings.glass_effect, dark=False)
        self.state = ImageResizeState(image.width(), image.height(), locked=True)
        self.max_pixels = max_pixels
        self.setWindowTitle("调整图像尺寸")
        self.units = QComboBox()
        self.units.addItem("像素", False)
        self.units.addItem("百分比", True)
        self.width_input = QSpinBox()
        self.height_input = QSpinBox()
        lock = QCheckBox("锁定宽高比")
        lock.setChecked(True)
        lock.toggled.connect(self.state.set_locked)
        self.details = QLabel()
        self.details.setWordWrap(True)
        self.buttons = QDialogButtonBox(
            QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel
        )
        self.buttons.accepted.connect(self.accept)
        self.buttons.rejected.connect(self.reject)
        layout = QFormLayout(self)
        layout.addRow("单位", self.units)
        layout.addRow("宽度", self.width_input)
        layout.addRow("高度", self.height_input)
        layout.addRow(lock)
        layout.addRow(self.details)
        layout.addRow(self.buttons)
        self.width_input.valueChanged.connect(self._set_width)
        self.height_input.valueChanged.connect(self._set_height)
        self.units.currentIndexChanged.connect(self._set_units)
        self._refresh()

    @property
    def pixel_size(self):
        return self.state.pixel_size()

    def _set_width(self, value):
        self.state.set_width(value)
        self._refresh()

    def _set_height(self, value):
        self.state.set_height(value)
        self._refresh()

    def _set_units(self):
        self.state.set_percent(self.units.currentData())
        self._refresh()

    def _refresh(self):
        for spinbox, value in ((self.width_input, self.state.width), (self.height_input, self.state.height)):
            with QSignalBlocker(spinbox):
                spinbox.setRange(1, self.state.maximum)
                spinbox.setSuffix(" %" if self.state.percent else " px")
                spinbox.setValue(value)
        width, height = self.pixel_size
        confirm = self.buttons.button(QDialogButtonBox.StandardButton.Ok)
        try:
            validate_edit_size(width, height, self.max_pixels)
        except ValueError as exc:
            self.details.setText(str(exc))
            confirm.setEnabled(False)
        else:
            self.details.setText(f"输出 {width} × {height} px")
            confirm.setEnabled(True)


class _PaddingDialog(GlassDialog):
    def __init__(self, image: QImage, max_pixels: int, parent: ImageEditWindow):
        super().__init__(parent, parent.settings.glass_effect, dark=False)
        self.setWindowTitle("图像扩边")
        self._settings = parent.settings
        self._width, self._height = image.width(), image.height()
        self._max_pixels = max_pixels
        self.color = QColor("white")
        self.edges = []
        layout = QFormLayout(self)
        for name in ("左侧", "上方", "右侧", "下方"):
            spin = QSpinBox()
            spin.setRange(0, 99999)
            spin.setSuffix(" px")
            spin.valueChanged.connect(self._refresh)
            self.edges.append(spin)
            layout.addRow(name, spin)
        self.color_button = QPushButton("#ffffff")
        self.color_button.setIcon(color_icon(self.color))
        self.color_button.clicked.connect(self._select_color)
        layout.addRow("边框颜色", self.color_button)
        self.details = QLabel()
        self.details.setWordWrap(True)
        layout.addRow(self.details)
        self.buttons = QDialogButtonBox(
            QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel
        )
        self.buttons.accepted.connect(self.accept)
        self.buttons.rejected.connect(self.reject)
        layout.addRow(self.buttons)
        self._refresh()

    @property
    def margins(self):
        return QMargins(*(spin.value() for spin in self.edges))

    def _create_color_dialog(self, initial: QColor):
        configure_qt_color_storage()
        if int(getattr(self._settings, "color_dialog_style", 1)) == 0:
            dialog = QColorDialog(initial, self)
            dialog.setWindowTitle("边框颜色")
            dialog.setOptions(
                QColorDialog.ColorDialogOption.ShowAlphaChannel
                | QColorDialog.ColorDialogOption.DontUseNativeDialog
            )
            dialog.setWindowFlag(Qt.WindowType.WindowStaysOnTopHint, True)
            dialog.setWindowModality(Qt.WindowModality.WindowModal)
            return dialog
        dialog = ModernColorDialog(initial, self, getattr(self._settings, "glass_effect", "liquid"))
        dialog.setWindowTitle("边框颜色")
        return dialog

    def _apply_selected_color(self, color: QColor) -> None:
        if color.isValid():
            self.color = QColor(color)
            name_format = QColor.NameFormat.HexArgb if color.alpha() < 255 else QColor.NameFormat.HexRgb
            self.color_button.setText(color.name(name_format))
            self.color_button.setIcon(color_icon(self.color))

    def _select_color(self):
        initial = QColor(self.color)
        dialog = self._create_color_dialog(initial)
        try:
            accepted = dialog.exec() == QDialog.DialogCode.Accepted
            chosen = dialog.selectedColor() if accepted else initial
            self._apply_selected_color(chosen if chosen.isValid() else initial)
        finally:
            dialog.deleteLater()

    def _refresh(self):
        margins = self.margins
        width = self._width + margins.left() + margins.right()
        height = self._height + margins.top() + margins.bottom()
        confirm = self.buttons.button(QDialogButtonBox.StandardButton.Ok)
        try:
            validate_edit_size(width, height, self._max_pixels)
        except ValueError as exc:
            self.details.setText(str(exc))
            confirm.setEnabled(False)
        else:
            self.details.setText(f"输出 {width} × {height} px")
            confirm.setEnabled(not margins.isNull())


class ImageEditWindow(GlassDialog):
    """Light-themed image editing & strip-delete window (`0x1400761de` / `0x140079f20`)."""

    action_triggered = Signal(object, str)  # (QImage, action_name)
    closed = Signal(object)

    def __init__(
        self,
        image: QImage,
        settings: Settings,
        *,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent, settings.glass_effect, dark=False)
        self.setObjectName("ImageEditWindow")
        self.settings = replace(settings)
        if image is None or image.isNull():
            placeholder = QImage(4, 4, QImage.Format.Format_ARGB32)
            placeholder.fill(QColor("#ffffff"))
            image = placeholder
        self.history = StripEditHistory(image)
        self._closed = False
        self._topmost = True

        self.setStyleSheet(GLASS_STYLE)
        self.setWindowTitle("PixPin 图像编辑")
        self.setWindowFlags(
            Qt.WindowType.Window
            | Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.WindowStaysOnTopHint
        )
        self.setMinimumSize(680, 440)
        self.resize(920, 620)

        QShortcut(QKeySequence("Ctrl+W"), self, activated=self.close)
        QShortcut(QKeySequence(Qt.Key.Key_Return), self, activated=self._trigger_active_crop)
        QShortcut(QKeySequence(Qt.Key.Key_Enter), self, activated=self._trigger_active_crop)
        QShortcut(QKeySequence(Qt.Key.Key_Escape), self, activated=self._clear_or_close)
        for sc_id, handler in (
            ("marks.undo", self.undo),
            ("marks.redo", self.redo),
            ("marks.clear", self.reset_image),
            ("editor.copy", lambda: self.trigger_action("copy_close")),
            ("editor.save", lambda: self.trigger_action("save")),
        ):
            seq_text = builtin_shortcut_key(sc_id, self.settings)
            if seq_text:
                QShortcut(QKeySequence.fromString(seq_text, QKeySequence.SequenceFormat.PortableText), self, activated=handler)

        root = QVBoxLayout(self)
        root.setContentsMargins(1, 1, 1, 1)
        root.setSpacing(0)

        # Title & strip-mode toolbar
        titlebar = _EditTitleBar(self)
        t_row = QHBoxLayout(titlebar)
        t_row.setContentsMargins(14, 8, 8, 8)
        t_row.setSpacing(8)
        title_lbl = QLabel("PixPin 图像编辑")
        title_lbl.setStyleSheet("font-size:14px;font-weight:600;color:#1f2329;")
        t_row.addWidget(title_lbl)
        t_row.addSpacing(12)

        self.horiz_btn = capture_icon_button("crop_horizontal", "横向条带裁切")
        self.horiz_btn.setCheckable(True)
        self.horiz_btn.setChecked(True)
        self.horiz_btn.setToolTip("拖拽框选一段水平区域，抽掉中间横条并上下无缝拼合")
        self.vert_btn = capture_icon_button("crop_vertical", "纵向条带裁切")
        self.vert_btn.setCheckable(True)
        self.vert_btn.setToolTip("拖拽框选一段垂直区域，抽掉中间纵条并左右无缝拼合")
        self.mode_group = QButtonGroup(self)
        self.mode_group.setExclusive(True)
        self.mode_group.addButton(self.horiz_btn, int(StripDeleteMode.HORIZONTAL))
        self.mode_group.addButton(self.vert_btn, int(StripDeleteMode.VERTICAL))
        t_row.addWidget(self.horiz_btn)
        t_row.addWidget(self.vert_btn)

        self.undo_btn = capture_icon_button("undo", "撤销")
        self.undo_btn.setToolTip("撤销上一次图像编辑 (Ctrl+Z)")
        self.undo_btn.clicked.connect(self.undo)
        self.redo_btn = capture_icon_button("redo", "重做")
        self.redo_btn.setToolTip("重做图像编辑 (Ctrl+Y)")
        self.redo_btn.clicked.connect(self.redo)
        self.reset_btn = capture_icon_button("refresh", "还原原图")
        self.reset_btn.clicked.connect(self.reset_image)
        t_row.addWidget(self.undo_btn)
        t_row.addWidget(self.redo_btn)
        t_row.addWidget(self.reset_btn)
        t_row.addStretch()

        self.topmost_btn = capture_icon_button("pin", "置顶")
        self.topmost_btn.setCheckable(True)
        self.topmost_btn.setChecked(True)
        self.topmost_btn.toggled.connect(self.set_topmost)
        t_row.addWidget(self.topmost_btn)

        for sym, tip, cb in (
            ("−", "最小化", self.showMinimized),
            ("□", "最大化/还原", self.toggle_maximized),
            ("×", "关闭 (Ctrl+W)", self.close),
        ):
            btn = QPushButton(sym)
            btn.setToolTip(tip)
            btn.setFixedWidth(30)
            btn.clicked.connect(cb)
            t_row.addWidget(btn)
        root.addWidget(titlebar)

        div_top = QFrame()
        div_top.setFixedHeight(1)
        div_top.setStyleSheet("background:#e5e6eb;")
        root.addWidget(div_top)

        tools = QHBoxLayout()
        tools.setContentsMargins(14, 5, 14, 5)
        self.transform_buttons = {}
        for key, label, callback in (
            ("resize", "调整尺寸", self._open_resize),
            ("rotate_cw", "右转 90°", lambda: self.rotate_current(clockwise=True)),
            ("rotate_ccw", "左转 90°", lambda: self.rotate_current(clockwise=False)),
            ("flip_horizontal", "水平翻转", lambda: self.flip_current(horizontal=True)),
            ("flip_vertical", "垂直翻转", lambda: self.flip_current(horizontal=False)),
            ("padding", "扩边", self._open_padding),
        ):
            button = capture_icon_button("refresh" if key == "rotate_cw" else key, label)
            button.clicked.connect(callback)
            self.transform_buttons[key] = button
            tools.addWidget(button)
        tools.addStretch()
        root.addLayout(tools)

        # Scrollable canvas area
        self.scroll = QScrollArea(self)
        self.scroll.setFrameShape(QFrame.Shape.NoFrame)
        self.scroll.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.canvas = _StripEditCanvas(self.history.current, self.scroll)
        self.scroll.setWidget(self.canvas)
        root.addWidget(self.scroll, 1)

        self.mode_group.idClicked.connect(lambda m: self.canvas.set_strip_mode(StripDeleteMode(m)))
        self.canvas.crop_requested.connect(self.apply_strip_delete)
        self.canvas.zoom_step_requested.connect(self._step_zoom)

        div_bot = QFrame()
        div_bot.setFixedHeight(1)
        div_bot.setStyleSheet("background:#e5e6eb;")
        root.addWidget(div_bot)

        # Actions Bar (`initActionsBar` `0x140079f20`) + `ImageEditStatusBar`
        status_container = QWidget(self)
        status_container.setObjectName("imageEditStatusBar")
        s_row = QHBoxLayout(status_container)
        s_row.setContentsMargins(14, 8, 8, 8)
        s_row.setSpacing(6)

        self.size_label = QLabel("")
        self.size_label.setStyleSheet("font-size:12px;color:#4e5969;font-weight:600;")
        s_row.addWidget(self.size_label)

        self.zoom_out_btn = QPushButton("−")
        self.zoom_out_btn.setFixedWidth(26)
        self.zoom_out_btn.clicked.connect(lambda: self._step_zoom(-1))
        self.zoom_label = QLabel("100%")
        self.zoom_label.setStyleSheet("font-size:12px;color:#646a73;min-width:42px;")
        self.zoom_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.zoom_in_btn = QPushButton("+")
        self.zoom_in_btn.setFixedWidth(26)
        self.zoom_in_btn.clicked.connect(lambda: self._step_zoom(1))
        s_row.addWidget(self.zoom_out_btn)
        s_row.addWidget(self.zoom_label)
        s_row.addWidget(self.zoom_in_btn)

        s_row.addStretch()

        self.action_buttons: dict[str, QPushButton] = {}
        for act_key, caption in (
            ("pin", "贴图"),
            ("ocr", "文字识别"),
            ("ocr_doc", "文档识别"),
            ("ocr_table", "表格识别"),
            ("translate", "翻译"),
            ("print", "打印"),
            ("quick_save", "快速保存"),
            ("save", "保存"),
            ("copy_close", "复制并关闭"),
        ):
            btn = QPushButton(caption)
            if act_key == "copy_close":
                btn.setObjectName("primary")
            btn.clicked.connect(lambda checked=False, k=act_key: self.trigger_action(k))
            self.action_buttons[act_key] = btn
            s_row.addWidget(btn)

        s_row.addWidget(QSizeGrip(self))
        root.addWidget(status_container)
        self._sync_ui_state()

    @property
    def current_image(self) -> QImage:
        return self.history.current

    def _sync_ui_state(self) -> None:
        img = self.history.current
        self.size_label.setText(f"{img.width()} × {img.height()} px")
        self.zoom_label.setText(f"{round(self.canvas.zoom * 100)}%")
        self.undo_btn.setEnabled(self.history.can_undo)
        self.redo_btn.setEnabled(self.history.can_redo)
        self.reset_btn.setEnabled(self.history.is_modified)

    def _step_zoom(self, direction: int) -> None:
        factor = 1.2 if direction > 0 else (1.0 / 1.2)
        self.canvas.set_zoom(self.canvas.zoom * factor)
        self._sync_ui_state()

    def _trigger_active_crop(self) -> None:
        self.canvas.trigger_crop()

    def _clear_or_close(self) -> None:
        if self.canvas.selection_image_rect is not None:
            self.canvas.clear_selection()
        else:
            self.close()

    def _commit_edit(self, image: QImage | None) -> bool:
        if image is None or image.isNull() or image.cacheKey() == self.history.current.cacheKey():
            return False
        self.canvas.set_image(self.history.commit(image))
        self._sync_ui_state()
        return True

    def apply_strip_delete(self, rect_logical: QRectF, mode: int) -> bool:
        return self._commit_edit(apply_strip_delete(self.current_image, rect_logical, mode))

    def resize_current(self, width: int, height: int) -> bool:
        return self._commit_edit(resize_image(
            self.current_image, width, height, max_pixels=self.settings.max_capture_pixels
        ))

    def rotate_current(self, *, clockwise: bool) -> bool:
        return self._commit_edit(rotate_image_90(self.current_image, clockwise=clockwise))

    def flip_current(self, *, horizontal: bool) -> bool:
        return self._commit_edit(flip_image(self.current_image, horizontal=horizontal))

    def pad_current(self, margins: QMargins, color: QColor) -> bool:
        return self._commit_edit(pad_image(
            self.current_image, margins, color, max_pixels=self.settings.max_capture_pixels
        ))

    def _open_resize(self):
        dialog = _ResizeDialog(self.current_image, self.settings.max_capture_pixels, self)
        try:
            if dialog.exec() == QDialog.DialogCode.Accepted:
                self.resize_current(*dialog.pixel_size)
        finally:
            dialog.deleteLater()

    def _open_padding(self):
        dialog = _PaddingDialog(self.current_image, self.settings.max_capture_pixels, self)
        try:
            if dialog.exec() == QDialog.DialogCode.Accepted:
                self.pad_current(dialog.margins, dialog.color)
        finally:
            dialog.deleteLater()

    def undo(self) -> bool:
        prev = self.history.undo()
        if prev is None:
            return False
        self.canvas.set_image(prev)
        self._sync_ui_state()
        return True

    def redo(self) -> bool:
        nxt = self.history.redo()
        if nxt is None:
            return False
        self.canvas.set_image(nxt)
        self._sync_ui_state()
        return True

    def reset_image(self) -> None:
        restored = self.history.reset_to_initial()
        self.canvas.set_image(restored)
        self._sync_ui_state()

    def trigger_action(self, action_key: str) -> None:
        img = self.history.current.copy()
        self.action_triggered.emit(img, action_key)
        if action_key in ("copy_close", "pin"):
            self.close()

    def toggle_maximized(self) -> None:
        if self.isMaximized():
            self.showNormal()
        else:
            self.showMaximized()

    def set_topmost(self, topmost: bool) -> None:
        self._topmost = bool(topmost)
        was_visible = self.isVisible()
        flags = Qt.WindowType.Window | Qt.WindowType.FramelessWindowHint
        if self._topmost:
            flags |= Qt.WindowType.WindowStaysOnTopHint
        self.setWindowFlags(flags)
        if was_visible:
            self.show()

    def keyPressEvent(self, event) -> None:
        if event.key() == Qt.Key.Key_Escape:
            self._clear_or_close()
            event.accept()
            return
        if event.key() in (Qt.Key.Key_Return, Qt.Key.Key_Enter) and self.canvas.selection_image_rect is not None:
            self._trigger_active_crop()
            event.accept()
            return
        if event.key() == Qt.Key.Key_W and event.modifiers() == Qt.KeyboardModifier.ControlModifier:
            self.close()
            event.accept()
            return
        matched = match_builtin_shortcut("editor", event.key(), event.modifiers(), self.settings)
        if matched == "editor.close":
            self._clear_or_close()
            event.accept()
            return
        if matched == "editor.copy":
            self.trigger_action("copy_close")
            event.accept()
            return
        if matched == "editor.save":
            self.trigger_action("save")
            event.accept()
            return
        if matched == "marks.undo":
            self.undo()
            event.accept()
            return
        if matched == "marks.redo":
            self.redo()
            event.accept()
            return
        if matched == "marks.clear":
            self.reset_image()
            event.accept()
            return
        super().keyPressEvent(event)

    def close_for_shutdown(self) -> None:
        self.close()

    def closeEvent(self, event) -> None:
        if not self._closed:
            self._closed = True
            self.closed.emit(self)
        super().closeEvent(event)
