"""Independent source-pixel selection border and surveyed round markers."""
from dataclasses import dataclass
from PySide6.QtCore import QPointF,QRectF,Qt
from PySide6.QtGui import QColor,QPen,QPainter


@dataclass(frozen=True)
class SelectionMarker:
    center: QPointF
    radius: float
    ring: float
    kind: str


def selection_frame_geometry(rect,width,dpr,anchor_mode,confirmed=True):
    half=width/2
    frame=QRectF(rect).adjusted(-half,-half,half,half)
    markers=[]
    if confirmed and anchor_mode:
        radius=5*dpr
        corners=(frame.topLeft(),frame.topRight(),frame.bottomRight(),frame.bottomLeft())
        edges=(QPointF(frame.center().x(),frame.top()),QPointF(frame.center().x(),frame.bottom()),
               QPointF(frame.left(),frame.center().y()),QPointF(frame.right(),frame.center().y()))
        if min(frame.width(),frame.height())>=4*radius+10:
            markers.extend(SelectionMarker(point,radius,max(1,radius/3),'corner') for point in corners)
        if anchor_mode==2 and min(frame.width(),frame.height())>=2*radius:
            markers.extend(SelectionMarker(point,radius,max(1,radius/4),'edge') for point in edges)
    return frame,tuple(markers)


def paint_selection_frame(painter,rect,width,dpr,anchor_mode,color,confirmed=True,*,outline=True):
    frame,markers=selection_frame_geometry(rect,width,dpr,anchor_mode,confirmed)
    painter.save()
    if outline and width>0:
        painter.setRenderHint(QPainter.RenderHint.Antialiasing,False)
        pen=QPen(QColor(color),width)
        pen.setJoinStyle(Qt.PenJoinStyle.MiterJoin)
        painter.setPen(pen)
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawRect(frame)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing,True)
    painter.setPen(Qt.PenStyle.NoPen)
    for marker in markers:
        painter.setBrush(QColor('white'))
        painter.drawEllipse(marker.center,marker.radius+marker.ring,marker.radius+marker.ring)
        painter.setBrush(QColor(color))
        painter.drawEllipse(marker.center,marker.radius,marker.radius)
    painter.restore()
