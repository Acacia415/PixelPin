"""Independently drawn toolbar grip: global pointer delta and double-click reset."""
from PySide6.QtCore import QPointF, Qt, Signal
from PySide6.QtGui import QColor, QPainter
from PySide6.QtWidgets import QWidget


class ToolbarGrip(QWidget):
    position_requested = Signal(object)
    automatic_requested = Signal()

    def __init__(self, toolbar):
        super().__init__(toolbar)
        self._scale = 1.0
        self.setFixedWidth(20)
        self.setMinimumHeight(28)
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.SizeAllCursor)
        self.setAccessibleName("移动截图工具栏")
        self.setToolTip("拖动移动工具栏；双击恢复自动位置")
        self._pointer_start = None
        self._toolbar_start = None

    def set_icon_scale(self, scale: float) -> None:
        scale = float(scale)
        self._scale = scale
        self.setFixedWidth(round(20 * scale))
        self.setMinimumHeight(round(28 * scale))
        self.update()

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor("#bcbcbc"))
        center_x, center_y = self.width() / 2, self.height() / 2
        s = self._scale
        for x in (-3 * s, 3 * s):
            for y in (-6 * s, 0.0, 6 * s):
                painter.drawEllipse(QPointF(center_x + x, center_y + y), 1.5 * s, 1.5 * s)
        painter.end()

    def mousePressEvent(self, event):
        if event.button() != Qt.MouseButton.LeftButton:
            event.ignore()
            return
        self._pointer_start = event.globalPosition()
        self._toolbar_start = QPointF(self.parentWidget().pos())
        event.accept()

    def mouseMoveEvent(self, event):
        if self._pointer_start is not None and event.buttons() == Qt.MouseButton.LeftButton:
            self.position_requested.emit(self._toolbar_start + event.globalPosition() - self._pointer_start)
        event.accept()

    def mouseReleaseEvent(self, event):
        self._pointer_start = self._toolbar_start = None
        event.accept()

    def mouseDoubleClickEvent(self, event):
        if event.button() == Qt.MouseButton.LeftButton:
            self._pointer_start = self._toolbar_start = None
            self.automatic_requested.emit()
            event.accept()
        else:
            event.ignore()

    def hideEvent(self, event):
        self._pointer_start = self._toolbar_start = None
        super().hideEvent(event)
