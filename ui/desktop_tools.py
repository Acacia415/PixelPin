"""Original Qt desktop-entry implementation from the documented mechanism spec."""
from dataclasses import replace
from functools import partial
import logging

from PySide6.QtCore import QDateTime, QEvent, QObject, QPoint, QRect, QRectF, QSize, Qt, Signal, QTimer, QPropertyAnimation, Property, QEasingCurve
from PySide6.QtGui import QColor, QPainter, QPen, QRegion
from PySide6.QtWidgets import (QAbstractItemView, QApplication, QComboBox,
    QGridLayout, QHBoxLayout, QLabel, QListWidget,
    QListWidgetItem, QMenu, QPushButton, QToolButton, QVBoxLayout, QWidget)

from core.desktop_tools import (ACTION_BY_KEY, MODE_CHOICES,
    DesktopPositionStore, action_groups, constrain, constrain_ball, desktop_environment,
    edge_dock_target, next_day_midnight, popup_position, process_matches)
from core.fixed_toolbar_layout import fixed_toolbar_layout
from ui.glass import GlassDialog, GlassCard, paint_glass, apply_native_backdrop
from ui.desktop_more_panel import DesktopMorePanel
from ui.fixed_toolbar_surface import FixedCloseButton,fixed_toolbar_shadow,paint_fixed_toolbar
from utils.settings import Settings

log = logging.getLogger('pixelpin')
FLAGS = (Qt.WindowType.Tool | Qt.WindowType.FramelessWindowHint |
         Qt.WindowType.WindowStaysOnTopHint | Qt.WindowType.WindowDoesNotAcceptFocus)


