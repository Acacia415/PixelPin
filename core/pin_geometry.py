"""Pure geometry helpers for desktop pin placement, frame resize, thumbnails, and recovery bar."""
from __future__ import annotations

from enum import IntEnum

from PySide6.QtCore import QPoint, QPointF, QRect, QRectF, QSize


class PinScaleMode(IntEnum):
    DISABLE = 0
    BASE_ON_MOUSE = 1
    BASE_ON_CENTER = 2
    BASE_ON_TOP_LEFT = 3
    BASE_ON_TOP_RIGHT = 4
    BASE_ON_BOTTOM_LEFT = 5
    BASE_ON_BOTTOM_RIGHT = 6


PIN_SCALE_MODE_CHOICES = (
    ("禁用", int(PinScaleMode.DISABLE)),
    ("以鼠标位置为中心", int(PinScaleMode.BASE_ON_MOUSE)),
    ("以窗口中心为中心", int(PinScaleMode.BASE_ON_CENTER)),
    ("以左上角为中心", int(PinScaleMode.BASE_ON_TOP_LEFT)),
    ("以右上角为中心", int(PinScaleMode.BASE_ON_TOP_RIGHT)),
    ("以左下角为中心", int(PinScaleMode.BASE_ON_BOTTOM_LEFT)),
    ("以右下角为中心", int(PinScaleMode.BASE_ON_BOTTOM_RIGHT)),
)


class ThumbnailZoomMode(IntEnum):
    SCALE_THUMBNAIL_AND_CONTENT = 0
    SCALE_CONTENT_ONLY = 1


THUMBNAIL_ZOOM_MODE_CHOICES = (
    ("同时缩放缩略图和内容", int(ThumbnailZoomMode.SCALE_THUMBNAIL_AND_CONTENT)),
    ("仅缩放内容", int(ThumbnailZoomMode.SCALE_CONTENT_ONLY)),
)


def resolve_pin_scale_anchor(
    mode: int,
    content_rect: QRectF,
    mouse_local: QPointF | None = None,
) -> QPointF | None:
    """Resolve local zoom anchor point for PinScaleMode (0x1400dde70); None when disabled."""
    if mode == PinScaleMode.DISABLE:
        return None
    if mode == PinScaleMode.BASE_ON_MOUSE:
        if mouse_local is None:
            return content_rect.center()
        return QPointF(
            max(content_rect.left(), min(float(mouse_local.x()), content_rect.right())),
            max(content_rect.top(), min(float(mouse_local.y()), content_rect.bottom())),
        )
    if mode == PinScaleMode.BASE_ON_CENTER:
        return content_rect.center()
    if mode == PinScaleMode.BASE_ON_TOP_LEFT:
        return content_rect.topLeft()
    if mode == PinScaleMode.BASE_ON_TOP_RIGHT:
        return content_rect.topRight()
    if mode == PinScaleMode.BASE_ON_BOTTOM_LEFT:
        return content_rect.bottomLeft()
    if mode == PinScaleMode.BASE_ON_BOTTOM_RIGHT:
        return content_rect.bottomRight()
    return content_rect.topLeft()

HANDLE_CURSORS = ("nw", "n", "ne", "e", "se", "s", "sw", "w")
DEFAULT_THUMBNAIL_SIZE = 60
MIN_VISIBLE_PIXELS = 33
PENETRATION_DEFAULT_OPACITY = 0.50


def fit_scale_for_screen(image_size: QSize, dpr: float, screen_rect: QRect, ratio: float = 0.8) -> float:
    """Return 1.0 unless the logical image size exceeds `screen_rect * ratio` (0x1400d72f0)."""
    dpr = max(0.1, float(dpr))
    logical_w = max(1.0, image_size.width() / dpr)
    logical_h = max(1.0, image_size.height() / dpr)
    limit_w = max(1.0, screen_rect.width() * ratio)
    limit_h = max(1.0, screen_rect.height() * ratio)
    if logical_w <= limit_w and logical_h <= limit_h:
        return 1.0
    return min(limit_w / logical_w, limit_h / logical_h)


