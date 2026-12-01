"""Clean-room policy and geometry helpers for `Pin/ActionOnReplace` (`0x14062c31c`).

Grounded in `docs/research/pin-replace-action-settings.md`:
- `0x14002a280` / `0x14007339e`: default `1` (`Close source pin`)
- `0x1400c66d0`: creates replacement pin from `QMimeData`, centers it on source pin,
  and applies `0: No Action`, `1: Close source pin`, or `2: Destroy source pin`.
"""

from __future__ import annotations

from enum import IntEnum

from PySide6.QtCore import QPoint, QSize
from PySide6.QtGui import QImage

from core.pin_supported_types import PinSupportedType, resolve_pin_mime_data


class ReplacePinAction(IntEnum):
    NO_ACTION = 0
    CLOSE_SOURCE_PIN = 1
    DESTROY_SOURCE_PIN = 2


REPLACE_PIN_ACTION_CHOICES = (
    ("无动作", int(ReplacePinAction.NO_ACTION)),
    ("关闭源贴图", int(ReplacePinAction.CLOSE_SOURCE_PIN)),
    ("销毁源贴图", int(ReplacePinAction.DESTROY_SOURCE_PIN)),
)


def extract_replaceable_image(mime_data, supported_mask: int = int(PinSupportedType.ALL)) -> QImage | None:
    """Extract a non-null `QImage` from `QMimeData` honoring `PinSupportedType` (`0x1400c671d` -> `0x1400cba10`)."""
    resolved = resolve_pin_mime_data(mime_data, supported_mask)
    return resolved.image if resolved is not None else None


def compute_aligned_pin_pos(source_center: QPoint, new_window_size: QSize) -> QPoint:
    """Compute top-left window position so `new_window_size` is centered at `source_center` (`0x1400d9950`)."""
    return QPoint(
        int(source_center.x() - new_window_size.width() // 2),
        int(source_center.y() - new_window_size.height() // 2),
    )