def draw_symbol(painter, rect, key, color='#454545'):
    """Independent strokes; no original icon font, artwork or paths."""
    painter.save()
    painter.translate(QRectF(rect).center())
    painter.setPen(QPen(QColor(color), 1.7, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin))
    painter.setBrush(Qt.BrushStyle.NoBrush)
    if key == 'screenshot':
        for x, y, sx, sy in ((-8,-7,1,1),(8,-7,-1,1),(-8,7,1,-1),(8,7,-1,-1)):
            painter.drawLine(x,y,x+sx*5,y)
            painter.drawLine(x,y,x,y+sy*5)
    elif key == 'pin':
        painter.drawLine(-4,-8,5,-8)
        painter.drawLine(-2,-8,-2,-1)
        painter.drawLine(3,-8,3,-1)
        painter.drawLine(-5,1,6,1)
        painter.drawLine(-5,1,-2,-1)
        painter.drawLine(6,1,3,-1)
        painter.drawLine(0,1,0,9)
    elif key == 'delayScreenshot':
        painter.drawEllipse(QRectF(-8,-8,16,16))
        painter.drawLine(0,-5,0,0)
        painter.drawLine(0,0,4,2)
    elif key == 'translate':
        font = painter.font()
        font.setPixelSize(15)
        painter.setFont(font)
        painter.drawText(QRectF(-12,-12,24,24), Qt.AlignmentFlag.AlignCenter, '文A')
    elif key == 'ocr':
        painter.drawRect(QRect(-8,-8,16,16))
        font = painter.font()
        font.setPixelSize(13)
        painter.setFont(font)
        painter.drawText(QRectF(-8,-8,16,16),Qt.AlignmentFlag.AlignCenter,'A')
    elif key == 'gif':
        painter.drawRoundedRect(QRectF(-9,-6,12,12),1,1)
        painter.drawLine(3,-3,8,-6)
        painter.drawLine(8,-6,8,6)
        painter.drawLine(8,6,3,3)
    elif key in ('documentRecognition','longScreenshot'):
        painter.drawRect(QRect(-7,-9,14,18))
        for y in (-4,0,4):
            painter.drawLine(-3,y,4,y)
    elif key == 'tableRecognition':
        painter.drawRect(QRect(-8,-7,16,14))
        painter.drawLine(-8,-2,8,-2)
        painter.drawLine(-8,3,8,3)
        painter.drawLine(-2,-7,-2,7)
    elif key == 'formulaRecognition':
        font = painter.font()
        font.setPixelSize(12)
        painter.setFont(font)
        painter.drawText(QRectF(-13,-11,26,22),Qt.AlignmentFlag.AlignCenter,'f(x)')
    elif key == 'history_center':
        painter.drawEllipse(QRectF(-8,-8,16,16))
        painter.drawLine(0,-4,0,1)
        painter.drawLine(0,1,4,3)
    elif key == '__more__':
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor(color))
        for x in (-6,0,6):
            painter.drawEllipse(QRectF(x-1.4,-1.4,2.8,2.8))
    else:
        from pathlib import Path as _Path
        from PySide6.QtGui import QPixmap as _QPixmap
        from utils.storage_policy import bundle_root as _bundle_root

        logo_png = _Path(__file__).resolve().parent / 'icons' / 'pixelpin.png'
        if not logo_png.is_file():
            logo_png = _bundle_root() / 'ui' / 'icons' / 'pixelpin.png'
        pix = _QPixmap(str(logo_png)) if logo_png.is_file() else _QPixmap()
        if not pix.isNull():
            w = max(24.0, float(QRectF(rect).width()))
            h = max(24.0, float(QRectF(rect).height()))
            painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)
            painter.drawPixmap(QRectF(-w * 0.5, -h * 0.5, w, h), pix, QRectF(pix.rect()))
        else:
            painter.setPen(QPen(QColor('#3388ff'), 4, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
            painter.drawLine(-7,10,-3,-10)
            painter.drawLine(-3,-10,6,-10)
            painter.drawArc(QRectF(0,-10,11,12),-90*16,180*16)
            painter.drawLine(-4,2,6,2)
    painter.restore()


class DesktopButton(QToolButton):
    def __init__(self, key, callback, parent, label=False):
        super().__init__(parent)
        self.key, self.with_label = key, label
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.PointingHandCursor)
        name = '更多' if key == '__more__' else ACTION_BY_KEY[key].label
        self.setAccessibleName(name)
        self.setToolTip('更多工具' if key == '__more__' else name)
        self.setFixedSize(100, 64) if label else self.setFixedSize(31,31)
        self.clicked.connect(callback)

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setOpacity(getattr(self,'visual_opacity',1.0))
        if self.property('morePanelIcon'):
            if self.isDown():
                painter.setPen(Qt.PenStyle.NoPen)
                painter.setBrush(QColor('#3388ff'))
                painter.drawRoundedRect(QRectF(self.rect()).adjusted(1,1,-1,-1),6,6)
            color = '#ffffff' if self.isDown() else '#3388ff' if self.underMouse() else '#454545'
            painter.translate(QRectF(self.rect()).center())
            painter.scale(20/24,20/24)
            draw_symbol(painter,QRectF(-12,-12,24,24),self.key,color)
            painter.end()
            return
        if self.underMouse() or self.isDown():
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(QColor('#dbeaff' if self.isDown() else '#edf4ff'))
            painter.drawRoundedRect(QRectF(self.rect()).adjusted(1,1,-1,-1),5,5)
        area = QRect(0, 3, self.width(), 32) if self.with_label else self.rect()
        color = '#999999' if self.key in ACTION_BY_KEY and not ACTION_BY_KEY[self.key].available else '#454545'
        if self.property('fixedToolbarIcon'):
            painter.save()
            painter.translate(QRectF(self.rect()).center())
            painter.scale(21/24,21/24)
            draw_symbol(painter,QRectF(-12,-12,24,24),self.key,color)
            painter.restore()
        else:
            draw_symbol(painter, area, self.key,color)
        if self.with_label:
            painter.setPen(QColor('#202020'))
            painter.drawText(QRect(0,36,self.width(),24),Qt.AlignmentFlag.AlignCenter,self.accessibleName())
        painter.end()


class DesktopBall(QWidget):
    entered = Signal()
    left = Signal()
    clicked = Signal()
    dragged = Signal(object)
    context_requested = Signal(object)
    close_requested = Signal()
    idle_requested = Signal()
    drag_started = Signal()

    def __init__(self, parent=None, compact=False):
        super().__init__(parent, Qt.WindowType.Widget if parent else FLAGS)
        self.compact, self.effect = compact, 'liquid'
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating)
        self.setMouseTracking(True)
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setAccessibleName('桌面工具栏拖动柄' if compact else '桌面截图悬浮球')
        self.setToolTip('拖动移动工具栏；右键设置' if compact else '截图；拖动移动；右键设置')
        self.setFixedSize(48,48) if compact else self.setFixedSize(104,104)
        self.hovered, self.dragging = False, False
        self.tool_active = False
        self._press_close = self._close_hot = False
        self._start = self._window_start = None
        self._scale, self._opacity = 1., 1.
        self.docked = False
        self.dock_area = None
        self.restore_position = None
        self.dock_allowed = lambda:True
        self.position_animation = QPropertyAnimation(self,b'pos',self)
        self.position_animation.setDuration(300)
        self.position_animation.setEasingCurve(QEasingCurve.Type.OutCubic)
        self.opacity_animation = QPropertyAnimation(self, b'paintOpacity', self)
        self.opacity_animation.setDuration(200)
        self.scale_animation = QPropertyAnimation(self, b'paintScale', self)
        self.scale_animation.setDuration(150)
        for animation in (self.opacity_animation, self.scale_animation):
            animation.setEasingCurve(QEasingCurve.Type.OutCubic)
        self.idle_timer = QTimer(self)
        self.idle_timer.setSingleShot(True)
        self.idle_timer.setInterval(3000)
        self.idle_timer.timeout.connect(self.fade_idle)
        self.idle_opacity = .6

    def _set_opacity(self, value):
        self._opacity = value
        self.update()

    def _set_scale(self, value):
        self._scale = value
        self.update()

    paintOpacity = Property(float, lambda self: self._opacity, _set_opacity)
    paintScale = Property(float, lambda self: self._scale, _set_scale)

    def animate(self, animation, value):
        animation.stop()
        animation.setStartValue(animation.targetObject().property(bytes(animation.propertyName()).decode()))
        animation.setEndValue(value)
        animation.start()

    def fade_idle(self):
        if not self.compact and not self.hovered and not self.tool_active and not self.dragging and self.dock_allowed():
            self.animate(self.opacity_animation,self.idle_opacity)
            self.idle_requested.emit()

    def set_tool_active(self,active):
        active = bool(active)
        if self.compact or self.tool_active == active:
            return
        self.tool_active = active
        if active:
            self.idle_timer.stop()
            self.animate(self.opacity_animation,1.)
            if not self.hovered:
                self.animate(self.scale_animation,1.1)
        elif not self.hovered and not self.dragging:
            self.animate(self.scale_animation,1.)
            self.idle_timer.start()

    def dock(self,area):
        if self.compact or self.docked:
            return
        result = edge_dock_target(self.pos(),area)
        if result is None:
            return
        target,_ = result
        self.restore_position = QPoint(self.pos())
        self.dock_area = QRect(area)
        self.docked = True
        self.position_animation.stop()
        self.position_animation.setStartValue(self.pos())
        self.position_animation.setEndValue(target)
        self.update_edge_mask()
        self.position_animation.start()

    def reset_docking(self,restore=True):
        self.position_animation.stop()
        if self.docked and restore and self.restore_position is not None:
            self.move(self.restore_position)
        self.docked = False
        self.dock_area = None
        self.restore_position = None
        self.clearMask()

    def update_edge_mask(self):
        if self.docked and self.dock_area is not None:
            clip = self.dock_area.intersected(self.geometry()).translated(-self.pos())
            self.setMask(QRegion(clip))

    def moveEvent(self,event):
        self.update_edge_mask()
        super().moveEvent(event)

    def body_rect(self):
        side = 44 * self._scale
        return QRectF((self.width()-side)/2,(self.height()-side)/2,side,side)

    def close_rect(self):
        app = QApplication.instance()
        screen = app.screenAt(self.geometry().center()) or app.primaryScreen()
        area = self.dock_area if self.docked and self.dock_area is not None else screen.availableGeometry()
        left_half = self.geometry().center().x() < area.center().x()
        return QRect(19 if left_half else 71,19,14,14)

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        if self.compact:
            painter.translate(QRectF(self.rect()).center())
            painter.scale(34/32,34/32)
            draw_symbol(painter,QRectF(-16,-16,32,32),'logo')
            painter.end()
            return
        painter.setOpacity(self._opacity)
        body = self.body_rect()
        if not self.compact:
            for spread, alpha in ((7,3),(5,5),(3,8),(1,10)):
                painter.setPen(Qt.PenStyle.NoPen)
                painter.setBrush(QColor(0,0,0,alpha))
                painter.drawRoundedRect(body.adjusted(-spread,-spread,spread,spread),12+spread,12+spread)
        paint_glass(painter,body,self.effect,12*self._scale)
        painter.save()
        painter.translate(self.rect().center())
        painter.scale(self._scale,self._scale)
        draw_symbol(painter,QRectF(-16,-16,32,32),'logo')
        painter.restore()
        if self.hovered and not self.compact:
            rect = self.close_rect().adjusted(3,3,-3,-3)
            painter.setPen(QPen(QColor('#ee5555' if self._close_hot else '#777777'),1.4))
            painter.drawLine(rect.topLeft(),rect.bottomRight())
            painter.drawLine(rect.topRight(),rect.bottomLeft())
        painter.end()

    def enterEvent(self, event):
        self.hovered = True
        self.idle_timer.stop()
        if not self.compact:
            self.animate(self.opacity_animation,1.)
            self.animate(self.scale_animation,1.1)
        self.entered.emit()
        super().enterEvent(event)

    def leaveEvent(self, event):
        self.hovered = False
        if not self.compact and not self.tool_active:
            self.animate(self.scale_animation,1.)
            self.idle_timer.start()
        self.left.emit()
        super().leaveEvent(event)

    def mousePressEvent(self, event):
        if event.button() == Qt.MouseButton.RightButton:
            self.context_requested.emit(event.globalPosition().toPoint())
        elif event.button() == Qt.MouseButton.LeftButton:
            self._press_close = not self.compact and self.hovered and self.close_rect().contains(event.position().toPoint())
            if self._press_close:
                event.accept()
                return
            self._start = event.globalPosition().toPoint()
            self._window_start = self.window().pos()
            self.dragging = self.compact
            if self.compact:
                self.setCursor(Qt.CursorShape.ClosedHandCursor)
            self.idle_timer.stop()
        event.accept()

    def mouseMoveEvent(self, event):
        if self.compact and self._start is None:
            self.setCursor(Qt.CursorShape.OpenHandCursor)
        hot = self.hovered and not self.compact and self.close_rect().contains(event.position().toPoint())
        if hot != self._close_hot:
            self._close_hot = hot
            self.update()
        if self._press_close:
            event.accept()
            return
        if self._start is not None and event.buttons() & Qt.MouseButton.LeftButton:
            delta = event.globalPosition().toPoint() - self._start
            if not self.dragging and delta.manhattanLength() > 5:
                self.dragging = True
                if self.docked:
                    self.reset_docking()
                    self._window_start = self.window().pos()
                self.drag_started.emit()
            if self.dragging:
                self.window().move(self._window_start + delta)
                self.left.emit()
        event.accept()

    def mouseReleaseEvent(self, event):
        if event.button() != Qt.MouseButton.LeftButton:
            super().mouseReleaseEvent(event)
            return
        if event.button() == Qt.MouseButton.LeftButton and self._press_close:
            self._press_close = False
            if self.hovered and self.close_rect().contains(event.position().toPoint()):
                self.close_requested.emit()
            event.accept()
            return
        if event.button() == Qt.MouseButton.LeftButton and self._start is not None:
            if self.dragging:
                self.dragged.emit(self.window().pos())
            elif self.hovered and not self.compact and self.close_rect().contains(event.position().toPoint()):
                self.close_requested.emit()
            elif not self.compact:
                self.clicked.emit()
        self._start = self._window_start = None
        self.dragging = False
        if self.compact:
            self.setCursor(Qt.CursorShape.ArrowCursor)
        elif not self.tool_active:
            self.idle_timer.start()
        event.accept()

    def mouseDoubleClickEvent(self,event):
        if not self.compact and event.button() == Qt.MouseButton.LeftButton and self.dragging:
            event.accept()
            return
        super().mouseDoubleClickEvent(event)

    def hideEvent(self, event):
        self._start = self._window_start = None
        self.dragging = self.hovered = False
        self.tool_active = False
        self._press_close = self._close_hot = False
        if self.compact:
            self.setCursor(Qt.CursorShape.ArrowCursor)
        self.idle_timer.stop()
        self.opacity_animation.stop()
        self.scale_animation.stop()
        super().hideEvent(event)


