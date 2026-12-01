"""Independent logical geometry for the documented desktop More Tools panel."""
from dataclasses import dataclass
from PySide6.QtCore import QPoint,QRect,QSize


@dataclass(frozen=True)
class MorePanelLayout:
    size: QSize
    items: tuple
    adjust: QRect
    body: QRect
    divider_y: int | None


def more_panel_layout(count,adjust_width):
    if count < 0 or adjust_width < 0:
        raise ValueError('Panel count and footer width must be nonnegative')
    columns = min(4,max(1,count))
    rows = (count+3)//4
    grid_width = columns*31+(columns-1)*4
    grid_height = rows*31+(rows-1)*4 if rows else 0
    content_width = max(grid_width,adjust_width)
    size = QSize(content_width+24,grid_height+48+bool(count))
    items = tuple(QRect(12+(i%4)*35,12+(i//4)*35,31,31) for i in range(count))
    adjust = QRect(content_width+12-adjust_width,grid_height+(5 if count else 4),adjust_width,32)
    return MorePanelLayout(size,items,adjust,QRect(6,6,size.width()-12,size.height()-12),grid_height+12 if count else None)


def more_panel_position(anchor,size,area,avoid=None):
    """Center below the anchor; flip above the owner when required; bound to work area."""
    x = max(area.left(),anchor.x()-size.width()//2)
    x = min(x,area.right()-size.width()) if size.width() <= area.width() else area.left()
    y = anchor.y()-6
    body = QRect(x+6,y+6,size.width()-12,size.height()-12)
    if y+size.height() > area.bottom() or (avoid is not None and avoid.isValid() and body.intersects(avoid)):
        y = (avoid.top()-4 if avoid is not None and avoid.isValid() else anchor.y())+6-size.height()
    y = max(area.top(),y)
    y = min(y,area.bottom()-size.height()) if size.height() <= area.height() else area.top()
    return QPoint(x,y)
