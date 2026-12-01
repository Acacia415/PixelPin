"""Independent More Tools widget from the documented desktop-panel specification."""
from __future__ import annotations

from PySide6.QtCore import QEvent,QRect,QRectF,QSize,Qt,Signal,QTimer
from PySide6.QtGui import QColor,QIcon,QPainter,QPen,QPixmap
from PySide6.QtWidgets import QApplication,QStyle,QToolButton,QWidget

from core.desktop_tools import HISTORY_DESKTOP_ACTION
from core.more_panel_layout import more_panel_layout,more_panel_position
from ui.glass import paint_glass


class MoreAdjustButton(QToolButton):
    def __init__(self,parent):
        super().__init__(parent)
        self.setText('调整')
        self.setAccessibleName('调整更多工具按钮')
        self.setToolTip('调整')
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        self.setAutoRaise(True)
        self.setToolButtonStyle(Qt.ToolButtonStyle.ToolButtonTextBesideIcon)
        self.setIconSize(QSize(16,16))
        pixmap = QPixmap(16,16)
        pixmap.fill(Qt.GlobalColor.transparent)
        painter = QPainter(pixmap)
        self.paint_adjust_icon(painter,QColor('#888888'))
        painter.end()
        self.setIcon(QIcon(pixmap))
        self.setStyleSheet('QToolButton {border:0;background:transparent;padding:0;}')

    @staticmethod
    def paint_adjust_icon(painter,color):
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(QPen(color,1.4))
        for y,x in ((4,5),(11,11)):
            painter.drawLine(1,y,15,y)
            painter.setBrush(QColor('white'))
            painter.drawEllipse(QRectF(x-2,y-2,4,4))

    def sizeHint(self):
        hint = super().sizeHint()
        return QSize(max(hint.width(),self.fontMetrics().horizontalAdvance(self.text())+20),32)

    def paintEvent(self,event):
        painter = QPainter(self)
        color = QColor('#3388ff' if self.underMouse() or self.isDown() else '#888888')
        painter.save()
        painter.translate(0,8)
        self.paint_adjust_icon(painter,color)
        painter.restore()
        painter.setPen(color)
        painter.drawText(QRect(20,0,self.width()-20,32),Qt.AlignmentFlag.AlignVCenter,self.text())
        painter.end()


