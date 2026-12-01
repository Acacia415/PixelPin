"""Editable single-key bindings for the application's focused windows."""
from __future__ import annotations

from dataclasses import dataclass
from functools import lru_cache
import json

from PySide6.QtCore import Qt
from PySide6.QtGui import QKeySequence

from core.shortcut_policies import MODIFIER_KEY_NAMES, portable_shortcut_from_event


@dataclass(frozen=True)
class BuiltinShortcut:
    id: str
    group: str
    label: str
    default: str
    windows: frozenset[str]
    fixed: bool = False


BUILTIN_GROUPS = (
    ("capture", "截图"),
    ("pin", "贴图"),
    ("marks", "标注"),
    ("long", "长截图"),
    ("editor", "编辑窗口"),
)


def _bindings(group, windows, specs):
    return tuple(
        BuiltinShortcut(f"{group}.{action}", group, label, key, frozenset(windows), *flags)
        for action, label, key, *flags in specs
    )


_DIRECTIONS = (("up", "向上", "Up"), ("down", "向下", "Down"),
               ("left", "向左", "Left"), ("right", "向右", "Right"))

BUILTIN_SHORTCUTS = (
    *_bindings("capture", ("capture",), (
        ("close", "退出截图", "Esc", True),
        ("copy", "复制截图", "Ctrl+C"),
        ("confirm", "确认选区", "Return"),
        ("save", "保存截图", "Ctrl+S"),
        ("pin", "贴出截图", "Ctrl+T"),
        ("translate", "截图翻译", "Ctrl+Shift+T"),
        ("full", "选中当前屏幕", "Ctrl+A"),
        ("polygon", "切换多边形选区", "G"),
        ("polygon_undo", "撤销多边形顶点", "Backspace"),
        ("history_area_prev", "上一个历史选区", "R"),
        ("history_area_next", "下一个历史选区", "Shift+R"),
        ("history_image_prev", "上一张历史截图", "PgUp"),
        ("history_image_next", "下一张历史截图", "PgDown"),
        ("color", "复制当前颜色", "C"),
        ("coords", "切换坐标显示", "P"),
        ("toggle_toolbar", "隐藏或显示截图工具栏", "Space"),
        ("long", "长截图", "L"),
        ("record", "录制屏幕", "V"),
        ("window_pin", "贴出窗口", "W"),
        ("auxiliary", "切换放大镜及辅助线", "Alt"),
        ("color_format", "切换颜色格式", "Shift"),
        ("cursor", "显示或隐藏光标", ""),
        ("qrcode", "切换二维码检测", ""),
        ("record_pause", "暂停或继续录制", ""),
        ("detect_mode", "切换窗口或控件探测", ""),
        ("mode_next", "切换下一种截图模式", ""),
        ("mode_prev", "切换上一种截图模式", ""),
        ("quick_save", "快速保存截图", ""),
        ("print", "打印截图", ""),
        ("ocr_copy", "识别并复制文字", ""),
        ("coords_copy", "复制鼠标坐标", ""),
        ("document", "识别文档", ""),
        ("table", "识别表格", ""),
        ("formula", "识别公式", ""),
        ("scroll_up", "向上滚动", ""),
        ("scroll_down", "向下滚动", ""),
        ("refresh", "刷新截图", ""),
        *((f"move_{name}", f"移动选区{label}", key)
          for name, label, key in _DIRECTIONS),
        *((f"shrink_{name}", f"收缩选区{label}", f"Shift+{key}")
          for name, label, key in _DIRECTIONS),
        *((f"expand_{name}", f"扩展选区{label}", f"Ctrl+{key}")
          for name, label, key in _DIRECTIONS),
        *((f"cursor_{name}", f"移动光标{label}", "")
          for name, label, _ in _DIRECTIONS),
    )),
    *_bindings("pin", ("pin",), (
        ("close", "关闭贴图", "Esc", True),
        ("copy", "复制贴图或选中文字", "Ctrl+C"),
        ("save", "保存贴图", "Ctrl+S"),
        ("replace", "用剪贴板替换贴图", "Ctrl+V"),
        ("penetration", "切换鼠标穿透", "Ctrl+T"),
        ("lock", "锁定或解锁", "Ctrl+L"),
        ("destroy", "销毁贴图", ""),
        ("topmost", "切换置顶", ""),
        ("mark_bar", "切换标注栏", ""),
        ("shadow", "切换窗体阴影", ""),
        ("settings", "打开贴图设置", ""),
        ("plain_text", "复制纯文本", ""),
        ("html_text", "复制 HTML", ""),
        ("thumbnail", "切换缩略图", ""),
        ("title", "设置标题", ""),
        ("hide_marks", "隐藏标注", ""),
        ("new_group", "移入新分组", ""),
        ("hide_others", "隐藏其他贴图", ""),
        ("switch_pin", "切换贴图", ""),
        ("text_selection", "进入选字模式", ""),
        ("text_plain", "忽略文字格式", ""),
        ("select_all_text", "全选识别文字", ""),
        *((f"move_{name}", f"移动贴图{label}", key) for name, label, key in _DIRECTIONS),
    )),
    *_bindings("marks", ("capture", "pin", "editor"), (
        ("undo", "撤销标注", "Ctrl+Z"),
        ("redo", "重做标注", "Ctrl+Y"),
        ("clear", "清除标注", "Ctrl+Shift+Z"),
        ("watermark", "水印", "Shift+J"),
        ("mosaic_auto", "自动马赛克", "Shift+S"),
        ("geometry", "几何图形", "Shift+1"),
        ("line", "直线 / 折线", "Shift+2"),
        ("arrow", "箭头", "Shift+3"),
        ("serial", "序号", "Shift+4"),
        ("pencil", "画笔", "Shift+5"),
        ("marker", "荧光笔", "Shift+6"),
        ("mosaic", "马赛克", "Shift+7"),
        ("text", "文本", "Shift+8"),
        ("eraser", "橡皮擦", "Shift+9"),
        ("spotlight", "聚光灯", "Shift+0"),
        ("secondary", "切换二次编辑", ""),
        ("magnifier", "放大镜标注", ""),
    )),
    *_bindings("long", ("long",), (
        ("close", "退出长截图", "Esc", True),
        ("copy", "复制长截图", "Ctrl+C"),
        ("confirm", "完成并复制", "Return"),
        ("pin", "贴出长截图", "Ctrl+T"),
        ("save", "保存长截图", "Ctrl+S"),
        ("quick_save", "快速保存长截图", ""),
        ("auto_scroll", "自动滚动", ""),
        ("crop_start", "裁剪起始边缘", ""),
        ("crop_end", "裁剪末尾边缘", ""),
        ("start_stop", "开始或停止拼接", ""),
        ("ocr_copy", "识别并复制文字", ""),
    )),
    *_bindings("editor", ("editor",), (
        ("close", "关闭编辑窗口", "Esc", True),
        ("copy", "复制图像", "Ctrl+C"),
        ("save", "保存图像", "Ctrl+S"),
    )),
)
BUILTIN_BY_ID = {item.id: item for item in BUILTIN_SHORTCUTS}
_FORMAT = QKeySequence.SequenceFormat.PortableText