class DesktopStrip(QWidget):
    entered = Signal()
    left = Signal()
    dismissed = Signal()
    context_requested = Signal(object)
    close_requested = Signal()

    def __init__(self, grid=False):
        super().__init__(None, FLAGS | Qt.WindowType.NoDropShadowWindowHint)
        self.effect = 'liquid'
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating)
        self.layout = QGridLayout(self) if grid else QHBoxLayout(self)
        self.layout.setContentsMargins(6,6,6,6)
        self.layout.setSpacing(2)
        self.buttons = []
        self.fixed_grip = None
        self.fixed_layout = None
        self.header_hovered = False
        self._shadow_key = None
        self._shadow = None
        self.close_button = FixedCloseButton(self)
        self.close_button.clicked.connect(self.close_requested)
        self.close_button.hide()
        self.pinned = False
        self.expanded = False
        self._expansion = 0.0
        self._disposed = False
        self.expansion_animation = QPropertyAnimation(self,b'expansionProgress',self)
        self.expansion_animation.setDuration(200)
        self.expansion_animation.setEasingCurve(QEasingCurve.Type.OutCubic)
        self.expansion_animation.finished.connect(self.expansion_finished)

    def get_expansion(self):
        return self._expansion

    def set_expansion(self,value):
        self._expansion = max(0.0,min(1.0,float(value)))
        for button in self.buttons:
            button.visual_opacity = self._expansion
            button.update()
        self.update()

    expansionProgress = Property(float,get_expansion,set_expansion)

    def clear_pressed(self):
        for button in self.buttons:
            button.setDown(False)
            button.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,False)
            button.update()

    def set_pinned(self,pinned):
        self.expansion_animation.stop()
        self.pinned = pinned
        self.header_hovered = False
        self.close_button.hide()
        self.fixed_layout = None
        self._shadow_key = self._shadow = None
        self.layout.setEnabled(not pinned)
        if not pinned:
            self.setMinimumSize(0,0)
            self.setMaximumSize(16777215,16777215)
        self.expanded = False
        self.set_expansion(1.0 if pinned else 0.0)

    def finish_layout(self):
        if not self.pinned:
            self.adjustSize()
            return
        self.fixed_layout=fixed_toolbar_layout(len(self.buttons))
        self.setFixedSize(self.fixed_layout.size)
        self.fixed_grip.setGeometry(self.fixed_layout.grip)
        for button,rect in zip(self.buttons,self.fixed_layout.buttons):
            button.setGeometry(rect)
            button.show()
        self.close_button.setGeometry(self.fixed_layout.close_hit)
        self.close_button.show()
        self.close_button.raise_()

    def shadow_pixmap(self):
        ratio=self.devicePixelRatioF()
        key=(self.width(),self.height(),ratio)
        if self._shadow_key != key:
            self._shadow=fixed_toolbar_shadow(self.fixed_layout,ratio)
            self._shadow_key=key
        return self._shadow

    def present(self):
        if self._disposed or self.expanded:
            return
        self.expansion_animation.stop()
        self.expanded = True
        self.clear_pressed()
        self.set_expansion(1.0 if self.pinned else 0.0)
        self.show()
        self.raise_()
        if not self.pinned:
            self.expansion_animation.setStartValue(0.0)
            self.expansion_animation.setEndValue(1.0)
            self.expansion_animation.start()

    def retract(self):
        if self._disposed or self.pinned or not self.expanded:
            return
        self.expanded = False
        self.clear_pressed()
        self.expansion_animation.stop()
        self.expansion_animation.setStartValue(1.0)
        self.expansion_animation.setEndValue(0.0)
        self.expansion_animation.start()

    def expansion_finished(self):
        if not self._disposed and not self.expanded:
            self.hide()

    def dispose(self):
        self._disposed = True
        self.expansion_animation.stop()
        self.hide()

    def paintEvent(self,event):
        painter = QPainter(self)
        painter.setOpacity(self._expansion)
        if self.pinned and self.fixed_layout is not None:
            paint_fixed_toolbar(painter,self.fixed_layout,self.effect,self.shadow_pixmap())
        else:
            paint_glass(painter,self.rect(),self.effect,10)
        painter.end()

    def showEvent(self,event):
        super().showEvent(event)
        # A whole-window DWM surface would remain opaque during painter fades.
        apply_native_backdrop(self,'solid')
        self.native_backdrop_enabled = False

    def hideEvent(self,event):
        self.expansion_animation.stop()
        self.expanded = False
        self.header_hovered = False
        self.close_button.setDown(False)
        self.close_button.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,False)
        self.clear_pressed()
        self.set_expansion(0.0)
        super().hideEvent(event)
        self.dismissed.emit()

    def enterEvent(self,event):
        self.header_hovered = True
        self.update()
        self.close_button.update()
        self.entered.emit()
        super().enterEvent(event)

    def leaveEvent(self,event):
        self.header_hovered = False
        self.update()
        self.close_button.update()
        self.left.emit()
        super().leaveEvent(event)

    def contextMenuEvent(self,event):
        if self.pinned:
            event.accept()
        else:
            self.context_requested.emit(event.globalPos())

    def mousePressEvent(self,event):
        if self.pinned and event.button() == Qt.MouseButton.RightButton:
            self.context_requested.emit(event.globalPosition().toPoint())
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseReleaseEvent(self,event):
        if (self.pinned and self.header_hovered and event.button() == Qt.MouseButton.LeftButton
                and self.fixed_layout.close_hit.contains(event.position().toPoint())
                and not self.fixed_grip.dragging):
            self.close_requested.emit()
            event.accept()
            return
        super().mouseReleaseEvent(event)

    def clear_buttons(self):
        for button in self.buttons:
            self.layout.removeWidget(button)
            button.hide()
            button.deleteLater()
        self.buttons.clear()


