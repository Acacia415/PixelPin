"""Independent Qt color picker assembled from the scoped mechanism report."""
from __future__ import annotations

from PySide6.QtCore import QEvent, QPoint, QPointF, QRectF, QSize, Qt, QTimer, Signal, QSignalBlocker
from PySide6.QtGui import (
    QColor,
    QCursor,
    QIcon,
    QKeySequence,
    QLinearGradient,
    QPainter,
    QPainterPath,
    QPen,
    QPixmap,
    QShortcut,
    QWindow,
)
from PySide6.QtWidgets import (
    QApplication,
    QComboBox,
    QFrame,
    QHBoxLayout,
    QLineEdit,
    QPushButton,
    QSizePolicy,
    QSpinBox,
    QVBoxLayout,
    QWidget,
)

from core.color_picker_state import ColorPickerState, load_color_format, save_color_format
from ui.glass import GlassDialog

PICK_HELPER_WINDOW_SIZE = QSize(5, 5)
PICK_HELPER_WINDOW_OFFSET = QPoint(-2, -2)
PICK_HELPER_WINDOW_FLAGS = (
    Qt.WindowType.Tool
    | Qt.WindowType.FramelessWindowHint
    | Qt.WindowType.WindowStaysOnTopHint
)
SLIDER_WHEEL_STEP = 0.01


def paint_checker(painter, rect, cell=4):
    painter.save()
    painter.setClipRect(rect)
    painter.fillRect(rect, QColor('white'))
    for y in range(int(rect.top()), int(rect.bottom()) + 1, cell):
        for x in range(int(rect.left()), int(rect.right()) + 1, cell):
            if ((x - int(rect.left())) // cell + (y - int(rect.top())) // cell) % 2:
                painter.fillRect(QRectF(x, y, cell, cell), QColor('#bcbcbc'))
    painter.restore()


def color_icon(color, size=QSize(16, 16)):
    pixmap = QPixmap(size)
    pixmap.fill(Qt.GlobalColor.transparent)
    p = QPainter(pixmap)
    area = QRectF(0, 0, size.width() - 2, size.height() - 2)
    paint_checker(p, area)
    p.fillRect(area, color)
    p.end()
    return QIcon(pixmap)


class ColorPlane(QWidget):
    changed = Signal(float, float)

    def __init__(self, state, parent=None):
        super().__init__(parent)
        self.state = state
        self.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Expanding)
        self.setMinimumSize(40, 40)

    def sizeHint(self):
        return QSize(210, 210)

    def plane_rect(self):
        return QRectF(self.rect()).adjusted(8, 8, -8, -8)

    def paintEvent(self, event):
        p = QPainter(self)
        r = self.plane_rect()
        horizontal = QLinearGradient(r.topLeft(), r.topRight())
        horizontal.setColorAt(0, QColor('white'))
        horizontal.setColorAt(1, QColor.fromHsvF(self.state.hue, 1, 1))
        p.fillRect(r, horizontal)
        vertical = QLinearGradient(r.topLeft(), r.bottomLeft())
        vertical.setColorAt(0, QColor(0, 0, 0, 0))
        vertical.setColorAt(1, QColor('black'))
        p.fillRect(r, vertical)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        center = QPointF(
            r.left() + self.state.saturation * r.width(),
            r.top() + (1 - self.state.value) * r.height(),
        )
        p.setBrush(QColor.fromHsvF(self.state.hue, self.state.saturation, self.state.value))
        p.setPen(QPen(QColor('gray'), 3))
        p.drawEllipse(center, 5, 5)
        p.setBrush(Qt.BrushStyle.NoBrush)
        p.setPen(QPen(QColor('white'), 2))
        p.drawEllipse(center, 5, 5)
        p.end()

    def choose(self, position):
        r = self.plane_rect()
        if r.width() > 0 and r.height() > 0:
            self.changed.emit(
                max(0.0, min(1.0, (position.x() - r.left()) / r.width())),
                max(0.0, min(1.0, 1.0 - (position.y() - r.top()) / r.height())),
            )

    def mousePressEvent(self, event):
        if event.button() == Qt.MouseButton.LeftButton:
            self.choose(event.position())
            event.accept()
        else:
            super().mousePressEvent(event)

    def mouseMoveEvent(self, event):
        if event.buttons() & Qt.MouseButton.LeftButton:
            self.choose(event.position())
            event.accept()
        else:
            super().mouseMoveEvent(event)


