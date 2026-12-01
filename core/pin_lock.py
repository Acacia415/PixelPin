"""Pin window lock permission bitmask and lock tip helpers."""

from enum import IntFlag
import math


class PinLockType(IntFlag):
    DISABLE_MOVE = 1
    DISABLE_CLOSE_BY_CLICK = 2
    DISABLE_CLOSE_BY_KEY = 4
    DISABLE_ACCEPT_DRAG = 8


ALL_PIN_LOCK_MASK = int(
    PinLockType.DISABLE_MOVE
    | PinLockType.DISABLE_CLOSE_BY_CLICK
    | PinLockType.DISABLE_CLOSE_BY_KEY
    | PinLockType.DISABLE_ACCEPT_DRAG
)

LOCK_DRAG_TIP_DISTANCE = 48.0

PIN_LOCK_TYPE_CHOICES = (
    ("禁止移动", int(PinLockType.DISABLE_MOVE)),
    ("禁止点击关闭", int(PinLockType.DISABLE_CLOSE_BY_CLICK)),
    ("禁止按键关闭", int(PinLockType.DISABLE_CLOSE_BY_KEY)),
    ("禁止接收拖放", int(PinLockType.DISABLE_ACCEPT_DRAG)),
)

LOCKED_TIP_TEXT = "已锁定，右键点击解锁"
UNLOCKED_TIP_TEXT = "已解锁"


def is_pin_lock_prohibited(locked: bool, lock_type_mask: int, flag: int) -> bool:
    """Return True when the pin is locked and the given operation flag is prohibited."""
    if not locked:
        return False
    if type(lock_type_mask) is not int:
        return False
    return (lock_type_mask & int(flag)) != 0


def lock_tip_message(locked: bool, show_lock_tips: bool) -> str | None:
    """Return the localized lock tip toast message when lock tips are enabled."""
    if not show_lock_tips:
        return None
    return LOCKED_TIP_TEXT if locked else UNLOCKED_TIP_TEXT


def drag_exceeds_lock_tip_threshold(
    start_x: float,
    start_y: float,
    current_x: float,
    current_y: float,
) -> bool:
    """Match 0x1400d9780: QLineF::length(start, current) > 48.0."""
    return math.hypot(current_x - start_x, current_y - start_y) > LOCK_DRAG_TIP_DISTANCE
