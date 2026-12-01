"""32-bit bitmask encoding, conflict normalization and Qt event mapping for Pin mouse actions."""
from __future__ import annotations

from enum import IntEnum
from PySide6.QtCore import Qt


class MouseActionKind(IntEnum):
    """Action trigger category matching `PdConf::ConfWidgetMouseAction` `param_3` (`0x18000dde0`)."""

    WHEEL = 0
    CLICK = 1
    DRAG = 2


MOD_SHIFT = 0x02000000
MOD_CTRL = 0x04000000
MOD_ALT = 0x08000000
MOD_WIN = 0x10000000
VALID_MODIFIER_MASK = MOD_SHIFT | MOD_CTRL | MOD_ALT | MOD_WIN

MOUSE_MODIFIER_CHOICES: tuple[tuple[str, int], ...] = (
    ("Shift", MOD_SHIFT),
    ("Ctrl", MOD_CTRL),
    ("Alt", MOD_ALT),
    ("Win", MOD_WIN),
)

TRIGGER_NONE = 0x0
TRIGGER_LEFT_CLICK = 0x1
TRIGGER_LEFT_DOUBLE_CLICK = 0x2
TRIGGER_RIGHT_CLICK = 0x4
TRIGGER_RIGHT_DOUBLE_CLICK = 0x8
TRIGGER_MIDDLE_CLICK = 0x10
TRIGGER_MIDDLE_DOUBLE_CLICK = 0x20
TRIGGER_WHEEL = 0x40
TRIGGER_LEFT_DRAG = 0x80
TRIGGER_RIGHT_DRAG = 0x100
TRIGGER_MIDDLE_DRAG = 0x200
TRIGGER_X1_CLICK = 0x400
TRIGGER_X1_DOUBLE_CLICK = 0x800
TRIGGER_X1_DRAG = 0x1000
TRIGGER_X2_CLICK = 0x2000
TRIGGER_X2_DOUBLE_CLICK = 0x4000
TRIGGER_X2_DRAG = 0x8000

WHEEL_TRIGGER_CHOICES: tuple[tuple[str, int], ...] = (
    ("无", TRIGGER_NONE),
    ("滚轮", TRIGGER_WHEEL),
)

CLICK_TRIGGER_CHOICES: tuple[tuple[str, int], ...] = (
    ("无", TRIGGER_NONE),
    ("左键单击", TRIGGER_LEFT_CLICK),
    ("左键双击", TRIGGER_LEFT_DOUBLE_CLICK),
    ("右键单击", TRIGGER_RIGHT_CLICK),
    ("右键双击", TRIGGER_RIGHT_DOUBLE_CLICK),
    ("中键单击", TRIGGER_MIDDLE_CLICK),
    ("中键双击", TRIGGER_MIDDLE_DOUBLE_CLICK),
    ("侧键后退单击", TRIGGER_X1_CLICK),
    ("侧键后退双击", TRIGGER_X1_DOUBLE_CLICK),
    ("侧键前进单击", TRIGGER_X2_CLICK),
    ("侧键前进双击", TRIGGER_X2_DOUBLE_CLICK),
)

DRAG_TRIGGER_CHOICES: tuple[tuple[str, int], ...] = (
    ("无", TRIGGER_NONE),
    ("左键拖拽", TRIGGER_LEFT_DRAG),
    ("右键拖拽", TRIGGER_RIGHT_DRAG),
    ("中键拖拽", TRIGGER_MIDDLE_DRAG),
    ("侧键后退拖拽", TRIGGER_X1_DRAG),
    ("侧键前进拖拽", TRIGGER_X2_DRAG),
)

TRIGGER_CHOICES_BY_KIND: dict[MouseActionKind, tuple[tuple[str, int], ...]] = {
    MouseActionKind.WHEEL: WHEEL_TRIGGER_CHOICES,
    MouseActionKind.CLICK: CLICK_TRIGGER_CHOICES,
    MouseActionKind.DRAG: DRAG_TRIGGER_CHOICES,
}

_VALID_TRIGGERS_BY_KIND: dict[MouseActionKind, frozenset[int]] = {
    kind: frozenset(code for _, code in choices)
    for kind, choices in TRIGGER_CHOICES_BY_KIND.items()
}

_ALL_TRIGGER_LABELS: dict[int, str] = {
    code: label
    for choices in TRIGGER_CHOICES_BY_KIND.values()
    for label, code in choices
}

