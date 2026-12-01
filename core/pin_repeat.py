"""Repeat-pin detection digest and window attention-shake keyframes (0x1400cba10 / 0x1400beab0)."""

from enum import IntEnum
import hashlib
import struct

from PySide6.QtGui import QImage


class RepeatPinAction(IntEnum):
    NO_ACTION = 0
    SHAKE_WINDOW = 1
    RESTORE_LAST_CLOSED = 2
    REPEAT_PIN = 3


REPEAT_PIN_ACTION_CHOICES = (
    ("无动作", int(RepeatPinAction.NO_ACTION)),
    ("抖动贴图窗口", int(RepeatPinAction.SHAKE_WINDOW)),
    ("恢复上一个关闭的贴图", int(RepeatPinAction.RESTORE_LAST_CLOSED)),
    ("重复贴图", int(RepeatPinAction.REPEAT_PIN)),
)

REPEAT_SHAKE_DURATION_MS = 200
REPEAT_SHAKE_LOOPS = 2

REPEAT_SHAKE_KEYFRAMES: tuple[tuple[float, int, int], ...] = (
    (0.00, 0, 0),
    (0.09, 2, -2),
    (0.18, 4, -4),
    (0.27, 2, -6),
    (0.36, 0, -8),
    (0.45, -2, -10),
    (0.54, -4, -8),
    (0.63, -6, -6),
    (0.72, -8, -4),
    (0.81, -6, -2),
    (0.90, -4, 0),
    (0.99, -2, 2),
)


def compute_pin_image_digest(image: QImage | None) -> bytes:
    """Compute a deterministic SHA-256 digest over canonical RGBA8888 pixels."""
    if image is None or image.isNull():
        return b""
    rgba = (
        image
        if image.format() == QImage.Format.Format_RGBA8888
        else image.convertToFormat(QImage.Format.Format_RGBA8888)
    )
    hasher = hashlib.sha256()
    hasher.update(struct.pack("<II", rgba.width(), rgba.height()))
    hasher.update(rgba.constBits())
    return hasher.digest()
