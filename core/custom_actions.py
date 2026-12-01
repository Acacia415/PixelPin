"""Structured, application-only commands for configurable global shortcuts."""
from __future__ import annotations

from collections.abc import Callable, Iterable, Mapping
from dataclasses import asdict, dataclass
import json
import re
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from utils.settings import Settings

CUSTOM_ACTION_PREFIX = "custom:"
MAX_CUSTOM_ACTIONS = 40


@dataclass(frozen=True)
class ActionCommand:
    id: str
    label: str
    variants: tuple[tuple[str, str], ...] = (("", "默认"),)


ACTION_COMMANDS = (
    ActionCommand("screenshot", "截图", (
        ("", "打开截图工具栏"), ("copy", "直接复制"), ("polygon", "多边形截图"),
    )),
    ActionCommand("delayScreenshot", "延时截图"),
    ActionCommand("pin", "贴图"),
    ActionCommand("restorePin", "恢复最近关闭的贴图"),
    ActionCommand("pinWindows", "管理贴图窗口", (
        ("hideShow", "隐藏或显示全部"), ("closeAll", "关闭全部"),
        ("togglePenetration", "切换鼠标穿透"),
    )),
    ActionCommand("translate", "截图翻译"),
    ActionCommand("ocr", "文字识别"),
    ActionCommand("longScreenshot", "长截图"),
    ActionCommand("gif", "屏幕录制"),
    ActionCommand("tableRecognition", "表格识别"),
    ActionCommand("documentRecognition", "文档识别"),
    ActionCommand("formulaRecognition", "公式识别"),
)
COMMAND_BY_ID = {command.id: command for command in ACTION_COMMANDS}


@dataclass(frozen=True)
class CustomAction:
    id: str
    name: str
    shortcut: str
    command: str
    variant: str = ""
    enabled: bool = True
    show_in_tray: bool = False

    @property
    def token(self) -> str:
        return CUSTOM_ACTION_PREFIX + self.id


def parse_custom_actions(text: str) -> tuple[CustomAction, ...]:
    from core.hotkeys import Hotkey

    if not text.strip():
        return ()
    rows = json.loads(text)
    if not isinstance(rows, list) or len(rows) > MAX_CUSTOM_ACTIONS:
        raise ValueError(f"自定义动作必须是最多 {MAX_CUSTOM_ACTIONS} 项的列表")
    actions = []
    ids = set()
    for row in rows:
        if not isinstance(row, dict):
            raise ValueError("自定义动作格式无效")
        try:
            action = CustomAction(**row)
        except TypeError as exc:
            raise ValueError("自定义动作字段无效") from exc
        if any(type(value) is not str for value in (
            action.id, action.name, action.shortcut, action.command, action.variant,
        )):
            raise ValueError("自定义动作的名称、快捷键和命令必须为文本")
        if type(action.enabled) is not bool or type(action.show_in_tray) is not bool:
            raise ValueError("自定义动作开关无效")
        if not re.fullmatch(r"[A-Za-z0-9_-]{1,36}", action.id) or action.id in ids:
            raise ValueError("自定义动作标识无效或重复")
        if not action.name.strip() or len(action.name) > 48 or "\n" in action.name:
            raise ValueError("动作名称必须为一行，且不超过 48 字")
        command = COMMAND_BY_ID.get(action.command)
        if command is None or action.variant not in dict(command.variants):
            raise ValueError("未知动作或子动作")
        if action.shortcut.strip():
            Hotkey.parse(action.shortcut)
        ids.add(action.id)
        actions.append(action)
    return tuple(actions)


def serialize_custom_actions(actions: Iterable[CustomAction]) -> str:
    rows = [asdict(action) for action in actions]
    return json.dumps(rows, ensure_ascii=False, separators=(",", ":")) if rows else ""


def global_action_bindings(
    capture: str, pin: str, translate: str, actions: str,
) -> dict[str, str]:
    """Return active native bindings after canonical key collision checking."""
    from core.hotkeys import Hotkey

    labels = {"capture": capture, "pin": pin}
    if translate.strip():
        labels["translate"] = translate.strip()
    for action in parse_custom_actions(actions):
        if action.enabled and action.shortcut.strip():
            labels[action.token] = action.shortcut.strip()
    occupied = {}
    for action, shortcut in labels.items():
        hotkey = Hotkey.parse(shortcut)
        if hotkey in occupied:
            if set((action, occupied[hotkey])) == {"capture", "pin"}:
                raise ValueError("截图和贴图不能使用相同快捷键")
            if action == "translate":
                raise ValueError("截图翻译快捷键不能与截图或贴图快捷键相同")
            raise ValueError(f"全局快捷键 {shortcut} 与其他动作冲突")
        occupied[hotkey] = action
    return labels


def dispatch_custom_action(
    token: str, settings: Settings,
    handlers: Mapping[str, Callable[[str], object]], *,
    from_tray: bool = False,
) -> bool:
    """Dispatch by command ID with the validated variant as the sole argument."""
    if not token.startswith(CUSTOM_ACTION_PREFIX):
        return False
    if settings.shortcuts_disabled and not from_tray:
        return False
    for action in parse_custom_actions(settings.global_shortcut_actions):
        if action.token != token or not action.enabled:
            continue
        if from_tray and not action.show_in_tray:
            return False
        handler = handlers.get(action.command)
        if handler is not None:
            handler(action.variant)
            return True
    return False