PIN_MOUSE_ACTION_SPECS: tuple[tuple[str, str, MouseActionKind, int], ...] = (
    ("pin_mouse_scale", "缩放", MouseActionKind.WHEEL, TRIGGER_WHEEL),
    ("pin_mouse_scale_fine", "微调缩放", MouseActionKind.WHEEL, MOD_ALT | TRIGGER_WHEEL),
    ("pin_mouse_opacity", "调整透明度", MouseActionKind.WHEEL, MOD_CTRL | TRIGGER_WHEEL),
    ("pin_mouse_close", "关闭", MouseActionKind.CLICK, TRIGGER_LEFT_DOUBLE_CLICK),
    ("pin_mouse_copy_and_close", "复制内容并关闭", MouseActionKind.CLICK, TRIGGER_NONE),
    ("pin_mouse_destroy", "销毁", MouseActionKind.CLICK, TRIGGER_NONE),
    ("pin_mouse_reset", "复位", MouseActionKind.CLICK, TRIGGER_MIDDLE_CLICK),
    ("pin_select_roi_region", "选择缩略图区域", MouseActionKind.DRAG, TRIGGER_RIGHT_DRAG),
    ("pin_mouse_roi", "缩略图", MouseActionKind.CLICK, MOD_SHIFT | TRIGGER_LEFT_DOUBLE_CLICK),
    ("pin_move_roi_region", "移动缩略图区域", MouseActionKind.DRAG, MOD_SHIFT | TRIGGER_LEFT_DRAG),
    ("pin_mouse_copy", "复制内容", MouseActionKind.CLICK, TRIGGER_NONE),
    ("pin_mouse_copy_text", "复制文字", MouseActionKind.CLICK, MOD_SHIFT | TRIGGER_RIGHT_CLICK),
    ("pin_mouse_menu", "菜单", MouseActionKind.CLICK, TRIGGER_RIGHT_CLICK),
    ("pin_mouse_mark_bar", "标注工具栏", MouseActionKind.CLICK, TRIGGER_NONE),
    ("pin_mouse_adjust", "调整", MouseActionKind.DRAG, TRIGGER_LEFT_DRAG),
    ("pin_mouse_adjust_ignore_ocr", "忽略文字识别调整", MouseActionKind.DRAG, MOD_ALT | TRIGGER_LEFT_DRAG),
    ("pin_mouse_drag_content", "拖出内容", MouseActionKind.DRAG, MOD_CTRL | TRIGGER_LEFT_DRAG),
    ("pin_mouse_multi_select", "多选贴图", MouseActionKind.CLICK, MOD_CTRL | TRIGGER_LEFT_CLICK),
)

PIN_MOUSE_ACTION_KINDS: dict[str, MouseActionKind] = {
    field: kind for field, _, kind, _ in PIN_MOUSE_ACTION_SPECS
}

# REA 0x140021c80 / 0x140021f80 / 0x140072d00: Global Mouse drag actions (`kind=2`, `ModifierRequired=true`)
GLOBAL_MOUSE_ACTION_SPECS: tuple[tuple[str, str, str, int], ...] = (
    ("global_mouse_shot_and_pin", "截图并贴图", "pin", MOD_WIN | TRIGGER_LEFT_DRAG),
    ("global_mouse_shot_and_copy", "截图并复制", "copy", MOD_WIN | TRIGGER_MIDDLE_DRAG),
    ("global_mouse_shot_and_ocr", "截图并复制文字", "ocr", MOD_WIN | TRIGGER_RIGHT_DRAG),
    ("global_mouse_shot_and_quick_save", "截图并快速保存", "quick_save", TRIGGER_NONE),
    ("global_mouse_shot_and_translate", "截图并翻译", "translate", TRIGGER_NONE),
    ("global_mouse_shot_and_edit", "截图并编辑", "edit", TRIGGER_NONE),
    ("global_mouse_shot_and_save", "截图并保存", "save", TRIGGER_NONE),
)

GLOBAL_MOUSE_ACTION_TARGETS: dict[str, str] = {
    field: target for field, _, target, _ in GLOBAL_MOUSE_ACTION_SPECS
}


def trigger_choices_for_kind(kind: MouseActionKind | int) -> tuple[tuple[str, int], ...]:
    resolved = MouseActionKind(int(kind))
    return TRIGGER_CHOICES_BY_KIND[resolved]


def split_mouse_action(value: int) -> tuple[int, int]:
    """Return `(modifier_mask, trigger_code)` from a 32-bit mouse action integer."""
    raw = int(value)
    return raw & VALID_MODIFIER_MASK, raw & 0xFFFF


