"""Clean-room rounded-polygon selection path builder (`0x140367580`) and alpha clipper (`0x14014cd20`)."""
from __future__ import annotations

import math
from typing import Sequence

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QImage, QPainter, QPainterPath

from core.geometry import PixelRect

MIN_POLYGON_CORNER_RADIUS = 0
MAX_POLYGON_CORNER_RADIUS = 10
DEFAULT_POLYGON_CORNER_RADIUS = 5
CLOSE_FIRST_VERTEX_RADIUS_PX = 10.0


def deduplicate_polygon_vertices(
    points: Sequence[tuple[int, int] | tuple[float, float]],
    *,
    preview_point: tuple[int, int] | tuple[float, float] | None = None,
) -> list[tuple[float, float]]:
    """Filter consecutive duplicate vertices and optionally append non-duplicate hover tail (`0x140367580`)."""
    out: list[tuple[float, float]] = []
    for raw in points:
        pt = (float(raw[0]), float(raw[1]))
        if not out or math.hypot(pt[0] - out[-1][0], pt[1] - out[-1][1]) > 1e-6:
            out.append(pt)
    if preview_point is not None:
        tail = (float(preview_point[0]), float(preview_point[1]))
        if not out or math.hypot(tail[0] - out[-1][0], tail[1] - out[-1][1]) > 1e-6:
            out.append(tail)
    if len(out) >= 3 and math.hypot(out[-1][0] - out[0][0], out[-1][1] - out[0][1]) <= 1e-6:
        out.pop()
    return out


def build_rounded_polygon_path(
    points: Sequence[tuple[int, int] | tuple[float, float]],
    corner_radius: float = DEFAULT_POLYGON_CORNER_RADIUS,
    *,
    closed: bool = True,
    preview_point: tuple[int, int] | tuple[float, float] | None = None,
) -> QPainterPath:
    """Build polygon `QPainterPath` with clamped tangent quadratic-Bezier corner rounding (`0x140367580`)."""
    verts = deduplicate_polygon_vertices(points, preview_point=preview_point)
    path = QPainterPath()
    n = len(verts)
    if n == 0:
        return path

    radius = max(0.0, float(corner_radius))
    if n < 3 or not closed or radius <= 0.0:
        path.moveTo(QPointF(verts[0][0], verts[0][1]))
        for vx, vy in verts[1:]:
            path.lineTo(QPointF(vx, vy))
        if closed and n >= 2:
            path.closeSubpath()
        path.setFillRule(Qt.FillRule.WindingFill)
        return path

    triplets: list[tuple[QPointF, QPointF, QPointF]] = []
    for i in range(n):
        px, py = verts[i]
        prev_x, prev_y = verts[(i - 1 + n) % n]
        next_x, next_y = verts[(i + 1) % n]
        len_prev = math.hypot(prev_x - px, prev_y - py)
        len_next = math.hypot(next_x - px, next_y - py)
        if len_prev <= 0.0 or len_next <= 0.0:
            pt = QPointF(px, py)
            triplets.append((pt, pt, pt))
            continue

        u1x = (prev_x - px) / len_prev
        u1y = (prev_y - py) / len_prev
        u2x = (next_x - px) / len_next
        u2y = (next_y - py) / len_next
        dot = max(-1.0, min(1.0, u1x * u2x + u1y * u2y))
        theta = math.acos(dot)
        tan_half = math.tan(theta * 0.5)
        if abs(tan_half) > 1e-12:
            offset = min(radius / tan_half, 0.5 * min(len_prev, len_next))
            entry = QPointF(px + offset * u1x, py + offset * u1y)
            ctrl = QPointF(px, py)
            leave = QPointF(px + offset * u2x, py + offset * u2y)
        else:
            pt = QPointF(px, py)
            entry, ctrl, leave = pt, pt, pt
        triplets.append((entry, ctrl, leave))

    first_entry, first_ctrl, first_leave = triplets[0]
    path.moveTo(first_entry)
    path.quadTo(first_ctrl, first_leave)
    for entry, ctrl, leave in triplets[1:]:
        path.lineTo(entry)
        path.quadTo(ctrl, leave)
    path.closeSubpath()
    path.setFillRule(Qt.FillRule.WindingFill)
    return path


def finalize_polygon_selection(
    points: Sequence[tuple[int, int] | tuple[float, float]],
    bounds: PixelRect,
    corner_radius: float = DEFAULT_POLYGON_CORNER_RADIUS,
) -> tuple[PixelRect, QPainterPath] | None:
    """Compute bounded `PixelRect` and selection-local `QPainterPath` (`0x14014f030` -> `0x14014cd20`)."""
    verts = deduplicate_polygon_vertices(points)
    if len(verts) < 3:
        return None
    world_path = build_rounded_polygon_path(verts, corner_radius=corner_radius, closed=True)
    if world_path.isEmpty():
        return None
    bbox: QRectF = world_path.boundingRect()
    x0 = math.floor(bbox.left())
    y0 = math.floor(bbox.top())
    x1 = math.ceil(bbox.right())
    y1 = math.ceil(bbox.bottom())
    raw_rect = PixelRect(x0, y0, max(1, x1 - x0), max(1, y1 - y0))
    clipped = raw_rect.intersection(bounds)
    if clipped is None or clipped.width < 2 or clipped.height < 2:
        return None
    local_path = world_path.translated(-float(clipped.x), -float(clipped.y))
    local_path.setFillRule(Qt.FillRule.WindingFill)
    return clipped, local_path


def world_polygon_path_from_local(selection: PixelRect, local_path: QPainterPath) -> QPainterPath:
    """Translate selection-local polygon path back to desktop physical coordinates."""
    moved = local_path.translated(float(selection.x), float(selection.y))
    moved.setFillRule(Qt.FillRule.WindingFill)
    return moved


def clip_image_to_local_path(image: QImage, local_path: QPainterPath | None) -> QImage:
    """Mask `image` outside `local_path` to transparent `ARGB32 (0, 0, 0, 0)`."""
    if local_path is None or local_path.isEmpty() or image.isNull():
        return image
    out = QImage(image.width(), image.height(), QImage.Format.Format_ARGB32)
    out.fill(Qt.GlobalColor.transparent)
    painter = QPainter(out)
    try:
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setClipPath(local_path)
        painter.drawImage(0, 0, image)
    finally:
        painter.end()
    return out