class DesktopMorePanel(QWidget):
    action_requested = Signal(str)
    adjust_requested = Signal()
    closed = Signal()
    entered = Signal()
    left = Signal()
    context_requested = Signal(object)

    def __init__(self,owner,button_factory,effect='liquid'):
        flags = (Qt.WindowType.Tool | Qt.WindowType.FramelessWindowHint |
                 Qt.WindowType.WindowStaysOnTopHint | Qt.WindowType.WindowDoesNotAcceptFocus |
                 Qt.WindowType.NoDropShadowWindowHint)
        super().__init__(None,flags)
        self.setObjectName('desktopMorePanel')
        self.setAccessibleName('更多工具')
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating)
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.owner,self.button_factory,self.effect = owner,button_factory,effect
        self.setFont(owner.font())
        self.keys,self.buttons = (),[]
        self._tool_keys = ()
        self._history_enabled = False
        self.pointer_inside = False
        self._opened = self._disposed = False
        self.adjust_button = MoreAdjustButton(self)
        self.adjust_button.clicked.connect(self.adjust)
        self.leave_timer = QTimer(self)
        self.leave_timer.setSingleShot(True)
        self.leave_timer.setInterval(100)
        self.leave_timer.timeout.connect(self.close_after_leave)
        self.panel_layout = None
        self.relayout()
        app = QApplication.instance()
        if app is not None:
            app.installEventFilter(self)

    def set_history_entry(self, enabled: bool):
        self._history_enabled = enabled
        self.set_actions(self._tool_keys)

    def set_actions(self,keys):
        self._tool_keys = tuple(keys)
        history = HISTORY_DESKTOP_ACTION.key
        keys = self._tool_keys
        if self._history_enabled and history not in keys:
            keys = (*keys, history)
        if keys != self.keys:
            for button in self.buttons:
                button.hide()
                button.deleteLater()
            self.keys = keys
            self.buttons = []
            for key in keys:
                callback = lambda _=False, k=key: self.trigger(k)
                if key == history:
                    button = QToolButton(self)
                    button.setFixedSize(31, 31)
                    button.setAutoRaise(True)
                    button.setFocusPolicy(Qt.FocusPolicy.NoFocus)
                    button.setToolTip(HISTORY_DESKTOP_ACTION.label)
                    button.setAccessibleName(HISTORY_DESKTOP_ACTION.label)
                    icon = self.style().standardIcon(QStyle.StandardPixmap.SP_FileDialogDetailedView)
                    button.setIcon(icon)
                    button.clicked.connect(callback)
                else:
                    button = self.button_factory(key, callback, self)
                button.setProperty('morePanelIcon',True)
                self.buttons.append(button)
                button.show()
        self.relayout()

    def relayout(self):
        self.panel_layout = more_panel_layout(len(self.buttons),self.adjust_button.sizeHint().width())
        self.setFixedSize(self.panel_layout.size)
        for button,rect in zip(self.buttons,self.panel_layout.items):
            button.setGeometry(rect)
        self.adjust_button.setGeometry(self.panel_layout.adjust)
        self.adjust_button.show()
        self.update()

    def show_at(self,anchor,area,avoid):
        if self._disposed:
            return
        self.setFont(self.owner.font())
        self.relayout()
        self.move(more_panel_position(anchor,self.size(),area,avoid))
        self.show()
        self.raise_()

    def paintEvent(self,event):
        if self.panel_layout is None:
            return
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        body = QRectF(self.panel_layout.body)
        for spread,alpha in ((5,3),(3,5),(1,8)):
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(QColor(0,0,0,alpha))
            painter.drawRoundedRect(body.adjusted(-spread,-spread,spread,spread),8+spread,8+spread)
        paint_glass(painter,body,self.effect,8)
        if self.panel_layout.divider_y is not None:
            painter.setPen(QPen(QColor('#e5e5e5'),1))
            painter.drawLine(12,self.panel_layout.divider_y,self.width()-12,self.panel_layout.divider_y)
        painter.end()

    def showEvent(self,event):
        self._opened = True
        super().showEvent(event)

    def hideEvent(self,event):
        self.leave_timer.stop()
        self.pointer_inside = False
        for button in self.buttons:
            button.setDown(False)
            button.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,False)
        was_open = self._opened
        self._opened = False
        super().hideEvent(event)
        if was_open:
            self.closed.emit()

    def enterEvent(self,event):
        self.pointer_inside = True
        self.leave_timer.stop()
        self.entered.emit()
        super().enterEvent(event)

    def leaveEvent(self,event):
        self.pointer_inside = False
        self.leave_timer.start()
        self.left.emit()
        super().leaveEvent(event)

    def close_after_leave(self):
        if not self._disposed and not self.pointer_inside:
            self.hide()

    def eventFilter(self,watched,event):
        if not self._disposed and self.isVisible():
            if watched is self.owner and event.type() == QEvent.Type.Hide:
                self.hide()
            elif event.type() == QEvent.Type.MouseButtonPress:
                point = event.globalPosition().toPoint()
                if not self.geometry().contains(point) and not self.owner.geometry().contains(point):
                    self.hide()
        return False

    def trigger(self,key):
        if not self._disposed and key in self.keys:
            self.action_requested.emit(key)
            self.hide()

    def adjust(self):
        if self._disposed:
            return
        self.hide()
        self.adjust_requested.emit()

    def dispose(self):
        if self._disposed:
            return
        self._disposed = True
        self.leave_timer.stop()
        app = QApplication.instance()
        if app is not None:
            app.removeEventFilter(self)
        self.hide()