class ActionHandle(QWidget):
    def __init__(self,parent=None):
        super().__init__(parent)
        self.setFixedSize(16,31)
        self.setCursor(Qt.CursorShape.SizeAllCursor)
        self.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents)

    def paintEvent(self,event):
        painter = QPainter(self)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor('#bbbbbb'))
        for x in (5,8):
            for y in (11,14,17,20):
                painter.drawEllipse(QRectF(x,y,1.3,1.3))
        painter.end()


class ActionRow(QWidget):
    def __init__(self,key,group,parent=None):
        super().__init__(parent)
        self.key = key
        row = QHBoxLayout(self)
        row.setContentsMargins(10,0,10,0)
        row.setSpacing(8)
        handle = ActionHandle(self)
        row.addWidget(handle)
        icon = DesktopButton(key,lambda:None,self)
        icon.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents)
        icon.setCursor(Qt.CursorShape.ArrowCursor)
        row.addWidget(icon)
        action = ACTION_BY_KEY[key]
        name = QLabel(action.label)
        if not action.available:
            name.setStyleSheet('color:#999999;')
            name.setToolTip('此能力尚待实现；保留编排配置，完成后可使用。')
        row.addWidget(name,1)
        self.choice = QComboBox()
        for text,value in (('始终显示',0),('更多工具',1),('始终隐藏',2)):
            self.choice.addItem(text,value)
        self.choice.setCurrentIndex(group)
        self.choice.setFixedWidth(144)
        self.choice.setStyleSheet('QComboBox {border:0;background:transparent;color:#888888;padding:5px 8px;}')
        row.addWidget(self.choice)


class DesktopOptionsDialog(GlassDialog):
    settings_changed = Signal(object)

    def __init__(self, settings, parent=None):
        super().__init__(parent,settings.glass_effect)
        self.settings = settings
        self.setWindowTitle('PixelPin')
        self.resize(422,561)
        root = QVBoxLayout(self)
        root.setContentsMargins(0,16,0,0)
        root.setSpacing(10)
        card = GlassCard(effect=settings.glass_effect)
        card_layout = QVBoxLayout(card)
        card_layout.setContentsMargins(10,8,10,8)
        self.listing = QListWidget()
        self.listing.setDragDropMode(QAbstractItemView.DragDropMode.InternalMove)
        self.listing.setDefaultDropAction(Qt.DropAction.MoveAction)
        self.listing.setSelectionMode(QAbstractItemView.SelectionMode.SingleSelection)
        self.listing.setVerticalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.listing.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self.listing.setStyleSheet('QListWidget {border:0;background:transparent;outline:0;} QListWidget::item {background:transparent;border:0;} QListWidget::item:selected {background:#eef5ff;}')
        card_layout.addWidget(self.listing)
        body = QHBoxLayout()
        body.setContentsMargins(18,0,18,0)
        body.addWidget(card)
        root.addLayout(body,1)
        self.rows = {}
        self.populate(settings)
        note = QLabel('* 拖动项目以调整顺序。使用下拉菜单更改每个操作的显示位置。')
        note.setStyleSheet('color:#888888;font-size:11px;padding-left:18px;')
        note.setWordWrap(True)
        root.addWidget(note)
        footer = QWidget()
        footer.setStyleSheet('QWidget {background:rgba(255,255,255,240);border-top:1px solid #ededed;}')
        buttons = QHBoxLayout(footer)
        buttons.setContentsMargins(18,10,18,12)
        self.restore_button = QPushButton('恢复默认')
        self.restore_button.setStyleSheet('border:0;background:transparent;color:#3388ff;padding:4px;')
        self.restore_button.clicked.connect(lambda:self.populate(Settings()))
        buttons.addWidget(self.restore_button)
        buttons.addStretch()
        self.confirm_button = QPushButton('确认')
        self.confirm_button.setStyleSheet('background:#3388ff;color:white;border:0;border-radius:3px;')
        self.confirm_button.clicked.connect(self.commit)
        self.cancel_button = QPushButton('取消')
        self.cancel_button.clicked.connect(self.reject)
        buttons.addWidget(self.confirm_button)
        buttons.addWidget(self.cancel_button)
        root.addWidget(footer)

    def populate(self,settings):
        self.listing.clear()
        self.rows.clear()
        for group,keys in enumerate(action_groups(settings.desktop_always_show,settings.desktop_more,settings.desktop_always_hide)):
            for key in keys:
                item = QListWidgetItem()
                item.setData(Qt.ItemDataRole.UserRole,key)
                item.setSizeHint(QSize(340,43))
                self.listing.addItem(item)
                row = ActionRow(key,group)
                self.rows[key] = row
                self.listing.setItemWidget(item,row)

    def commit(self):
        groups = [[],[],[]]
        for i in range(self.listing.count()):
            key = self.listing.item(i).data(Qt.ItemDataRole.UserRole)
            groups[self.rows[key].choice.currentData()].append(key)
        values = [','.join(group) for group in groups]
        candidate = replace(self.settings,desktop_always_show=values[0],desktop_more=values[1],desktop_always_hide=values[2])
        candidate.validate()
        self.settings_changed.emit(candidate)
        self.accept()


