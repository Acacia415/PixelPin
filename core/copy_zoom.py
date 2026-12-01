"""High-DPI copy reduction policy matching PixAbstractShot::copyImage."""

from PySide6.QtCore import QSize, QSizeF, Qt
from PySide6.QtGui import QImage

from core.geometry import PixelRect

VALID_ZOOM_OUT_ON_COPY = (0, 100, 150, 200, 250, 300)

ZOOM_OUT_ON_COPY_CHOICES = (
    ("不缩小", 0),
    ("缩小到 100%", 100),
    ("缩小到 150%", 150),
    ("缩小到 200%", 200),
    ("缩小到 250%", 250),
    ("缩小到 300%", 300),
)


def selection_center_point(rect: PixelRect) -> tuple[int, int]:
    """Return inclusive-endpoint midpoint truncated toward zero like C++ QRect."""
    cx = int((rect.x + rect.right - 1) / 2)
    cy = int((rect.y + rect.bottom - 1) / 2)
    return cx, cy


def resolve_selection_dpr(
    rect: PixelRect | None,
    mappings,
    fallback_dpr: float = 1.0,
) -> float:
    """Resolve the monitor devicePixelRatio at the selection center."""
    mapping_list = list(mappings or ())
    if rect is None or not mapping_list:
        return float(fallback_dpr) if fallback_dpr and fallback_dpr > 0 else 1.0

    center = selection_center_point(rect)
    for mapping in mapping_list:
        if mapping.physical.contains(center):
            return float(mapping.dpr) if mapping.dpr > 0 else 1.0

    best_overlap = 0
    best_mapping = None
    for mapping in mapping_list:
        overlap = rect.intersection(mapping.physical)
        area = overlap.width * overlap.height if overlap is not None else 0
        if area > best_overlap:
            best_overlap = area
            best_mapping = mapping
    if best_mapping is not None and best_mapping.dpr > 0:
        return float(best_mapping.dpr)

    def _distance_sq(mapping) -> int:
        mx, my = selection_center_point(mapping.physical)
        return (mx - center[0]) ** 2 + (my - center[1]) ** 2

    nearest = min(mapping_list, key=_distance_sq)
    return float(nearest.dpr) if nearest.dpr > 0 else 1.0


def scale_copied_image_for_hdpi(
    image: QImage,
    target_percent: int,
    screen_dpr: float,
) -> QImage:
    """Smoothly downscale copied screenshot only when screen_dpr exceeds target."""
    if image is None or image.isNull():
        return image
    if type(target_percent) is not int or target_percent <= 0:
        return image
    if screen_dpr <= 0:
        return image

    target_ratio = float(target_percent) / 100.0
    if float(screen_dpr) <= target_ratio:
        return image

    scale = target_ratio / float(screen_dpr)
    rounded = QSizeF(image.width() * scale, image.height() * scale).toSize()
    target_size = QSize(max(1, rounded.width()), max(1, rounded.height()))
    if target_size.width() == image.width() and target_size.height() == image.height():
        return image

    scaled = image.scaled(
        target_size,
        Qt.AspectRatioMode.KeepAspectRatio,
        Qt.TransformationMode.SmoothTransformation,
    )
    scaled.setDevicePixelRatio(image.devicePixelRatio())
    return scaled
