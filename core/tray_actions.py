"""Tray action values observed in the configuration registry; UI code is independent."""
from __future__ import annotations

from enum import IntEnum

from core.desktop_tools import HISTORY_DESKTOP_ACTION


class TrayAction(IntEnum):
    NONE = 0
    CAPTURE = 1
    PIN = 2
    CONFIGURATION = 4
    SHORTCUTS = 8
    PIN_VISIBILITY = 16


TRAY_ACTION_CHOICES = (
    ("无动作", TrayAction.NONE), ("截图", TrayAction.CAPTURE),
    ("贴图", TrayAction.PIN), ("打开配置", TrayAction.CONFIGURATION),
    ("禁用快捷键", TrayAction.SHORTCUTS), ("隐藏/显示所有贴图", TrayAction.PIN_VISIBILITY),
)

# Commands use string tokens, independent of the tray click-policy enum.
HISTORY_TRAY_COMMANDS = (
    (HISTORY_DESKTOP_ACTION.label, HISTORY_DESKTOP_ACTION.key),
    ("恢复当前组上次关闭的贴图", "restore_group_pin"),
    ("切换至下一贴图组", "pin_group_next"),
)
