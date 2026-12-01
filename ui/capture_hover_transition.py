"""Independent physical-coordinate hover animation; output uses Qt rounding."""
from dataclasses import dataclass
import time
from PySide6.QtCore import QObject,QRectF,QTimer,Signal
from core.geometry import PixelRect


@dataclass(frozen=True)
class VisualRect:
    """Floating physical coordinates for painting, never a capture request."""
    x: float
    y: float
    width: float
    height: float

    @property
    def right(self):return self.x+self.width
    @property
    def bottom(self):return self.y+self.height

    def intersection(self,other):
        left,top=max(self.x,other.x),max(self.y,other.y)
        right,bottom=min(self.right,other.right),min(self.bottom,other.bottom)
        return VisualRect(left,top,right-left,bottom-top) if right>left and bottom>top else None


class HoverTransition(QObject):
    changed=Signal()
    DURATION=.120

    def __init__(self,parent=None,clock=None):
        super().__init__(parent)
        self.clock=clock or time.monotonic
        self.current=None;self.target=None;self._origin=None
        self._started=None;self._segment_phase=0.0
        self.timer=QTimer(self);self.timer.setInterval(17);self.timer.timeout.connect(self.advance)

    @property
    def running(self):return self._started is not None

    def visual_rect(self):
        rect=self.current
        return VisualRect(rect.x(),rect.y(),rect.width(),rect.height()) if rect is not None else None

    def pixel_rect(self):
        if self.current is None:return None
        rect=self.current.toRect()
        return PixelRect(rect.x(),rect.y(),rect.width(),rect.height()) if not rect.isEmpty() else None

    def stop(self,clear=False):
        self.timer.stop();self._started=None;self._origin=None;self._segment_phase=0.0
        if clear:self.current=self.target=None

    def set_target(self,rect,enabled=True):
        target=QRectF(rect.x,rect.y,rect.width,rect.height)
        if not enabled or self.current is None:
            self.stop();self.current=QRectF(target);self.target=target;self.changed.emit();return
        if target==self.target and (self.running or target==self.current):return
        now=self.clock()
        if self.running:
            phase=max(0.0,min(1.0,(now-self._started)/self.DURATION))
            if phase>=1:
                self.stop();self.current=QRectF(target);self.target=target;self.changed.emit();return
            # Retarget from the last delivered frame, preserving the original
            # deadline rather than silently adding another 120 milliseconds.
            self._origin=QRectF(self.current);self._segment_phase=phase
        elif target!=self.current:
            self._started=now;self._segment_phase=0.0;self._origin=QRectF(self.current)
            self.timer.start()
        self.target=target

    def advance(self):
        if not self.running:return
        phase=max(0.0,min(1.0,(self.clock()-self._started)/self.DURATION))
        progress=max(0.0,min(1.0,(phase-self._segment_phase)/(1-self._segment_phase)))
        eased=1-(1-progress)**2
        start,end=self._origin,self.target
        self.current=QRectF(start.x()+(end.x()-start.x())*eased,
            start.y()+(end.y()-start.y())*eased,
            start.width()+(end.width()-start.width())*eased,
            start.height()+(end.height()-start.height())*eased)
        if phase>=1:self.current=QRectF(end);self.stop()
        self.changed.emit()

    def freeze(self):
        """Freeze the last delivered frame, not a newer clock interpolation."""
        self.stop()
        return self.pixel_rect()
