"""Bounded FIFO history of screenshot selection areas with D-drive persistence."""
from dataclasses import dataclass
import json
from pathlib import Path

from core.geometry import PixelRect
from utils.settings import data_directory


def _validate_history_path(path: Path) -> Path:
    from utils.storage_policy import require_storage_path

    return require_storage_path(path, "历史截图区域文件")


@dataclass(frozen=True)
class HistoryAreaEntry:
    dx: int
    dy: int
    width: int
    height: int

    def __post_init__(self) -> None:
        for name in ("dx", "dy", "width", "height"):
            if type(getattr(self, name)) is not int:
                raise ValueError(f"历史选区字段 {name} 必须为整数")
        if self.width < 1 or self.height < 1:
            raise ValueError("历史选区宽高必须大于 0")


class AreaHistoryStore:
    def __init__(self, path: Path | str | None = None) -> None:
        self.path = _validate_history_path(
            Path(path) if path is not None else (data_directory() / "history_areas.json")
        )
        self._entries: list[HistoryAreaEntry] = []
        self._load()

    def _load(self) -> None:
        if not self.path.is_file():
            return
        try:
            payload = json.loads(self.path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return
        if not isinstance(payload, dict) or payload.get("version") != 1:
            return
        raw_items = payload.get("areas")
        if not isinstance(raw_items, list):
            return
        loaded: list[HistoryAreaEntry] = []
        for row in raw_items:
            if not isinstance(row, dict):
                continue
            try:
                loaded.append(
                    HistoryAreaEntry(
                        dx=row["dx"],
                        dy=row["dy"],
                        width=row["width"],
                        height=row["height"],
                    )
                )
            except (KeyError, ValueError, TypeError):
                continue
        self._entries = loaded

    def _save(self) -> None:
        self.path.parent.mkdir(parents=True, exist_ok=True)
        payload = {
            "version": 1,
            "areas": [
                {"dx": item.dx, "dy": item.dy, "width": item.width, "height": item.height}
                for item in self._entries
            ],
        }
        temp = self.path.with_suffix(".json.tmp")
        temp.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
        temp.replace(self.path)

    @property
    def count(self) -> int:
        return len(self._entries)

    def record(self, rect: PixelRect, desktop_bounds: PixelRect, limit: int) -> bool:
        entry = HistoryAreaEntry(
            dx=int(rect.x) - int(desktop_bounds.x),
            dy=int(rect.y) - int(desktop_bounds.y),
            width=int(rect.width),
            height=int(rect.height),
        )
        if self._entries and self._entries[-1] == entry:
            return False
        if int(limit) <= 0:
            return False
        self._entries.append(entry)
        max_items = int(limit)
        if len(self._entries) > max_items:
            del self._entries[:-max_items]
        self._save()
        return True

    def trim(self, limit: int) -> None:
        max_items = max(0, int(limit))
        if max_items == 0:
            if self._entries:
                self._entries.clear()
                self._save()
            return
        if len(self._entries) > max_items:
            del self._entries[:-max_items]
            self._save()

    def areas_for_desktop(self, desktop_bounds: PixelRect, limit: int) -> tuple[PixelRect, ...]:
        max_items = int(limit)
        if max_items <= 0 or not self._entries:
            return ()
        selected = self._entries[-max_items:]
        restored: list[PixelRect] = []
        for item in selected:
            candidate = PixelRect(
                desktop_bounds.x + item.dx,
                desktop_bounds.y + item.dy,
                item.width,
                item.height,
            ).intersection(desktop_bounds)
            if candidate is not None:
                restored.append(candidate)
        return tuple(restored)

    def latest_for_desktop(self, desktop_bounds: PixelRect, limit: int) -> PixelRect | None:
        areas = self.areas_for_desktop(desktop_bounds, limit)
        return areas[-1] if areas else None
