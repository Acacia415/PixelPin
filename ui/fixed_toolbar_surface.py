"""Independent rounded split surface, cached shadow and close glyph."""
import math
from PySide6.QtCore import QRectF,Qt
from PySide6.QtGui import QColor,QImage,QPainter,QPainterPath,QPen,QPixmap
from PySide6.QtWidgets import QGraphicsDropShadowEffect,QGraphicsScene,QToolButton
from ui.glass import paint_glass


def fixed_toolbar_shadow(layout,ratio=1.):
    if ratio<=0:
        raise ValueError('Shadow pixel ratio must be positive')
    image=QImage(math.ceil(layout.size.width()*ratio),math.ceil(layout.size.height()*ratio),
                 QImage.Format.Format_ARGB32_Premultiplied)
    image.setDevicePixelRatio(ratio)
    image.fill(Qt.GlobalColor.transparent)
    path=QPainterPath()
    path.addRoundedRect(QRectF(layout.body),12,12)
    scene=QGraphicsScene()
    item=scene.addPath(path,QPen(Qt.PenStyle.NoPen),QColor('white'))
    effect=QGraphicsDropShadowEffect()
    effect.setOffset(0,0)
    effect.setBlurRadius(16*ratio)
    effect.setColor(QColor(0,0,0,60))
    item.setGraphicsEffect(effect)
    painter=QPainter(image)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    bounds=QRectF(0,0,layout.size.width(),layout.size.height())
    scene.render(painter,bounds,bounds,Qt.AspectRatioMode.IgnoreAspectRatio)
    # Keep only the shadow. A white source under translucent glass would flatten
    # its material and a dark source would tint the whole body.
    painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_Clear)
    painter.fillPath(path,Qt.GlobalColor.transparent)
    painter.end()
    scene.clear()
    return QPixmap.fromImage(image)


def paint_fixed_toolbar(painter,layout,effect,shadow):
    painter.save()
    painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_Source)
    painter.fillRect(layout.close_sensor,QColor(0,0,0,1))
    painter.restore()
    painter.drawPixmap(0,0,shadow)
    body=QRectF(layout.body)
    clip=QPainterPath()
    clip.addRoundedRect(body,12,12)
    painter.save()
    painter.setClipPath(clip)
    material=body.adjusted(-1,-1,1,1)
    paint_glass(painter,material,effect,12)
    painter.setClipRect(layout.grip,Qt.ClipOperation.IntersectClip)
    paint_glass(painter,material,effect,12,card=True)
    painter.restore()


class FixedCloseButton(QToolButton):
    def __init__(self,parent):
        super().__init__(parent)
        self.setAccessibleName('关闭菜单')
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setCursor(Qt.CursorShape.ArrowCursor)
        self.setAttribute(Qt.WidgetAttribute.WA_NoSystemBackground)
        self.setMouseTracking(True)

    def paintEvent(self,event):
        owner=self.parentWidget()
        if not owner.header_hovered or owner.fixed_layout is None:
            return
        glyph=owner.fixed_layout.close.translated(-self.pos()).adjusted(3,3,-3,-3)
        painter=QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(QPen(QColor('#ee5555' if self.underMouse() else '#888888'),2,
                            Qt.PenStyle.SolidLine,Qt.PenCapStyle.SquareCap,Qt.PenJoinStyle.BevelJoin))
        painter.drawLine(glyph.topLeft(),glyph.bottomRight())
        painter.drawLine(glyph.topRight(),glyph.bottomLeft())
        painter.end()

    def enterEvent(self,event):
        self.parentWidget().update()
        self.update()
        super().enterEvent(event)

    def leaveEvent(self,event):
        self.parentWidget().update()
        self.update()
        super().leaveEvent(event)
