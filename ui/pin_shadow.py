"""Independent pin entrance and outer shadow using public Qt drawing APIs.

Mechanism specification and outstanding parity limits: research/pin-state-colors.md.
The source bitmap never enters the effect or this cache.
"""
from __future__ import annotations

from functools import lru_cache
import math

from PySide6.QtCore import QEasingCurve, QRectF, Qt
from PySide6.QtGui import QColor, QImage, QPainter, QPainterPath, QPixmap
from PySide6.QtWidgets import QGraphicsBlurEffect, QGraphicsScene

SHADOW_MARGIN = 15
SHADOW_SPREAD = 2
SHADOW_ENTRANCE_FRAMES = 30
SHADOW_FRAME_INTERVAL_MS = 33
_QT_PUBLIC_BLUR_SCALE = 2.5
_ENTRANCE_CURVE = QEasingCurve(QEasingCurve.Type.OutBounce)


def state_shadow_color(*, active: bool, locked: bool, through: bool,
                       thumbnail: bool, theme: QColor, lock: str, penetration: str) -> QColor:
    if through:
        return QColor(penetration)
    if active:
        return QColor(lock) if locked else QColor(theme)
    return QColor(150, 150, 150) if thumbnail else QColor(100, 100, 100)


def entrance_shadow_color(target: QColor, enabled: bool, frame: int) -> QColor:
    if frame >= SHADOW_ENTRANCE_FRAMES:
        return QColor(target) if enabled else QColor(Qt.GlobalColor.transparent)
    progress = _ENTRANCE_CURVE.valueForProgress(max(0, frame) / SHADOW_ENTRANCE_FRAMES)
    channels = (target.red(), target.green(), target.blue(), 255 if enabled else 0)
    return QColor(*(int(255 + (channel - 255) * progress + 0.5) for channel in channels))


def pin_outline(rect: QRectF, radius: float) -> QPainterPath:
    path = QPainterPath()
    corner = _bounded_radius(rect.width(), rect.height(), radius)
    path.addRoundedRect(rect, corner, corner)
    return path


def _bounded_radius(width: float, height: float, radius: float) -> float:
    if not math.isfinite(radius):
        return 0.0
    return max(0.0, min(radius, width / 2, height / 2))


@lru_cache(maxsize=48)
def _shadow_tile(
    width: int, height: int, padding: int, spread: float, rgba: int,
    corner: float = 0.0, outer_x: float = 0.0, outer_y: float = 0.0,
) -> QImage:
    """Device-pixel mask -> public blur -> color -> transparent content hole."""
    result = QImage(width + 2 * padding, height + 2 * padding,
                    QImage.Format.Format_ARGB32_Premultiplied)
    result.fill(Qt.GlobalColor.transparent)
    color = QColor.fromRgba(rgba)
    if not color.alpha():
        return result
    inner = QRectF(padding, padding, width, height)
    outer = inner.adjusted(-spread, -spread, spread, spread)
    path = QPainterPath()
    path.addRoundedRect(outer, outer_x, outer_y)
    painter = QPainter(result)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.fillPath(path, QColor(0, 0, 0, color.alpha()))
    painter.end()

    # All graphics objects are temporary, created on the GUI thread. The cache
    # owns only detached images, never a scene/widget or source screenshot.
    scene = QGraphicsScene()
    item = scene.addPixmap(QPixmap.fromImage(result))
    effect = QGraphicsBlurEffect()
    effect.setBlurHints(QGraphicsBlurEffect.BlurHint.PerformanceHint)
    effect.setBlurRadius(padding / _QT_PUBLIC_BLUR_SCALE)
    item.setGraphicsEffect(effect)
    blurred = QImage(result.size(), result.format())
    blurred.fill(Qt.GlobalColor.transparent)
    painter = QPainter(blurred)
    scene.render(painter, QRectF(blurred.rect()), QRectF(result.rect()),
                 Qt.AspectRatioMode.IgnoreAspectRatio)
    painter.end()
    scene.clear()

    painter = QPainter(blurred)
    painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_SourceIn)
    painter.fillRect(blurred.rect(), color)
    painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_Clear)
    if corner:
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.fillPath(pin_outline(inner, corner), Qt.GlobalColor.transparent)
    else:
        painter.fillRect(inner, Qt.GlobalColor.transparent)
    painter.end()
    return blurred


def shadow_backdrop(
    width: int, height: int, dpr: float, color: QColor, *,
    enabled: bool = True, radius: float = 0.0,
) -> QPixmap:
    """A window-sized transparent backdrop, with only the outer shadow drawn."""
    dpr = max(1.0, float(dpr))
    pixel_width, pixel_height = max(1, round(width * dpr)), max(1, round(height * dpr))
    output = QPixmap(pixel_width, pixel_height)
    output.fill(Qt.GlobalColor.transparent)
    output.setDevicePixelRatio(dpr)
    if enabled and color.alpha():
        painter = QPainter(output)
        paint_outer_shadow(painter, width, height, dpr, color, radius=radius)
        painter.end()
    return output


def paint_outer_shadow(painter, width, height, dpr, color, *, radius=0.0):
    if not color.alpha():
        return
    pixel_width, pixel_height = round(width * dpr), round(height * dpr)
    padding = math.ceil(SHADOW_MARGIN * dpr)
    content_width, content_height = pixel_width - 2 * padding, pixel_height - 2 * padding
    if content_width <= 0 or content_height <= 0:
        return
    corner = _bounded_radius(content_width, content_height, radius * dpr)
    spread = SHADOW_SPREAD * dpr
    outer_x = corner * (1 + 2 * spread / content_width)
    outer_y = corner * (1 + 2 * spread / content_height)
    base = 2 * math.ceil(max(padding, outer_x, outer_y)) + 1
    tile = _shadow_tile(
        min(base, content_width), min(base, content_height), padding, spread,
        color.rgba(), corner, outer_x, outer_y,
    )
    painter.save()
    painter.scale(1 / dpr, 1 / dpr)
    painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_Source)
    source_x, source_y = _cuts(tile.width()), _cuts(tile.height())
    target_x = (0, source_x[1], pixel_width - (tile.width() - source_x[2]), pixel_width)
    target_y = (0, source_y[1], pixel_height - (tile.height() - source_y[2]), pixel_height)
    for row in range(3):
        for col in range(3):
            if row == col == 1:
                continue
            target = QRectF(
                target_x[col], target_y[row],
                target_x[col + 1] - target_x[col], target_y[row + 1] - target_y[row],
            )
            source = QRectF(
                source_x[col], source_y[row],
                source_x[col + 1] - source_x[col], source_y[row + 1] - source_y[row],
            )
            if target.width() > 0 and target.height() > 0:
                painter.drawImage(target, tile, source)
    painter.restore()


def _cuts(length: int) -> tuple[int, int, int, int]:
    middle = length // 2
    return 0, middle, middle + 1, length
