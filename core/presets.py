"""Custom screenshot presets and D-drive JSON persistence; no Qt dependencies."""
from dataclasses import dataclass
import json
from pathlib import Path

from utils.settings import data_directory


def auto_preset_title(
    size_enabled: bool,
    width: int,
    height: int,
    position_enabled: bool,
    x: int,
    y: int,
) -> str:
    """Generate default preset title matching PixPin PresetShotRects::setRects."""
    if not size_enabled and not position_enabled:
        raise ValueError("保存预设前请至少启用截图尺寸或截图位置")
    if size_enabled and position_enabled:
        return f"{x},{y} {width}x{height}"
    if size_enabled:
        return f"{width}x{height}"
    return f"{x},{y}"


@dataclass(frozen=True)
class CapturePreset:
    title: str = ""
    description: str = ""
    size_enabled: bool = True
    width: int = 800
    height: int = 600
    position_enabled: bool = False
    x: int = 0
    y: int = 0
    lock_ratio: bool = False
    builtin: bool = False

    def __post_init__(self):
        for field_name in ("size_enabled", "position_enabled", "lock_ratio", "builtin"):
            if not isinstance(getattr(self, field_name), bool):
                raise ValueError(f"预设字段 {field_name} 必须为布尔值")
        if not self.size_enabled and not self.position_enabled:
            raise ValueError("保存预设前请至少启用截图尺寸或截图位置")
        if not isinstance(self.width, int) or isinstance(self.width, bool):
            raise ValueError("预设宽度必须为整数")
        if not isinstance(self.height, int) or isinstance(self.height, bool):
            raise ValueError("预设高度必须为整数")
        if not isinstance(self.x, int) or isinstance(self.x, bool):
            raise ValueError("预设 X 坐标必须为整数")
        if not isinstance(self.y, int) or isinstance(self.y, bool):
            raise ValueError("预设 Y 坐标必须为整数")
        if self.size_enabled and (self.width < 1 or self.height < 1):
            raise ValueError("启用截图尺寸时，宽高必须至少为 1 像素")
        if not self.size_enabled and self.lock_ratio:
            object.__setattr__(self, "lock_ratio", False)
        normalized_desc = str(self.description).strip()
        object.__setattr__(self, "description", normalized_desc)
        normalized_title = str(self.title).strip()
        if not normalized_title:
            normalized_title = auto_preset_title(
                self.size_enabled,
                self.width,
                self.height,
                self.position_enabled,
                self.x,
                self.y,
            )
        object.__setattr__(self, "title", normalized_title)

    def summary_text(self) -> str:
        parts = []
        if self.position_enabled:
            parts.append(f"({self.x}, {self.y})")
        if self.size_enabled:
            parts.append(f"{self.width} × {self.height}")
        if self.description:
            parts.append(f"({self.description})")
        if self.size_enabled and self.lock_ratio:
            parts.append("锁定比例")
        return " ".join(parts)

    def to_dict(self) -> dict:
        return {
            "title": self.title,
            "description": self.description,
            "size_enabled": self.size_enabled,
            "width": self.width,
            "height": self.height,
            "position_enabled": self.position_enabled,
            "x": self.x,
            "y": self.y,
            "lock_ratio": self.lock_ratio,
            "builtin": self.builtin,
        }

    @classmethod
    def from_dict(cls, raw: dict) -> "CapturePreset":
        if not isinstance(raw, dict):
            raise ValueError("预设条目必须为对象")
        return cls(
            title=str(raw.get("title", "")),
            description=str(raw.get("description", "")),
            size_enabled=bool(raw.get("size_enabled", False)),
            width=int(raw.get("width", 800)),
            height=int(raw.get("height", 600)),
            position_enabled=bool(raw.get("position_enabled", False)),
            x=int(raw.get("x", 0)),
            y=int(raw.get("y", 0)),
            lock_ratio=bool(raw.get("lock_ratio", False)),
            builtin=bool(raw.get("builtin", False)),
        )


def default_presets() -> list[CapturePreset]:
    """Built-in Chinese presets verified at PixPin.exe 0x140202520."""
    return [
        CapturePreset("小红书笔记", "3:4", True, 1080, 1440, False, 0, 0, False, True),
        CapturePreset("短视频", "9:16", True, 1080, 1920, False, 0, 0, False, True),
        CapturePreset("公众号首图", "2.35:1", True, 900, 383, False, 0, 0, False, True),
        CapturePreset("B站视频封面", "", True, 1146, 717, False, 0, 0, False, True),
        CapturePreset("电商主图", "1:1", True, 800, 800, False, 0, 0, False, True),
    ]


class PresetStore:
    def __init__(self, path: Path | str | None = None):
        self._explicit_path = Path(path) if path is not None else None

    def storage_path(self) -> Path:
        from utils.storage_policy import require_storage_path
        raw_path = self._explicit_path if self._explicit_path is not None else (data_directory() / "presets.json")
        resolved = require_storage_path(raw_path, "预设数据")
        resolved.parent.mkdir(parents=True, exist_ok=True)
        return resolved

    def load(self) -> list[CapturePreset]:
        path = self.storage_path()
        if not path.exists():
            return default_presets()
        payload = json.loads(path.read_text(encoding="utf-8"))
        if not isinstance(payload, list):
            raise ValueError("预设文件格式必须为数组")
        presets = []
        for entry in payload:
            try:
                presets.append(CapturePreset.from_dict(entry))
            except (TypeError, ValueError):
                continue
        return presets

    def save(self, presets: list[CapturePreset]) -> list[CapturePreset]:
        path = self.storage_path()
        valid = []
        for item in presets:
            if isinstance(item, CapturePreset):
                valid.append(item)
            elif isinstance(item, dict):
                try:
                    valid.append(CapturePreset.from_dict(item))
                except (TypeError, ValueError):
                    continue
        temporary = path.with_suffix(".json.tmp")
        temporary.write_text(
            json.dumps([preset.to_dict() for preset in valid], ensure_ascii=False, indent=2),
            encoding="utf-8",
        )
        temporary.replace(path)
        return valid

    def add_preset(self, preset: CapturePreset) -> list[CapturePreset]:
        if not isinstance(preset, CapturePreset):
            preset = CapturePreset.from_dict(preset)
        presets = self.load()
        presets.append(preset)
        return self.save(presets)

    def delete_at(self, index: int) -> list[CapturePreset]:
        presets = self.load()
        if 0 <= index < len(presets):
            presets.pop(index)
            return self.save(presets)
        return presets

    def restore_defaults(self) -> list[CapturePreset]:
        return self.save(default_presets())
