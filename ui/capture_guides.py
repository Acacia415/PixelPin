"""Independent Qt painting for capture auxiliary lines."""
from PySide6.QtCore import Qt
from PySide6.QtGui import QColor, QPainter, QPainterPath, QPen

from core.capture_guides import build_guide_lines
from core.geometry import PixelRect


def _path_from_lines(lines: tuple[tuple[float, float, float, float], ...]) -> QPainterPath:
    path = QPainterPath()
    for x1, y1, x2, y2 in lines:
        path.moveTo(x1, y1)
        path.lineTo(x2, y2)
    return path


def paint_capture_guides(
    painter: QPainter,
    bounds: PixelRect,
    cursor: tuple[int, int],
    selection: PixelRect | None,
    auxiliary_items: int,
    border_width: float,
    color: QColor,
) -> None:
    guides = build_guide_lines(bounds, cursor, selection, auxiliary_items, border_width)
    if not guides.dashed_lines and not guides.mouse_lines:
        return
    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, False)
    painter.setBrush(Qt.BrushStyle.NoBrush)
    if guides.dashed_lines:
        dash_pen = QPen(QColor(color))
        dash_pen.setStyle(Qt.PenStyle.DashLine)
        dash_pen.setWidthF(guides.dash_width)
        painter.setPen(dash_pen)
        painter.drawPath(_path_from_lines(guides.dashed_lines))
    if guides.mouse_lines:
        mouse_pen = QPen(Qt.GlobalColor.white)
        mouse_pen.setStyle(Qt.PenStyle.SolidLine)
        mouse_pen.setWidth(1)
        painter.setPen(mouse_pen)
        painter.setCompositionMode(QPainter.CompositionMode.RasterOp_SourceAndNotDestination)
        painter.drawPath(_path_from_lines(guides.mouse_lines))
    painter.restore()