class ColorBar(QWidget):
    changed = Signal(float)

    def __init__(self, state, opacity=False, parent=None):
        super().__init__(parent)
        self.state = state
        self.opacity = opacity
        self.setMinimumHeight(10)
        self.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Preferred)

    def sizeHint(self):
        # Aligned with ColorSlider::sizeHint (0x1800168b0): 150 x 13 logical px.
        return QSize(150, 13)

    def track_rect(self) -> QRectF:
        return QRectF(self.rect()).adjusted(8, 3, -8, -3)

    def normalized_value(self) -> float:
        return (self.state.opacity / 100.0) if self.opacity else float(self.state.hue)

    def handle_fill_color(self) -> QColor:
        if not self.opacity:
            return QColor.fromHsvF(self.state.hue, 1.0, 1.0)
        # Aligned with ColorOpacitySlider::updateHandleColor (0x180016c30):
        # blend current RGB over opaque white so checkerboard never bleeds inside the knob.
        base = self.state.color()
        alpha = max(0.0, min(1.0, self.state.opacity / 100.0))
        red = int(base.red() * alpha + (1.0 - alpha) * 255.0)
        green = int(base.green() * alpha + (1.0 - alpha) * 255.0)
        blue = int(base.blue() * alpha + (1.0 - alpha) * 255.0)
        return QColor.fromRgb(red, green, blue)

    def paintEvent(self, event):
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        r = self.track_rect()
        if r.width() > 0 and r.height() > 0:
            radius = min(3.5, r.height() / 2.0)
            track_path = QPainterPath()
            track_path.addRoundedRect(r, radius, radius)
            p.save()
            p.setClipPath(track_path)
            gradient = QLinearGradient(r.topLeft(), r.topRight())
            if self.opacity:
                paint_checker(p, r)
                color = self.state.color()
                color.setAlpha(0)
                gradient.setColorAt(0, color)
                color.setAlpha(255)
                gradient.setColorAt(1, color)
            else:
                for i in range(7):
                    gradient.setColorAt(i / 6, QColor.fromHsvF(i / 6, 1, 1))
            p.fillRect(r, gradient)
            p.restore()
            value = self.normalized_value()
            center = QPointF(r.left() + r.width() * value, r.center().y())
            handle_radius = 4.5
            p.setBrush(self.handle_fill_color())
            p.setPen(QPen(QColor('gray'), 2.6))
            p.drawEllipse(center, handle_radius, handle_radius)
            p.setBrush(Qt.BrushStyle.NoBrush)
            p.setPen(QPen(QColor('white'), 1.8))
            p.drawEllipse(center, handle_radius, handle_radius)
        p.end()

    def choose(self, position):
        self.changed.emit(max(0.0, min(1.0, (position.x() - 8.0) / max(1, self.width() - 16))))

    def mousePressEvent(self, event):
        if event.button() == Qt.MouseButton.LeftButton:
            self.choose(event.position())
            event.accept()
        else:
            super().mousePressEvent(event)

    def mouseMoveEvent(self, event):
        if event.buttons() & Qt.MouseButton.LeftButton:
            self.choose(event.position())
            event.accept()
        else:
            super().mouseMoveEvent(event)

    def wheelEvent(self, event):
        # Aligned with ColorSlider::wheelEvent (0x180017500): +/- 0.01 per vertical notch.
        delta_y = event.angleDelta().y()
        if delta_y == 0:
            event.ignore()
            return
        current = self.normalized_value()
        step = SLIDER_WHEEL_STEP if delta_y > 0 else -SLIDER_WHEEL_STEP
        target = max(0.0, min(1.0, current + step))
        if abs(target - current) > 1e-12:
            self.changed.emit(target)
        event.accept()