class ReenableIllustration(QWidget):
    """Independently drawn location diagram; never loads reference assets."""
    def __init__(self,parent=None):
        super().__init__(parent)
        self.setFixedSize(328,122)

    def paintEvent(self,event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(QPen(QColor('#dddddd'),1))
        painter.setBrush(QColor('#f3f3f3'))
        painter.drawRoundedRect(QRectF(1,1,326,120),6,6)
        painter.fillRect(QRect(8,8,67,105),QColor('white'))
        painter.setPen(QColor('#3388ff'))
        painter.drawText(QRect(16,18,55,24),Qt.AlignmentFlag.AlignLeft,'系统')
        painter.setPen(QColor('#666666'))
        painter.drawText(QRect(92,15,220,24),Qt.AlignmentFlag.AlignLeft,'系统')
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor('white'))
        painter.drawRoundedRect(QRectF(85,45,232,58),5,5)
        font = painter.font()
        font.setPixelSize(11)
        painter.setFont(font)
        painter.setPen(QColor('#333333'))
        painter.drawText(QRect(94,59,105,24),Qt.AlignmentFlag.AlignVCenter,'桌面工具栏显示')
        painter.setPen(QPen(QColor('#3388ff'),1))
        painter.setBrush(QColor('#f8fbff'))
        painter.drawRoundedRect(QRectF(202,58,104,26),3,3)
        painter.drawText(QRect(209,58,80,26),Qt.AlignmentFlag.AlignVCenter,'悬浮球模式')
        painter.drawLine(292,69,296,73)
        painter.drawLine(296,73,300,69)
        painter.end()


