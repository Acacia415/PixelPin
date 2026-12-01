"""Independent UI detection modes and element detection padding geometry."""
from enum import IntEnum

from core.geometry import PixelRect


class UIDetectionMode(IntEnum):
    NONE = 0
    WINDOW_ONLY = 1
    ELEMENTS = 2


DEFAULT_UI_DETECTION = int(UIDetectionMode.ELEMENTS)
DEFAULT_DETECTION_PADDING = 0
MIN_DETECTION_PADDING = -50
MAX_DETECTION_PADDING = 999


def apply_detection_padding(
    rect: PixelRect,
    padding: int,
    clip_bounds: PixelRect | None = None,
) -> PixelRect | None:
    """Apply positive expansion, boundary clipping, and centered negative shrinking."""
    cur = rect
    if padding > 0:
        cur = PixelRect(
            cur.x - padding,
            cur.y - padding,
            cur.width + 2 * padding,
            cur.height + 2 * padding,
        )
    if clip_bounds is not None:
        cur = cur.intersection(clip_bounds)
        if cur is None:
            return None
    if padding < 0:
        cx = int((cur.x + cur.x + cur.width - 1) / 2)
        cy = int((cur.y + cur.y + cur.height - 1) / 2)
        width = max(1, cur.width + 2 * padding)
        height = max(1, cur.height + 2 * padding)
        nx = cx - (width - 1) // 2
        ny = cy - (height - 1) // 2
        cur = PixelRect(nx, ny, width, height)
    return cur
