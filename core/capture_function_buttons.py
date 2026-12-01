"""Model, serialization and partitioning for screenshot toolbar function buttons (#30, #31)."""
from __future__ import annotations

from enum import IntEnum
from typing import Sequence


class FunctionButtonVisibility(IntEnum):
    """Visibility levels matching `ActionItemWidget` `VisibilityCombo` (`0x1401e24e0`)."""

    ALWAYS_SHOW = 0
    IN_MORE_MENU = 1
    ALWAYS_HIDE = 2


VALID_FUNCTION_VISIBILITY = frozenset(int(item) for item in FunctionButtonVisibility)

FUNCTION_BUTTON_VISIBILITY_CHOICES: tuple[tuple[str, int], ...] = (
    ("显示在主工具栏", int(FunctionButtonVisibility.ALWAYS_SHOW)),
    ("放入更多功能", int(FunctionButtonVisibility.IN_MORE_MENU)),
    ("从工具栏隐藏", int(FunctionButtonVisibility.ALWAYS_HIDE)),
)

CAPTURE_FUNCTION_SPECS: tuple[tuple[str, str, str, int], ...] = (
    ("translate", "截图翻译", "Ctrl+Shift+T", int(FunctionButtonVisibility.ALWAYS_SHOW)),
    ("long_shot", "长截图", "L", int(FunctionButtonVisibility.ALWAYS_SHOW)),
    ("record", "录制屏幕", "V", int(FunctionButtonVisibility.ALWAYS_SHOW)),
    ("pin", "贴图", "Ctrl+T", int(FunctionButtonVisibility.ALWAYS_SHOW)),
    ("save", "保存图片", "Ctrl+S", int(FunctionButtonVisibility.ALWAYS_SHOW)),
    ("cancel", "关闭截图", "Esc", int(FunctionButtonVisibility.ALWAYS_SHOW)),
    ("copy", "复制并关闭", "Enter / Ctrl+C", int(FunctionButtonVisibility.ALWAYS_SHOW)),
    ("ocr", "文字识别", "", int(FunctionButtonVisibility.IN_MORE_MENU)),
    ("ocr_doc", "文档识别", "", int(FunctionButtonVisibility.IN_MORE_MENU)),
    ("ocr_table", "表格识别", "", int(FunctionButtonVisibility.IN_MORE_MENU)),
    ("quick_save", "快速保存", "", int(FunctionButtonVisibility.IN_MORE_MENU)),
    ("latex_ocr", "公式识别", "", int(FunctionButtonVisibility.IN_MORE_MENU)),
    ("win_pin", "窗口贴图", "W", int(FunctionButtonVisibility.IN_MORE_MENU)),
    ("print", "打印", "", int(FunctionButtonVisibility.ALWAYS_HIDE)),
    ("image_edit", "图像编辑", "", int(FunctionButtonVisibility.ALWAYS_HIDE)),
)

CAPTURE_FUNCTION_ACTIONS: tuple[str, ...] = tuple(item[0] for item in CAPTURE_FUNCTION_SPECS)

CAPTURE_FUNCTION_LABELS: dict[str, str] = {
    action: label for action, label, _hint, _vis in CAPTURE_FUNCTION_SPECS
}

CAPTURE_FUNCTION_HINTS: dict[str, str] = {
    action: hint for action, _label, hint, _vis in CAPTURE_FUNCTION_SPECS
}

CAPTURE_FUNCTION_DEFAULT_VISIBILITY: dict[str, int] = {
    action: default_vis for action, _label, _hint, default_vis in CAPTURE_FUNCTION_SPECS
}

DEFAULT_CAPTURE_FUNCTION_BUTTONS: str = ",".join(
    f"{action}:{default_vis}" for action, _label, _hint, default_vis in CAPTURE_FUNCTION_SPECS
)


def parse_capture_function_buttons(
    raw: str,
    *,
    strict: bool = False,
) -> tuple[tuple[str, int], ...]:
    """Parse `'action:vis,...'` into an ordered complete tuple covering all supported actions."""
    if not isinstance(raw, str):
        if strict:
            raise ValueError("截图功能按钮配置必须为字符串")
        return tuple((action, CAPTURE_FUNCTION_DEFAULT_VISIBILITY[action]) for action in CAPTURE_FUNCTION_ACTIONS)

    stripped = raw.strip()
    if not stripped:
        if strict:
            raise ValueError("截图功能按钮配置不能为空")
        return tuple((action, CAPTURE_FUNCTION_DEFAULT_VISIBILITY[action]) for action in CAPTURE_FUNCTION_ACTIONS)

    seen: set[str] = set()
    ordered: list[tuple[str, int]] = []
    for token in stripped.split(","):
        piece = token.strip()
        if not piece:
            if strict:
                raise ValueError("截图功能按钮配置包含空项")
            continue
        if ":" not in piece:
            if strict:
                raise ValueError(f"截图功能按钮配置格式无效：{piece}")
            continue
        action_raw, vis_raw = piece.split(":", 1)
        action = action_raw.strip()
        if action not in CAPTURE_FUNCTION_DEFAULT_VISIBILITY:
            if strict:
                raise ValueError(f"未知截图功能按钮：{action}")
            continue
        if action in seen:
            if strict:
                raise ValueError(f"重复的截图功能按钮：{action}")
            continue
        try:
            vis = int(vis_raw.strip())
        except ValueError as exc:
            if strict:
                raise ValueError(f"截图功能按钮可见性必须为整数：{piece}") from exc
            continue
        if vis not in VALID_FUNCTION_VISIBILITY:
            if strict:
                raise ValueError(f"未知截图功能按钮可见性枚举：{vis}")
            continue
        seen.add(action)
        ordered.append((action, vis))

    for action in CAPTURE_FUNCTION_ACTIONS:
        if action not in seen:
            ordered.append((action, CAPTURE_FUNCTION_DEFAULT_VISIBILITY[action]))
    return tuple(ordered)


def format_capture_function_buttons(entries: Sequence[tuple[str, int]]) -> str:
    seen: set[str] = set()
    normalized: list[tuple[str, int]] = []
    for action, vis in entries:
        if action in CAPTURE_FUNCTION_DEFAULT_VISIBILITY and action not in seen:
            iv = int(vis)
            if iv in VALID_FUNCTION_VISIBILITY:
                seen.add(action)
                normalized.append((action, iv))
    for action in CAPTURE_FUNCTION_ACTIONS:
        if action not in seen:
            normalized.append((action, CAPTURE_FUNCTION_DEFAULT_VISIBILITY[action]))
    return ",".join(f"{action}:{vis}" for action, vis in normalized)


def partition_capture_function_buttons(
    raw_or_entries: str | Sequence[tuple[str, int]],
) -> tuple[tuple[str, ...], tuple[str, ...], tuple[str, ...]]:
    """Return `(always_show, in_more_menu, always_hide)` ordered action tuples."""
    entries = (
        parse_capture_function_buttons(raw_or_entries)
        if isinstance(raw_or_entries, str)
        else tuple(raw_or_entries)
    )
    always_show = tuple(
        action for action, vis in entries if int(vis) == int(FunctionButtonVisibility.ALWAYS_SHOW)
    )
    in_more = tuple(
        action for action, vis in entries if int(vis) == int(FunctionButtonVisibility.IN_MORE_MENU)
    )
    hidden = tuple(
        action for action, vis in entries if int(vis) == int(FunctionButtonVisibility.ALWAYS_HIDE)
    )
    return always_show, in_more, hidden