class CloseInformationIcon(QWidget):
    def __init__(self):
        super().__init__()
        self.setFixedSize(24,24)

    def paintEvent(self,event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(QPen(QColor('#3388ff'),1.7))
        painter.drawEllipse(QRectF(3,3,18,18))
        painter.drawLine(12,11,12,17)
        painter.setBrush(QColor('#3388ff'))
        painter.drawEllipse(QRectF(11.3,7,1.4,1.4))
        painter.end()


class DesktopCloseConfirmDialog(GlassDialog):
    def __init__(self,effect='liquid',parent=None):
        super().__init__(parent,effect)
        self.setWindowFlags(Qt.WindowType.Dialog | Qt.WindowType.FramelessWindowHint | Qt.WindowType.WindowStaysOnTopHint)
        self.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        self.setWindowTitle('关闭悬浮球')
        self.setWindowModality(Qt.WindowModality.ApplicationModal)
        self.setFixedWidth(360)
        root = QVBoxLayout(self)
        root.setContentsMargins(16,16,16,16)
        root.setSpacing(0)
        heading = QHBoxLayout()
        heading.setSpacing(8)
        info = CloseInformationIcon()
        heading.addWidget(info,0,Qt.AlignmentFlag.AlignTop)
        message = QLabel('使用悬浮球可快速截图。确定要关闭此功能吗？')
        message.setWordWrap(True)
        message.setMinimumHeight(36)
        heading.addWidget(message,1)
        self.close_button = QPushButton('×')
        self.close_button.setFixedSize(28,28)
        self.close_button.setStyleSheet('border:0;background:transparent;padding:0;font-size:20px;color:#888888;')
        self.close_button.clicked.connect(self.reject)
        heading.addWidget(self.close_button,0,Qt.AlignmentFlag.AlignTop)
        root.addLayout(heading)
        root.addSpacing(16)
        root.addWidget(ReenableIllustration())
        root.addSpacing(12)
        hint = QLabel('如需重新启用悬浮球，请前往托盘“配置” → 系统 → 桌面工具栏显示。')
        hint.setWordWrap(True)
        hint.setMinimumHeight(32)
        hint.setStyleSheet('font-size:12px;color:#777777;')
        root.addWidget(hint)
        root.addSpacing(12)
        buttons = QHBoxLayout()
        buttons.setSpacing(12)
        self.disable_button = QPushButton('永久关闭')
        self.keep_button = QPushButton('保留')
        self.keep_button.setStyleSheet('background:#3388ff;color:white;border:0;border-radius:4px;')
        self.disable_button.setFixedSize(158,36)
        self.keep_button.setFixedSize(158,36)
        self.disable_button.clicked.connect(self.accept)
        self.keep_button.clicked.connect(self.reject)
        self.keep_button.setDefault(True)
        buttons.addWidget(self.disable_button)
        buttons.addWidget(self.keep_button)
        root.addLayout(buttons)


class DesktopTools(QObject):
    action_requested = Signal(str)
    settings_requested = Signal(object)
    configuration_requested = Signal()
    error = Signal(str)

    def __init__(self, settings, parent=None, store=None):
        super().__init__(parent)
        self.store = store or DesktopPositionStore()
        self.settings = settings
        self.hidden_reasons = set()
        self._hidden_until = self.store.hidden_until()
        if self._hidden_until > QDateTime.currentMSecsSinceEpoch():
            self.hidden_reasons.add('today')
        self.capture_active = False
        self.stopped = False
        self.options = None
        self.confirmation = None
        self._menu_depth = 0
        self._hover_epoch = 0
        self.ball = DesktopBall()
        self.ball.dock_allowed = self.can_dock
        self.ball.idle_requested.connect(self.dock_ball)
        self.ball.drag_started.connect(self.drag_started)
        self.strip = DesktopStrip()
        self.strip_ball = DesktopBall(self.strip,compact=True)
        self.strip.fixed_grip = self.strip_ball
        self.strip.close_requested.connect(self.close_menu)
        self.strip_ball.hide()
        self.more_panel = DesktopMorePanel(self.strip,DesktopButton,settings.glass_effect)
        self.more_panel.action_requested.connect(self.activate)
        self.more_panel.adjust_requested.connect(self.open_options)
        self.more_panel.closed.connect(self.more_closed)
        self.more_button = None
        self.more_hover_timer = QTimer(self)
        self.more_hover_timer.setSingleShot(True)
        self.more_hover_timer.setInterval(100)
        self.more_hover_timer.timeout.connect(self.close_more_after_button_leave)
        self.collapse_timer = QTimer(self)
        self.collapse_timer.setSingleShot(True)
        self.collapse_timer.setInterval(50)
        self.collapse_timer.timeout.connect(self.collapse)
        for window in (self.ball,self.strip,self.more_panel):
            window.context_requested.connect(self.context_menu)
        self.ball.entered.connect(self.collapse_timer.stop)
        self.ball.left.connect(self.schedule_collapse)
        self.strip.entered.connect(self.tools_entered)
        self.strip.left.connect(self.strip_left)
        self.strip.dismissed.connect(self.strip_dismissed)
        self.more_panel.entered.connect(self.tools_entered)
        self.more_panel.left.connect(self.more_left)
        self.ball.entered.connect(self.expand)
        self.ball.clicked.connect(lambda:self.activate('screenshot'))
        for ball in (self.ball,self.strip_ball):
            ball.dragged.connect(self.position_finished)
            ball.context_requested.connect(self.context_menu) if ball is self.strip_ball else None
            ball.close_requested.connect(self.close_menu)
        self.environment_timer = QTimer(self)
        self.environment_timer.setInterval(3000)
        self.environment_timer.timeout.connect(self.refresh_environment)
        self.apply_settings(settings,initial=True)
        self.environment_timer.start()

    def area(self, point=None):
        app = QApplication.instance()
        screen = app.screenAt(point if point is not None else self.active_window().geometry().center()) or app.primaryScreen()
        return screen.availableGeometry()

    def active_window(self):
        return self.strip if self.settings.desktop_toolbar_mode == 1 else self.ball

    def apply_settings(self,settings,initial=False):
        self._hover_epoch += 1
        self.more_hover_timer.stop()
        self.more_panel.hide()
        self.collapse_timer.stop()
        self.more_button = None
        old_mode = self.settings.desktop_toolbar_mode
        if old_mode != settings.desktop_toolbar_mode:
            self.ball.reset_docking()
        old_geometry = self.active_window().geometry()
        self.strip.hide()
        self.strip.set_pinned(settings.desktop_toolbar_mode == 1)
        self.settings = settings
        self.groups = action_groups(settings.desktop_always_show,settings.desktop_more,settings.desktop_always_hide)
        for window in (self.ball,self.strip,self.more_panel,self.strip_ball):
            window.effect = settings.glass_effect
            window.update()
        self.ball.idle_opacity = settings.desktop_idle_opacity / 100
        self.strip.clear_buttons()
        self.strip.layout.removeWidget(self.strip_ball)
        self.strip_ball.setVisible(settings.desktop_toolbar_mode == 1)
        if settings.desktop_toolbar_mode == 1:
            self.strip.layout.setContentsMargins(0,0,0,0)
        else:
            self.strip.layout.setContentsMargins(5,5,5,5)
            self.strip.layout.setSpacing(2)
        # Remove spacing from the previous mode before rebuilding.
        for i in reversed(range(self.strip.layout.count())):
            if self.strip.layout.itemAt(i).spacerItem():
                self.strip.layout.takeAt(i)
        for key in (*self.groups[0],'__more__'):
            if key != '__more__' and not ACTION_BY_KEY[key].available:
                continue
            button = DesktopButton(key, self.more_clicked if key == '__more__' else lambda _=False,k=key:self.activate(k),self.strip)
            if key == '__more__':
                self.more_button = button
                button.installEventFilter(self)
            self.strip.buttons.append(button)
            button.setProperty('fixedToolbarIcon',settings.desktop_toolbar_mode == 1)
            if settings.desktop_toolbar_mode != 1:
                self.strip.layout.addWidget(button)
        self.strip.finish_layout()
        self.strip.set_expansion(1.0 if self.strip.pinned else 0.0)
        self.more_panel.set_actions(key for key in self.groups[1] if ACTION_BY_KEY[key].available)
        if initial or old_mode != settings.desktop_toolbar_mode:
            point = self.store.load(settings.desktop_toolbar_mode)
            area = self.area()
            if point is None:
                point = QPoint(area.right()-76,area.center().y()-52)
                if settings.desktop_toolbar_mode == 1:
                    point.setX(area.right()+1-self.strip.width()-16)
                if not initial and old_mode != 2:
                    anchor = old_geometry.center()
                    x = old_geometry.left() if anchor.x() < area.center().x() else old_geometry.right()+1-self.active_window().width()
                    point = QPoint(x,anchor.y()-self.active_window().height()//2)
            bounded = constrain_ball(point,area) if settings.desktop_toolbar_mode == 0 else constrain(point,self.active_window().size(),area)
            self.active_window().move(bounded)
        if not settings.desktop_hide_fullscreen:
            self.hidden_reasons.discard('fullscreen')
        if not settings.desktop_hide_processes.strip():
            self.hidden_reasons.discard('process')
        self.set_hidden('screenshot',self.capture_active and settings.desktop_hide_screenshot)
        self.sync_visibility()

    def sync_visibility(self):
        if self.stopped:
            return
        visible = not self.stopped and not self.hidden_reasons
        self.ball.setVisible(visible and self.settings.desktop_toolbar_mode == 0)
        if visible and self.settings.desktop_toolbar_mode == 1:
            self.strip.present()
        else:
            self.strip.hide()
            self.more_panel.hide()
        if self.ball.isVisible():
            self.ball.idle_timer.start()

    def set_hidden(self,reason,enabled):
        previous = set(self.hidden_reasons)
        self.hidden_reasons.add(reason) if enabled else self.hidden_reasons.discard(reason)
        if previous != self.hidden_reasons:
            if enabled:
                self._hover_epoch += 1
            self.sync_visibility()

    def set_capture_active(self,active):
        self.capture_active = active
        self.set_hidden('screenshot',active and self.settings.desktop_hide_screenshot)

    def set_history_entry(self, enabled: bool):
        self.more_panel.set_history_entry(bool(enabled))

    def refresh_environment(self):
        app = QApplication.instance()
        self.refresh_snooze()
        if self.stopped or self.settings.desktop_toolbar_mode == 2 or app.platformName() == 'offscreen':
            return
        try:
            screen = app.screenAt(self.active_window().geometry().center()) or app.primaryScreen()
            fullscreen,path = desktop_environment(screen.name(),[int(w.winId()) for w in (self.ball,self.strip,self.more_panel)],
                                                  (screen.geometry().x(),screen.geometry().y()))
            self.set_hidden('fullscreen',fullscreen and self.settings.desktop_hide_fullscreen)
            self.set_hidden('process',process_matches(path,self.settings.desktop_hide_processes))
        except OSError as exc:
            log.debug('Desktop visibility probe unavailable: %s',exc)

    def expand(self):
        if self.stopped or self.hidden_reasons or self.settings.desktop_toolbar_mode != 0 or self.ball.dragging:
            return
        anchor = self.ball.body_rect().toRect().translated(self.ball.pos())
        self.collapse_timer.stop()
        self.strip.move(popup_position(anchor,self.strip.size(),self.area(anchor.center())))
        self.strip.present()
        self.ball.idle_timer.stop()

    def schedule_collapse(self):
        if not self.stopped:
            self.collapse_timer.start()

    def set_ball_tool_active(self,active):
        if not self.stopped:
            self.ball.set_tool_active(active and self.settings.desktop_toolbar_mode == 0
                                      and self.ball.isVisible() and self.strip.isVisible())

    def tools_entered(self):
        if self.stopped:
            return
        self.collapse_timer.stop()
        self.set_ball_tool_active(True)

    def interaction_retained(self):
        return (self.options is not None or self.confirmation is not None or self._menu_depth
                or any(button.isDown() for button in self.strip.buttons))

    def more_left(self):
        if not self.stopped:
            QTimer.singleShot(50,self,partial(self.more_leave_feedback,self._hover_epoch))

    def more_leave_feedback(self,epoch):
        if self.stopped or epoch != self._hover_epoch:
            return
        if (not self.strip.underMouse() and not self.more_panel.pointer_inside
                and not self.interaction_retained()):
            self.set_ball_tool_active(False)

    def strip_left(self):
        if self.stopped or self.more_panel.isVisible() or self.more_panel.pointer_inside:
            return
        self.set_ball_tool_active(False)
        self.collapse()

    def strip_dismissed(self):
        if self.stopped:
            return
        self._hover_epoch += 1
        self.set_ball_tool_active(False)
        if self.settings.desktop_toolbar_mode == 0 and self.ball.isVisible() and not self.ball.hovered:
            self.ball.idle_timer.start()

    def collapse(self):
        if self.stopped or self.settings.desktop_toolbar_mode != 0 or not self.strip.expanded:
            return
        if self.interaction_retained() or self.more_panel.pointer_inside:
            return
        if any(w.isVisible() and w.underMouse() for w in (self.ball,self.strip)):
            return
        self.set_ball_tool_active(False)
        self.retract_strip()

    def retract_strip(self):
        self.collapse_timer.stop()
        self.more_hover_timer.stop()
        self.strip.retract()
        self.more_panel.hide()

    def activate(self,key):
        if self.stopped or self.hidden_reasons or not ACTION_BY_KEY[key].available:
            return
        self.more_panel.hide()
        if self.settings.desktop_toolbar_mode == 0:
            self.retract_strip()
        self.action_requested.emit(key)

    def eventFilter(self,watched,event):
        if watched is self.more_button and not self.stopped:
            if event.type() == QEvent.Type.Enter:
                self.show_more()
            elif event.type() == QEvent.Type.Leave:
                self.more_hover_timer.start()
        return False

    def show_more(self):
        if self.stopped or self.hidden_reasons or self.more_button is None or not self.strip.isVisible():
            return
        anchor = QPoint(self.more_button.mapToGlobal(self.more_button.rect().center()).x(),
                        self.strip.geometry().y()+self.strip.height()+4)
        avoid=self.strip.geometry()
        if self.strip.pinned:
            body=self.strip.fixed_layout.body
            anchor.setY(self.strip.y()+body.y()+body.height()+4)
            avoid=body.translated(self.strip.pos())
        self.more_panel.show_at(anchor,self.area(anchor),avoid)
        self.ball.idle_timer.stop()

    def toggle_more(self):
        # Compatibility entry for prior scripts; pointer behavior uses show_more.
        self.show_more()

    def close_more_after_button_leave(self):
        if self.stopped:
            return
        if self.more_button is not None and not self.more_button.underMouse() and not self.more_panel.pointer_inside:
            self.more_panel.hide()

    def more_clicked(self):
        if self.stopped:
            return
        self.more_panel.hide()
        if self.settings.desktop_toolbar_mode == 0:
            self.retract_strip()

    def more_closed(self):
        if self.stopped:
            return
        if self.more_button is not None:
            self.more_button.setDown(False)
        self.collapse_timer.start()

    def position_finished(self,point):
        self.strip.hide() if self.settings.desktop_toolbar_mode == 0 else None
        window = self.active_window()
        area = self.area(window.geometry().center())
        window.move(constrain_ball(point,area) if self.settings.desktop_toolbar_mode == 0 else constrain(point,window.size(),area))
        try:
            self.store.save(self.settings.desktop_toolbar_mode,window.pos())
        except OSError as exc:
            log.warning('Desktop position save failed: %s',exc)

    def open_options(self):
        if self.stopped:
            return
        self.more_panel.hide()
        if self.options is None:
            self.options = DesktopOptionsDialog(self.settings)
            self.options.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
            self.options.settings_changed.connect(self.settings_requested)
            self.options.finished.connect(self.options_closed)
        self.options.show()
        self.options.raise_()
        self.options.activateWindow()

    def options_closed(self,*_):
        self.options = None
        if not self.stopped:
            self.collapse_timer.start()

    def hide_temporarily(self):
        self.set_hidden('temporary',True)

    def restore(self):
        if self._hidden_until or self.store.hidden_until():
            try:
                self.store.set_hidden_until(0)
            except OSError as exc:
                self.error.emit(f'无法保存桌面工具栏恢复状态：{exc}')
                return
        self._hidden_until = 0
        self.set_hidden('today',False)
        self.set_hidden('temporary',False)

    def refresh_snooze(self):
        if self.stopped or not self._hidden_until or self._hidden_until > QDateTime.currentMSecsSinceEpoch():
            return
        try:
            self.store.set_hidden_until(0)
        except OSError as exc:
            self.error.emit(f'今日隐藏已到期，但未能清除保存状态：{exc}')
        self._hidden_until = 0
        self.set_hidden('today',False)

    def hide_for_today(self):
        deadline = next_day_midnight()
        try:
            self.store.set_hidden_until(deadline)
        except OSError as exc:
            self.error.emit(f'无法保存今日隐藏状态：{exc}')
            return
        self._hidden_until = deadline
        self.set_hidden('today',True)

    def can_dock(self):
        return (not self.stopped and not self.hidden_reasons and self.settings.desktop_toolbar_mode == 0
                and not self.ball.hovered and not self.ball.tool_active and not self.ball.dragging and not self._menu_depth
                and self.options is None and self.confirmation is None
                and not self.strip.isVisible() and not self.more_panel.isVisible())

    def dock_ball(self):
        if self.can_dock():
            self.ball.dock(self.area(self.ball.geometry().center()))

    def drag_started(self):
        self.strip.hide()
        self.more_panel.hide()
        self.collapse_timer.stop()

    def display_changed(self):
        if self.stopped or self.settings.desktop_toolbar_mode == 2:
            return
        self.ball.reset_docking()
        self.position_finished(self.active_window().pos())

    def _add_hide_conditions(self,menu):
        for label,field in (('全屏时隐藏','desktop_hide_fullscreen'),('截图时隐藏','desktop_hide_screenshot')):
            action = menu.addAction(label)
            action.setCheckable(True)
            action.setChecked(getattr(self.settings,field))
            action.triggered.connect(lambda checked,f=field:self.settings_requested.emit(replace(self.settings,**{f:checked})))

    def _add_mode_switch(self,menu):
        mode = 1 if self.settings.desktop_toolbar_mode == 0 else 0
        menu.addAction('工具栏模式' if mode == 1 else '图标模式',
                       lambda:self.settings_requested.emit(replace(self.settings,desktop_toolbar_mode=mode)))

    def _add_close_actions(self,menu):
        menu.addAction('今日不再显示',self.hide_for_today)
        menu.addAction('永久关闭',self.confirm_permanent_close)

    def build_close_menu(self):
        menu = QMenu(self.active_window())
        self._add_close_actions(menu)
        menu.addSeparator()
        self._add_hide_conditions(menu)
        menu.addSeparator()
        self._add_mode_switch(menu)
        menu.addAction('设置',self.configuration_requested.emit)
        return menu

    def _exec_menu(self,menu,point):
        self._menu_depth += 1
        self.ball.idle_timer.stop()
        try:
            menu.exec(point)
        finally:
            self._menu_depth -= 1
            menu.deleteLater()
            if not self.stopped:
                self.collapse_timer.start()
                if not self.ball.hovered and not self.ball.tool_active:
                    self.ball.idle_timer.start()

    def close_menu(self):
        if self.stopped:
            return
        if self.settings.desktop_toolbar_mode == 1:
            point=self.strip.mapToGlobal(self.strip.fixed_layout.close.bottomRight())
        else:
            point=self.ball.mapToGlobal(self.ball.close_rect().bottomRight())
        self._exec_menu(self.build_close_menu(),point)

    def confirm_permanent_close(self):
        if self.stopped or self.confirmation is not None:
            return
        dialog = DesktopCloseConfirmDialog(self.settings.glass_effect)
        self.confirmation = dialog
        self.ball.idle_timer.stop()
        area = self.area()
        dialog.adjustSize()
        dialog.move(constrain(QPoint(self.active_window().geometry().center().x()-dialog.width()//2,
                                     self.active_window().geometry().center().y()-dialog.height()//2),dialog.size(),area))
        try:
            accepted = dialog.exec() == dialog.DialogCode.Accepted
        finally:
            self.confirmation = None
            dialog.deleteLater()
        if self.stopped:
            return
        if accepted:
            try:
                self.store.set_hidden_until(0)
            except OSError as exc:
                self.error.emit(f'无法保存关闭状态：{exc}')
                return
            self._hidden_until = 0
            self.hidden_reasons.discard('today')
            self.settings_requested.emit(replace(self.settings,desktop_toolbar_mode=2))
        else:
            self.ball.idle_timer.start()

    def context_menu(self,point):
        menu = QMenu(self.active_window())
        menu.addAction('设置',self.configuration_requested.emit)
        menu.addAction('自定义按钮',self.open_options)
        menu.addSeparator()
        self._add_mode_switch(menu)
        menu.addSeparator()
        menu.addAction('延时截图',lambda:self.activate('delayScreenshot'))
        opacity = menu.addMenu('空闲透明度')
        for value in (20,40,60,80,100):
            action = opacity.addAction(f'{value}%')
            action.setCheckable(True)
            action.setChecked(self.settings.desktop_idle_opacity == value)
            action.triggered.connect(lambda _=False,v=value:self.settings_requested.emit(replace(self.settings,desktop_idle_opacity=v)))
        menu.addSeparator()
        self._add_hide_conditions(menu)
        menu.addAction('指定程序中隐藏...',self.configure_processes)
        menu.addSeparator()
        self._add_close_actions(menu.addMenu('关闭'))
        self._exec_menu(menu,point)

    def configure_processes(self):
        from PySide6.QtWidgets import QInputDialog
        text,accepted = QInputDialog.getText(None,'指定程序中隐藏','程序名或完整路径，使用分号分隔：',text=self.settings.desktop_hide_processes)
        if accepted:
            self.settings_requested.emit(replace(self.settings,desktop_hide_processes=text.strip()))

    def shutdown(self):
        if self.stopped:
            return
        self.stopped = True
        self._hover_epoch += 1
        self.more_hover_timer.stop()
        self.more_panel.dispose()
        self.strip.dispose()
        self.ball.position_animation.stop()
        self.environment_timer.stop()
        self.collapse_timer.stop()
        if self.confirmation is not None:
            self.confirmation.reject()
        if self.options is not None:
            self.options.close()
        for window in (self.ball,self.strip,self.more_panel):
            window.close()
            window.deleteLater()