def validate_mouse_action(
    value: int,
    kind: MouseActionKind | int,
    *,
    modifier_required: bool = False,
) -> None:
    """Validate 32-bit mouse action code (`0x18000dde0` / `0x18000f090` / `0x18000f230`)."""
    if type(value) is not int or value < 0 or value > 0x7FFFFFFF:
        raise ValueError("鼠标动作配置必须为非负整数")
    resolved_kind = MouseActionKind(int(kind))
    trigger = value & 0xFFFF
    high_bits = value & ~0xFFFF
    if high_bits & ~VALID_MODIFIER_MASK:
        raise ValueError("鼠标动作包含无效修饰键掩码")
    if trigger not in _VALID_TRIGGERS_BY_KIND[resolved_kind]:
        raise ValueError("鼠标动作触发器与动作类型不匹配")
    if value == TRIGGER_LEFT_CLICK:
        raise ValueError("不能单独设置鼠标左键单击")
    if trigger != TRIGGER_NONE and modifier_required and high_bits == 0:
        raise ValueError("必须同时设置辅助修饰键")


def encode_qt_modifiers(modifiers: Qt.KeyboardModifier | int) -> int:
    raw = int(getattr(modifiers, "value", modifiers))
    mask = 0
    if raw & int(Qt.KeyboardModifier.ShiftModifier.value):
        mask |= MOD_SHIFT
    if raw & int(Qt.KeyboardModifier.ControlModifier.value):
        mask |= MOD_CTRL
    if raw & int(Qt.KeyboardModifier.AltModifier.value):
        mask |= MOD_ALT
    if raw & int(Qt.KeyboardModifier.MetaModifier.value):
        mask |= MOD_WIN
    return mask


def encode_wheel_event_code(modifiers: Qt.KeyboardModifier | int) -> int:
    return encode_qt_modifiers(modifiers) | TRIGGER_WHEEL


def encode_click_event_code(
    button: Qt.MouseButton,
    modifiers: Qt.KeyboardModifier | int,
    *,
    double_click: bool = False,
) -> int:
    mapping = {
        Qt.MouseButton.LeftButton: (TRIGGER_LEFT_CLICK, TRIGGER_LEFT_DOUBLE_CLICK),
        Qt.MouseButton.RightButton: (TRIGGER_RIGHT_CLICK, TRIGGER_RIGHT_DOUBLE_CLICK),
        Qt.MouseButton.MiddleButton: (TRIGGER_MIDDLE_CLICK, TRIGGER_MIDDLE_DOUBLE_CLICK),
        Qt.MouseButton.BackButton: (TRIGGER_X1_CLICK, TRIGGER_X1_DOUBLE_CLICK),
        Qt.MouseButton.ForwardButton: (TRIGGER_X2_CLICK, TRIGGER_X2_DOUBLE_CLICK),
    }
    pair = mapping.get(button)
    if pair is None:
        return TRIGGER_NONE
    trigger = pair[1] if double_click else pair[0]
    return encode_qt_modifiers(modifiers) | trigger


def encode_drag_event_code(
    button: Qt.MouseButton,
    modifiers: Qt.KeyboardModifier | int,
) -> int:
    mapping = {
        Qt.MouseButton.LeftButton: TRIGGER_LEFT_DRAG,
        Qt.MouseButton.RightButton: TRIGGER_RIGHT_DRAG,
        Qt.MouseButton.MiddleButton: TRIGGER_MIDDLE_DRAG,
        Qt.MouseButton.BackButton: TRIGGER_X1_DRAG,
        Qt.MouseButton.ForwardButton: TRIGGER_X2_DRAG,
    }
    trigger = mapping.get(button, TRIGGER_NONE)
    if trigger == TRIGGER_NONE:
        return TRIGGER_NONE
    return encode_qt_modifiers(modifiers) | trigger


def conflict_normalized_code(value: int) -> int:
    """Normalize single/double click pairs per `ConfWidgetMouseAction::refreshConflictState` (`0x18000f230`)."""
    if type(value) is not int or (value & 0xFFFF) == 0:
        return 0
    norm = value & (VALID_MODIFIER_MASK | 0xFFFF)
    if norm & 0x3:
        norm |= 0x3
    if norm & 0xC:
        norm |= 0xC
    if norm & 0x30:
        norm |= 0x30
    return norm


def are_mouse_actions_conflicting(first: int, second: int) -> bool:
    if (first & 0xFFFF) == 0 or (second & 0xFFFF) == 0:
        return False
    if first == TRIGGER_LEFT_CLICK or second == TRIGGER_LEFT_CLICK:
        return False
    return conflict_normalized_code(first) == conflict_normalized_code(second)


def format_mouse_action_label(value: int) -> str:
    if type(value) is not int or (value & 0xFFFF) == 0:
        return "无"
    mods, trigger = split_mouse_action(value)
    trigger_text = _ALL_TRIGGER_LABELS.get(trigger, f"0x{trigger:x}")
    parts = [name for name, bit in MOUSE_MODIFIER_CHOICES if mods & bit]
    parts.append(trigger_text)
    return " + ".join(parts)
