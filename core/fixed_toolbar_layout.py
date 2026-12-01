"""Logical geometry from the bounded fixed-toolbar mechanism specification."""
from dataclasses import dataclass
from PySide6.QtCore import QPoint,QRect,QSize


@dataclass(frozen=True)
class FixedToolbarLayout:
    size: QSize
    body: QRect
    grip: QRect
    logo: QRect
    buttons: tuple
    close: QRect
    close_hit: QRect
    close_sensor: QRect

    def more_anchor(self,index=-1):
        if not self.buttons:
            raise ValueError('No toolbar button to anchor')
        return QPoint(self.buttons[index].center().x(),self.body.y()+self.body.height()+4)


def fixed_toolbar_layout(count,shadow=20):
    if count < 0 or shadow < 0:
        raise ValueError('Toolbar count and shadow margin must be nonnegative')
    width=48+24+31*count+4*max(0,count-1)
    size=QSize(width+11+2*shadow,59+2*shadow)
    body=QRect(shadow,shadow+11,width,48)
    grip=QRect(shadow,shadow+11,48,48)
    logo=grip.adjusted(7,7,-7,-7)
    buttons=tuple(QRect(shadow+60+35*i,shadow+19,31,31) for i in range(count))
    close=QRect(size.width()-shadow-14,shadow,14,14)
    return FixedToolbarLayout(size,body,grip,logo,buttons,close,
                              close.adjusted(-2,-2,2,2),close.adjusted(-4,-4,4,4))