def canonical_builtin_shortcut(value: str) -> str:
    if not value.strip():
        return ""
    if value.strip() in MODIFIER_KEY_NAMES.values():
        return value.strip()
    parsed = QKeySequence.fromString(value.strip(), _FORMAT)
    if parsed.count() != 1 or parsed[0].key() == Qt.Key.Key_unknown:
        raise ValueError("内置快捷键必须是单个按键或组合键")
    result = parsed.toString(_FORMAT)
    if not result:
        raise ValueError("无法识别内置快捷键")
    return result


def parse_builtin_shortcuts(raw: str) -> dict[str, str]:
    if not raw.strip():
        return {}
    values = json.loads(raw)
    if not isinstance(values, dict):
        raise ValueError("内置快捷键配置必须是键值对象")
    result = {}
    for id, raw_key in values.items():
        binding = BUILTIN_BY_ID.get(id)
        if binding is None or type(raw_key) is not str:
            raise ValueError("内置快捷键动作或按键无效")
        key = canonical_builtin_shortcut(raw_key)
        if binding.fixed and key != binding.default:
            raise ValueError("退出键 Esc 必须保留")
        if not binding.fixed and (key == "Esc" or key.endswith("+Esc")):
            raise ValueError("Esc 保留给当前窗口的退出操作")
        if key != binding.default:
            result[id] = key
    used = {}
    for binding in BUILTIN_SHORTCUTS:
        key = result.get(binding.id, binding.default)
        if key:
            for window in binding.windows:
                if (window, key) in used:
                    raise ValueError(f"{key} 已用于「{used[window, key]}」")
                used[window, key] = binding.label
    return result


def serialize_builtin_shortcuts(values: dict[str, str]) -> str:
    return json.dumps(values, ensure_ascii=False, separators=(",", ":"), sort_keys=True) if values else ""


def builtin_shortcut_conflicts(values: dict[str, str], id: str, key: str) -> tuple[BuiltinShortcut, ...]:
    item = BUILTIN_BY_ID[id]
    return tuple(
        other for other in BUILTIN_SHORTCUTS
        if key and other.id != id and other.windows & item.windows
        and values.get(other.id, other.default) == key
    )


@lru_cache(maxsize=16)
def _resolved_builtin_keys(raw):
    overrides = parse_builtin_shortcuts(raw)
    return {entry.id: overrides.get(entry.id, entry.default) for entry in BUILTIN_SHORTCUTS}


def builtin_shortcut_key(id: str, settings) -> str:
    return _resolved_builtin_keys(settings.builtin_shortcut_overrides)[id]


def match_builtin_shortcut(window: str, key: int, modifiers, settings) -> str | None:
    """Find the configured action ID; host windows still decide current tool/context precedence."""
    portable = portable_shortcut_from_event(key, modifiers, mix_keypad=settings.shortcuts_mix_keypad)
    if not portable:
        return None
    keys = _resolved_builtin_keys(settings.builtin_shortcut_overrides)
    for item in BUILTIN_SHORTCUTS:
        if window in item.windows and keys[item.id] == portable:
            return item.id
    return None