def clamp_rect_to_screen(window_size: QSize, center: QPoint, screen_rect: QRect) -> QPoint:
    """Center `window_size` around `center` and clamp within `screen_rect`."""
    x = center.x() - window_size.width() // 2
    y = center.y() - window_size.height() // 2
    max_x = screen_rect.left() + max(0, screen_rect.width() - window_size.width())
    max_y = screen_rect.top() + max(0, screen_rect.height() - window_size.height())
    return QPoint(max(screen_rect.left(), min(x, max_x)),
                  max(screen_rect.top(), min(y, max_y)))


def ensure_pin_visible(
    content_global_rect: QRect,
    screen_rect: QRect,
    min_visible: int = MIN_VISIBLE_PIXELS,
) -> tuple[bool, QPoint]:
    """Check >=33px visibility (MakeSureDisplayed, 0x1400d7e90); return (ok, fallback_center)."""
    inter = content_global_rect.intersected(screen_rect)
    needed_w = min(min_visible, content_global_rect.width())
    needed_h = min(min_visible, content_global_rect.height())
    if not inter.isEmpty() and inter.width() >= needed_w and inter.height() >= needed_h:
        return True, content_global_rect.center()
    return False, screen_rect.center()


def hit_test_pin_frame(
    local_pos: QPointF,
    width: int,
    height: int,
    margin: int = 14,
    inner_grip: int = 4,
    corner_span: int = 10,
) -> str | None:
    """Hit-test the outer shadow/border band into 8 resize handles or None (interior move)."""
    x, y = float(local_pos.x()), float(local_pos.y())
    if x < 0 or y < 0 or x > width or y > height:
        return None
    content_w = max(1, width - margin * 2)
    content_h = max(1, height - margin * 2)
    in_x = min(inner_grip, max(0, (content_w - 14) // 2))
    in_y = min(inner_grip, max(0, (content_h - 14) // 2))

    left_band = x <= margin + in_x
    right_band = x >= width - margin - in_x
    top_band = y <= margin + in_y
    bottom_band = y >= height - margin - in_y
    if not (left_band or right_band or top_band or bottom_band):
        return None

    near_left = x <= margin + corner_span
    near_right = x >= width - margin - corner_span
    near_top = y <= margin + corner_span
    near_bottom = y >= height - margin - corner_span

    if (left_band and near_top) or (top_band and near_left):
        return "nw"
    if (right_band and near_top) or (top_band and near_right):
        return "ne"
    if (left_band and near_bottom) or (bottom_band and near_left):
        return "sw"
    if (right_band and near_bottom) or (bottom_band and near_right):
        return "se"
    if left_band:
        return "w"
    if right_band:
        return "e"
    if top_band:
        return "n"
    return "s"


def resize_pin_zoom(
    start_content_global: QRectF,
    handle: str,
    delta: QPointF,
    image_size: QSize,
    dpr: float,
    zoom_bounds: tuple[float, float],
    margin: int = 14,
) -> tuple[float, QPoint]:
    """Compute proportional `(new_zoom, new_window_pos)` keeping opposite edge/corner fixed."""
    dpr = max(0.1, float(dpr))
    base_w = max(1.0, image_size.width() / dpr)
    base_h = max(1.0, image_size.height() / dpr)
    dx, dy = float(delta.x()), float(delta.y())
    sw, sh = start_content_global.width(), start_content_global.height()

    if handle == "e":
        raw_zoom = (sw + dx) / base_w
    elif handle == "w":
        raw_zoom = (sw - dx) / base_w
    elif handle == "s":
        raw_zoom = (sh + dy) / base_h
    elif handle == "n":
        raw_zoom = (sh - dy) / base_h
    else:
        target_w = sw + (dx if "e" in handle else -dx)
        target_h = sh + (dy if "s" in handle else -dy)
        raw_zoom = 0.5 * (target_w / base_w + target_h / base_h)

    min_z, max_z = zoom_bounds
    zoom = max(min_z, min(max_z, raw_zoom))
    new_w = max(1, round(image_size.width() * zoom / dpr))
    new_h = max(1, round(image_size.height() * zoom / dpr))

    if "w" in handle:
        left = start_content_global.right() - new_w
    elif "e" in handle:
        left = start_content_global.left()
    else:
        left = start_content_global.center().x() - new_w / 2.0

    if "n" in handle:
        top = start_content_global.bottom() - new_h
    elif "s" in handle:
        top = start_content_global.top()
    else:
        top = start_content_global.center().y() - new_h / 2.0

    return zoom, QPoint(round(left) - margin, round(top) - margin)


def compute_thumbnail_crop(
    image_size: QSize,
    dpr: float,
    current_zoom: float,
    content_global: QRectF,
    anchor_global: QPointF | None,
    thumb_logical: int = DEFAULT_THUMBNAIL_SIZE,
    margin: int = 14,
) -> tuple[float, QRectF, QSize, QPoint]:
    """Compute `(thumb_zoom, source_crop_rect, thumb_content_size, window_pos)` (0x1400d6730)."""
    dpr = max(0.1, float(dpr))
    img_w = max(1.0, float(image_size.width()))
    img_h = max(1.0, float(image_size.height()))

    if anchor_global is None:
        anchor = content_global.center()
    else:
        anchor = QPointF(
            max(content_global.left(), min(float(anchor_global.x()), content_global.right())),
            max(content_global.top(), min(float(anchor_global.y()), content_global.bottom())),
        )

    rx = (anchor.x() - content_global.left()) / max(1.0, content_global.width())
    ry = (anchor.y() - content_global.top()) / max(1.0, content_global.height())
    sx = rx * img_w
    sy = ry * img_h

    min_zoom_for_thumb = thumb_logical * dpr / max(1.0, min(img_w, img_h))
    thumb_zoom = max(float(current_zoom), min_zoom_for_thumb)

    crop_w = min(img_w, thumb_logical * dpr / thumb_zoom)
    crop_h = min(img_h, thumb_logical * dpr / thumb_zoom)
    crop_x = max(0.0, min(sx - crop_w * 0.5, img_w - crop_w))
    crop_y = max(0.0, min(sy - crop_h * 0.5, img_h - crop_h))

    content_size = QSize(thumb_logical, thumb_logical)
    win_pos = QPoint(
        round(anchor.x() - thumb_logical * 0.5) - margin,
        round(anchor.y() - thumb_logical * 0.5) - margin,
    )
    return thumb_zoom, QRectF(crop_x, crop_y, crop_w, crop_h), content_size, win_pos


def scale_thumbnail_geometry(
    *,
    mode: int,
    target_zoom: float,
    zoom_bounds: tuple[float, float],
    image_size: QSize,
    dpr: float,
    current_crop: QRectF,
    current_thumb_size: QSize,
    current_window_pos: QPoint,
    anchor_local: QPointF | None = None,
    margin: int = 14,
) -> tuple[float, QRectF, QSize, QPoint]:
    """Compute `(new_zoom, new_crop, new_thumb_size, new_window_pos)` in thumbnail mode.

    - `mode == 0` (`SCALE_THUMBNAIL_AND_CONTENT`, `0x1400dde70`): keeps `current_crop`
      fixed in source-image coordinates and scales `current_thumb_size` around `anchor_local`.
    - `mode == 1` (`SCALE_CONTENT_ONLY`, `0x1400d6320`): keeps `current_thumb_size` and
      `current_window_pos` fixed and adjusts `current_crop` around `anchor_local`, clamped
      within `[0, image_size]`.
    """
    dpr = max(0.1, float(dpr))
    img_w = max(1.0, float(image_size.width()))
    img_h = max(1.0, float(image_size.height()))
    min_z, max_z = zoom_bounds
    old_w = max(1, int(current_thumb_size.width()))
    old_h = max(1, int(current_thumb_size.height()))

    anchor = (
        QPointF(anchor_local)
        if anchor_local is not None
        else QPointF(margin + old_w * 0.5, margin + old_h * 0.5)
    )
    rx = max(0.0, min(1.0, (anchor.x() - margin) / max(1.0, float(old_w))))
    ry = max(0.0, min(1.0, (anchor.y() - margin) / max(1.0, float(old_h))))

    if int(mode) == ThumbnailZoomMode.SCALE_CONTENT_ONLY:
        min_content_zoom = max(min_z, old_w * dpr / img_w, old_h * dpr / img_h)
        new_zoom = max(min_content_zoom, min(max_z, float(target_zoom)))
        crop_w = min(img_w, old_w * dpr / new_zoom)
        crop_h = min(img_h, old_h * dpr / new_zoom)
        src_x = current_crop.x() + rx * current_crop.width()
        src_y = current_crop.y() + ry * current_crop.height()
        cx = max(0.0, min(src_x - rx * crop_w, img_w - crop_w))
        cy = max(0.0, min(src_y - ry * crop_h, img_h - crop_h))
        return (
            new_zoom,
            QRectF(cx, cy, crop_w, crop_h),
            QSize(old_w, old_h),
            QPoint(current_window_pos),
        )

    new_zoom = max(min_z, min(max_z, float(target_zoom)))
    crop_w = max(1.0, float(current_crop.width()))
    crop_h = max(1.0, float(current_crop.height()))
    new_w = max(1, round(crop_w * new_zoom / dpr))
    new_h = max(1, round(crop_h * new_zoom / dpr))
    old_global_anchor = QPointF(current_window_pos) + anchor
    new_pos = (
        old_global_anchor - QPointF(margin + rx * new_w, margin + ry * new_h)
    ).toPoint()
    return new_zoom, QRectF(current_crop), QSize(new_w, new_h), new_pos


def restore_from_thumbnail_pos(
    image_size: QSize,
    dpr: float,
    restored_zoom: float,
    thumb_content_global: QRectF,
    source_crop: QRectF,
    margin: int = 14,
) -> QPoint:
    """Compute window top-left when expanding out of thumbnail mode around current center."""
    dpr = max(0.1, float(dpr))
    full_w = max(1, round(image_size.width() * restored_zoom / dpr))
    full_h = max(1, round(image_size.height() * restored_zoom / dpr))
    rx = source_crop.center().x() / max(1.0, float(image_size.width()))
    ry = source_crop.center().y() / max(1.0, float(image_size.height()))
    thumb_center = thumb_content_global.center()
    left = thumb_center.x() - rx * full_w
    top = thumb_center.y() - ry * full_h
    return QPoint(round(left) - margin, round(top) - margin)


def place_penetration_bar(
    pin_content_global: QRect,
    bar_size: QSize,
    screen_rect: QRect,
    gap: int = 4,
) -> QPoint:
    """Place MousePenetration recovery bar above pin top-left, falling back below (0x14009f900)."""
    bar_w, bar_h = bar_size.width(), bar_size.height()
    x = pin_content_global.left()
    y = pin_content_global.top() - bar_h - gap
    if y < screen_rect.top():
        below_y = pin_content_global.y() + pin_content_global.height() + gap
        screen_bottom = screen_rect.y() + screen_rect.height()
        y = below_y if below_y + bar_h <= screen_bottom else screen_rect.top()
    max_x = screen_rect.left() + max(0, screen_rect.width() - bar_w)
    max_y = screen_rect.top() + max(0, screen_rect.height() - bar_h)
    return QPoint(max(screen_rect.left(), min(x, max_x)),
                  max(screen_rect.top(), min(y, max_y)))
