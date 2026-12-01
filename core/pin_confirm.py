"""Pin window close/destroy secondary confirmation bitmask helpers."""

from enum import IntFlag


class PinConfirmationFlag(IntFlag):
    CLOSE_BY_KEY = 1
    DESTROY_BY_KEY = 2
    CLOSE_BY_MOUSE = 4
    DESTROY_BY_MOUSE = 8


ALL_PIN_CONFIRMATION_MASK = int(
    PinConfirmationFlag.CLOSE_BY_KEY
    | PinConfirmationFlag.DESTROY_BY_KEY
    | PinConfirmationFlag.CLOSE_BY_MOUSE
    | PinConfirmationFlag.DESTROY_BY_MOUSE
)

PIN_CONFIRM_COOLDOWN_SECONDS = 0.2

PIN_CONFIRMATION_CHOICES = (
    ("按键关闭贴图", int(PinConfirmationFlag.CLOSE_BY_KEY)),
    ("按键销毁贴图", int(PinConfirmationFlag.DESTROY_BY_KEY)),
    ("鼠标关闭贴图", int(PinConfirmationFlag.CLOSE_BY_MOUSE)),
    ("鼠标销毁贴图", int(PinConfirmationFlag.DESTROY_BY_MOUSE)),
)

CLOSE_CONFIRM_MESSAGE = "确定要关闭贴图吗？"
DESTROY_CONFIRM_MESSAGE = "确定要销毁贴图吗？"


def required_pin_confirmation_flag(*, destroy: bool, source: str) -> int:
    """Return the bitmask flag required for the given close/destroy trigger source."""
    if source == "key":
        return int(
            PinConfirmationFlag.DESTROY_BY_KEY
            if destroy
            else PinConfirmationFlag.CLOSE_BY_KEY
        )
    if source == "click":
        return int(
            PinConfirmationFlag.DESTROY_BY_MOUSE
            if destroy
            else PinConfirmationFlag.CLOSE_BY_MOUSE
        )
    return 0


def should_prompt_pin_confirmation(configured_mask: int, required_flag: int) -> bool:
    """Return True when required_flag is active in configured_mask."""
    if type(configured_mask) is not int or required_flag <= 0:
        return False
    return (configured_mask & int(required_flag)) != 0


def clear_confirmation_flag(configured_mask: int, flag_to_clear: int) -> int:
    """Clear only the specified confirmation flag (~flag & mask) like 0x1401f5020."""
    return (int(configured_mask) & ~int(flag_to_clear)) & ALL_PIN_CONFIRMATION_MASK