def sample_screen_color(point):
    screen = QApplication.screenAt(point)
    if screen is None:
        return QColor()
    local = point - screen.geometry().topLeft()
    image = screen.grabWindow(0, local.x(), local.y(), 1, 1).toImage()
    return QColor() if image.isNull() else image.pixelColor(0, 0)


class ModernColorDialog(GlassDialog):
    currentColorChanged = Signal(QColor)

    def __init__(self, color, parent=None, effect='liquid', sampler=None):
        super().__init__(parent, effect)
        self.setObjectName('colorPicker')
        self.state = ColorPickerState(color)
        self._last = self.state.color()
        self._sampler = sampler or sample_screen_color
        self._picking = False
        self._pick_color = None
        self._last_cursor = None
        self._format = load_color_format()
        self._pick_window = QWindow()
        self._pick_window.setObjectName('colorPickerCursorHelper')
        self._pick_window.setFlags(PICK_HELPER_WINDOW_FLAGS)
        self._pick_window.resize(PICK_HELPER_WINDOW_SIZE)
        self._pick_window.setOpacity(0.0)
        self.setWindowTitle('选择颜色')
        self.setWindowFlag(Qt.WindowType.WindowStaysOnTopHint, True)
        self.setWindowModality(
            Qt.WindowModality.WindowModal if parent else Qt.WindowModality.ApplicationModal
        )
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.resize(273, 259)
        # Compact styling preserves the original small control layout.
        self.setStyleSheet(self.styleSheet() + '''
            QDialog#colorPicker {background:transparent;}
            QDialog#colorPicker QComboBox, QDialog#colorPicker QLineEdit,
            QDialog#colorPicker QSpinBox {padding:3px 2px; font-size:12px;}
            QDialog#colorPicker QComboBox {padding-right:15px;}
            /* Qt 6.12 stylesheets can collapse NoButtons edit fields when
               absent buttons are right aligned. Center their unused slots. */
            QDialog#colorPicker QSpinBox::up-button {subcontrol-position:top center; width:0; height:0;}
            QDialog#colorPicker QSpinBox::down-button {subcontrol-position:bottom center; width:0; height:0;}
            QDialog#colorPicker QPushButton {padding:4px 9px; font-size:12px;}
        ''')
        root = QVBoxLayout(self)
        root.setContentsMargins(0, 0, 0, 0)
        self.plane = ColorPlane(self.state)
        root.addWidget(self.plane, 1)
        bottom = QVBoxLayout()
        bottom.setContentsMargins(9, 9, 9, 9)
        root.addLayout(bottom)
        bars = QHBoxLayout()
        bottom.addLayout(bars)
        self.pick_button = QPushButton()
        self.pick_button.setCheckable(True)
        self.pick_button.setAutoDefault(False)
        self.pick_button.setDefault(False)
        self.pick_button.setToolTip('屏幕取色（空格）')
        self.pick_button.setAccessibleName('屏幕取色')
        pixmap = QPixmap(18, 18)
        pixmap.fill(Qt.GlobalColor.transparent)
        p = QPainter(pixmap)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        p.setPen(QPen(QColor('#444444'), 1.5))
        p.drawLine(4, 14, 13, 5)
        p.drawLine(10, 3, 15, 8)
        p.drawLine(3, 15, 6, 14)
        p.drawEllipse(QPointF(14, 4), 2, 2)
        p.end()
        self.pick_button.setIcon(QIcon(pixmap))
        bars.addWidget(self.pick_button)
        sliders = QVBoxLayout()
        sliders.setSpacing(0)
        bars.addLayout(sliders, 1)
        self.hue = ColorBar(self.state)
        self.alpha = ColorBar(self.state, True)
        sliders.addWidget(self.hue)
        sliders.addWidget(self.alpha)
        fields = QHBoxLayout()
        fields.setSpacing(0)
        bottom.addLayout(fields)
        self.format = QComboBox()
        self.format.addItems(['Hex', 'RGB', 'HSV'])
        self.format.setCurrentIndex(self._format)
        fields.addWidget(self.format)
        fields.addStretch()
        self.hex = QLineEdit()
        self.hex.setMaxLength(7)
        self.hex.setFixedWidth(68)
        fields.addWidget(self.hex)
        self.channels = []
        for name in ('通道 1', '通道 2', '通道 3'):
            spin = QSpinBox()
            spin.setAccessibleName(name)
            spin.setButtonSymbols(QSpinBox.ButtonSymbols.NoButtons)
            spin.setFixedWidth(34)
            self.channels.append(spin)
            fields.addWidget(spin)
            spin.valueChanged.connect(self.edit_channels)
        self.opacity = QSpinBox()
        self.opacity.setRange(0, 100)
        self.opacity.setSuffix('%')
        self.opacity.setButtonSymbols(QSpinBox.ButtonSymbols.NoButtons)
        self.opacity.setFixedWidth(46)
        self.opacity.setAccessibleName('透明度')
        fields.addWidget(self.opacity)
        line = QFrame()
        line.setFrameShape(QFrame.Shape.HLine)
        bottom.addWidget(line)
        footer = QHBoxLayout()
        footer.addStretch()
        bottom.addLayout(footer)
        self.confirm = QPushButton('确认')
        self.confirm.setAutoDefault(True)
        self.confirm.setDefault(True)
        self.cancel = QPushButton('取消')
        self.cancel.setAutoDefault(False)
        self.cancel.setDefault(False)
        footer.addWidget(self.confirm)
        footer.addWidget(self.cancel)
        self.confirm.clicked.connect(self.accept)
        self.cancel.clicked.connect(self.reject)
        self.plane.changed.connect(self.set_sv)
        self.hue.changed.connect(self.set_hue)
        self.alpha.changed.connect(lambda value: self.set_opacity(round(value * 100)))
        self.opacity.valueChanged.connect(self.set_opacity)
        self.hex.textChanged.connect(self.edit_hex)
        self.format.currentIndexChanged.connect(self.change_format)
        self.pick_button.clicked.connect(self.toggle_pick)
        self._timer = QTimer(self)
        self._timer.setInterval(30)
        self._timer.timeout.connect(self.poll_pick)
        self._space = QShortcut(QKeySequence(Qt.Key.Key_Space), self)
        self._space.setContext(Qt.ShortcutContext.WidgetWithChildrenShortcut)
        self._space.activated.connect(self.toggle_pick)
        self._return_shortcut = QShortcut(QKeySequence(Qt.Key.Key_Return), self)
        self._return_shortcut.setContext(Qt.ShortcutContext.WidgetWithChildrenShortcut)
        self._return_shortcut.activated.connect(self.accept)
        self._enter_shortcut = QShortcut(QKeySequence(Qt.Key.Key_Enter), self)
        self._enter_shortcut.setContext(Qt.ShortcutContext.WidgetWithChildrenShortcut)
        self._enter_shortcut.activated.connect(self.accept)
        self.refresh()

    def currentColor(self):
        return self.state.color()

    def selectedColor(self):
        return self.currentColor()

    def setColor(self, color):
        if self.state.set_color(color):
            self.refresh()

    def set_sv(self, saturation, value):
        self.state.set_sv(saturation, value)
        self.refresh()

    def set_hue(self, value):
        self.state.set_hue(value)
        self.refresh()

    def set_opacity(self, value):
        self.state.set_opacity(value)
        self.refresh()

    def edit_hex(self, text):
        if self.state.set_hex(text):
            self.refresh()

    def edit_channels(self, *_):
        if self.state.set_channels(self._format, [spin.value() for spin in self.channels]):
            self.refresh()

    def change_format(self, index):
        self._format = index
        save_color_format(index)
        self.refresh()

    def refresh(self):
        controls = [self.hex, self.opacity, *self.channels]
        blockers = [QSignalBlocker(widget) for widget in controls]
        self.hex.setVisible(self._format == 0)
        for i, spin in enumerate(self.channels):
            spin.setVisible(self._format != 0)
            spin.setRange(
                0,
                360 if self._format == 2 and i == 0 else 100 if self._format == 2 else 255,
            )
        color = self.currentColor()
        self.hex.setText(color.name())
        self.opacity.setValue(self.state.opacity)
        if self._format:
            for spin, value in zip(self.channels, self.state.channels(self._format)):
                spin.setValue(value)
        del blockers
        for widget in (self.plane, self.hue, self.alpha):
            widget.update()
        if color != self._last:
            self._last = QColor(color)
            self.currentColorChanged.emit(color)

    def _sync_pick_window(self, cursor_point: QPoint) -> None:
        if self._pick_window is not None:
            self._pick_window.setPosition(cursor_point + PICK_HELPER_WINDOW_OFFSET)

    def _hide_pick_window(self, *, destroy: bool = False) -> None:
        if self._pick_window is None:
            return
        self._pick_window.setVisible(False)
        if destroy:
            self._pick_window.destroy()

    def toggle_pick(self, *_):
        if self._picking:
            self.finish_pick()
        else:
            self.start_pick()

    def start_pick(self):
        if self._picking:
            return
        self._pick_color = self.currentColor()
        self._last_cursor = None
        self._picking = True
        self.pick_button.setChecked(True)
        self.installEventFilter(self)
        self.grabMouse(QCursor(Qt.CursorShape.CrossCursor))
        self.grabKeyboard()
        self.setMouseTracking(True)
        self._timer.start()
        cursor = QCursor.pos()
        if not self.update_pick(cursor):
            self.finish_pick(cancel=True)
            return
        self._sync_pick_window(cursor)
        self._pick_window.show()

    def update_pick(self, point):
        try:
            color = self._sampler(point)
        except (RuntimeError, OSError):
            color = QColor()
        if color.isValid():
            self.setColor(color)
            return True
        self.pick_button.setToolTip('屏幕取色暂不可用，请重试')
        return False

    def poll_pick(self):
        if not self._picking:
            return
        point = QCursor.pos()
        if point != self._last_cursor:
            self._last_cursor = point
            if not self.rect().contains(self.mapFromGlobal(point)):
                if not self.update_pick(point):
                    self.finish_pick(cancel=True)
                    return
                self._sync_pick_window(point)

    def finish_pick(self, cancel=False):
        if not self._picking:
            return
        try:
            if cancel:
                self.setColor(self._pick_color)
            else:
                self.update_pick(QCursor.pos())
        finally:
            self._picking = False
            self._timer.stop()
            self._hide_pick_window(destroy=False)
            self.removeEventFilter(self)
            self.releaseMouse()
            self.releaseKeyboard()
            self.setMouseTracking(False)
            self.pick_button.setChecked(False)

    def eventFilter(self, watched, event):
        if watched is self and self._picking:
            if event.type() == QEvent.Type.MouseMove:
                point = event.globalPosition().toPoint()
                if not self.update_pick(point):
                    self.finish_pick(cancel=True)
                else:
                    self._sync_pick_window(point)
                return True
            if event.type() == QEvent.Type.MouseButtonRelease:
                self.finish_pick()
                return True
            if event.type() == QEvent.Type.KeyPress:
                if event.matches(QKeySequence.StandardKey.Cancel):
                    self.finish_pick(cancel=True)
                elif event.key() == Qt.Key.Key_Space:
                    self.finish_pick()
                elif event.key() in (Qt.Key.Key_Return, Qt.Key.Key_Enter):
                    self.accept()
                event.accept()
                return True
        return super().eventFilter(watched, event)

    def closeEvent(self, event):
        self.finish_pick(cancel=True)
        self._hide_pick_window(destroy=True)
        super().closeEvent(event)

    def done(self, result):
        self.finish_pick(cancel=result != self.DialogCode.Accepted)
        self._hide_pick_window(destroy=True)
        super().done(result)
