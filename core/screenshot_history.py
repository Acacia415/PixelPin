"""Bounded FIFO history of full screenshot background snapshots (`Screenshot/MaxHistoryScreenshotCount`, `0x14062c278`).

Grounded in `docs/research/capture-qrcode-history-settings.md`:
- `0x140035f60` / `0x140072d00`: default `100`, range `0..99999`
- `0x140074070`: writes timestamped snapshot & removes oldest files while count > `MaxHistoryScreenshotCount`
- `0x140074280` / `0x140140cd0` (`ScreenShotView::loadFromHistory`): reads `BgLayer` image & selection by index when limit != 0.
"""
from __future__ import annotations

from dataclasses import dataclass
import json
import math
from pathlib import Path
import time
from uuid import uuid4

from PySide6.QtCore import QRect
from PySide6.QtGui import QImage

from core.geometry import PixelRect
from core.image_export import atomic_write_bytes
from utils.settings import data_directory


def _validate_history_dir(path: Path) -> Path:
    from utils.storage_policy import require_storage_path

    return require_storage_path(path, "历史截图存储目录")


@dataclass(frozen=True)
class HistoryScreenshotMeta:
    key: str
    dx: int
    dy: int
    width: int
    height: int
    frame_dx: int
    frame_dy: int
    frame_width: int
    frame_height: int
    image_file: str


@dataclass(frozen=True)
class LoadedHistoryScreenshot:
    key: str
    frame_image: QImage
    frame_rect: PixelRect
    selection: PixelRect


class ScreenshotHistoryStore:
    def __init__(self, directory: Path | str | None = None) -> None:
        self.directory = _validate_history_dir(
            Path(directory) if directory is not None else (data_directory() / "screenshot_history")
        )
        self.index_path = self.directory / "index.json"
        self._entries: list[HistoryScreenshotMeta] = []
        self._load()

    def _load(self) -> None:
        if self.index_path.resolve() != self.index_path or not self.index_path.is_file():
            return
        try:
            payload = json.loads(self.index_path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return
        if not isinstance(payload, dict) or payload.get("version") != 1:
            return
        raw_items = payload.get("items")
        if not isinstance(raw_items, list):
            return
        loaded: list[HistoryScreenshotMeta] = []
        for row in raw_items:
            if not isinstance(row, dict):
                continue
            try:
                fname = str(row["image_file"])
                if "/" in fname or "\\" in fname or fname.startswith("."):
                    continue
                meta = HistoryScreenshotMeta(
                    key=str(row["key"]),
                    dx=int(row["dx"]),
                    dy=int(row["dy"]),
                    width=int(row["width"]),
                    height=int(row["height"]),
                    frame_dx=int(row["frame_dx"]),
                    frame_dy=int(row["frame_dy"]),
                    frame_width=int(row["frame_width"]),
                    frame_height=int(row["frame_height"]),
                    image_file=fname,
                )
                if (meta.width > 0 and meta.height > 0 and meta.frame_width > 0
                        and meta.frame_height > 0 and self._image_path(meta) is not None):
                    loaded.append(meta)
            except (KeyError, ValueError, TypeError):
                continue
        self._entries = loaded

    def _save_index(self, entries: list[HistoryScreenshotMeta]) -> None:
        if self.index_path.resolve() != self.index_path:
            raise ValueError("历史截图索引必须位于档案目录")
        self.directory.mkdir(parents=True, exist_ok=True)
        payload = {
            "version": 1,
            "items": [
                {
                    "key": item.key,
                    "dx": item.dx,
                    "dy": item.dy,
                    "width": item.width,
                    "height": item.height,
                    "frame_dx": item.frame_dx,
                    "frame_dy": item.frame_dy,
                    "frame_width": item.frame_width,
                    "frame_height": item.frame_height,
                    "image_file": item.image_file,
                }
                for item in entries
            ],
        }
        atomic_write_bytes(self.index_path, json.dumps(payload, ensure_ascii=False, indent=2).encode("utf-8"))

    def _commit_entries(
        self, retained: list[HistoryScreenshotMeta], discarded: list[HistoryScreenshotMeta]
    ) -> None:
        self._save_index(retained)
        self._entries = retained
        retained_files = {entry.image_file.casefold() for entry in retained}
        for entry in discarded:
            if entry.image_file.casefold() not in retained_files:
                self._remove_entry_file(entry)

    @property
    def count(self) -> int:
        return len(self._entries)

    def _image_path(self, entry: HistoryScreenshotMeta) -> Path | None:
        name = Path(entry.image_file)
        if name.name != entry.image_file or name.suffix.lower() != ".png" or name.name.startswith("."):
            return None
        target = self.directory / name
        return target if target.resolve() == target else None

    def entries(self) -> tuple[HistoryScreenshotMeta, ...]:
        return tuple(reversed(self._entries))

    def selection_image(self, entry: HistoryScreenshotMeta) -> QImage:
        path = self._image_path(entry)
        if path is None or entry.frame_width <= 0 or entry.frame_height <= 0:
            return QImage()
        image = QImage(str(path))
        if image.isNull():
            return image
        scale_x = image.width() / entry.frame_width
        scale_y = image.height() / entry.frame_height
        left = math.floor((entry.dx - entry.frame_dx) * scale_x)
        top = math.floor((entry.dy - entry.frame_dy) * scale_y)
        right = math.ceil((entry.dx - entry.frame_dx + entry.width) * scale_x)
        bottom = math.ceil((entry.dy - entry.frame_dy + entry.height) * scale_y)
        bounds = QRect(left, top, right - left, bottom - top).intersected(image.rect())
        return QImage() if bounds.isEmpty() else image.copy(bounds)

    def delete(self, key: str) -> bool:
        return bool(self._delete_entries({key}))

    def prune_invalid(self) -> tuple[str, ...]:
        invalid = {entry.key for entry in self.entries() if self.selection_image(entry).isNull()}
        return self._delete_entries(invalid)

    def _delete_entries(self, keys: set[str]) -> tuple[str, ...]:
        discarded = [entry for entry in self._entries if entry.key in keys]
        if not discarded:
            return ()
        retained = [entry for entry in self._entries if entry.key not in keys]
        self._commit_entries(retained, discarded)
        return tuple(entry.key for entry in discarded)

    def _remove_entry_file(self, entry: HistoryScreenshotMeta) -> None:
        try:
            target = self._image_path(entry)
            if target is not None:
                target.unlink(missing_ok=True)
        except (OSError, RuntimeError):
            pass

    def trim(self, limit: int) -> None:
        max_items = max(0, int(limit))
        evict_count = len(self._entries) - max_items
        if evict_count > 0:
            self._commit_entries(self._entries[evict_count:], self._entries[:evict_count])

    def record(
        self,
        frame_image: QImage,
        frame_rect: PixelRect,
        selection: PixelRect,
        desktop_bounds: PixelRect,
        limit: int,
    ) -> bool:
        max_items = max(0, int(limit))
        if max_items <= 0 or frame_image is None or frame_image.isNull():
            return False
        if self.directory.resolve() != self.directory:
            raise ValueError("历史截图必须位于档案目录")
        self.directory.mkdir(parents=True, exist_ok=True)
        key = f"{int(time.time() * 1000)}_{uuid4().hex}"
        meta = HistoryScreenshotMeta(
            key=key,
            dx=int(selection.x) - int(desktop_bounds.x),
            dy=int(selection.y) - int(desktop_bounds.y),
            width=int(selection.width),
            height=int(selection.height),
            frame_dx=int(frame_rect.x) - int(desktop_bounds.x),
            frame_dy=int(frame_rect.y) - int(desktop_bounds.y),
            frame_width=int(frame_rect.width),
            frame_height=int(frame_rect.height),
            image_file=f"{key}.png",
        )
        out_path = self._image_path(meta)
        if out_path is None:
            return False
        if not frame_image.save(str(out_path), "PNG"):
            self._remove_entry_file(meta)
            return False

        candidate = [*self._entries, meta]
        evict_count = max(0, len(candidate) - max_items)
        try:
            self._commit_entries(candidate[evict_count:], candidate[:evict_count])
        except (OSError, ValueError):
            self._remove_entry_file(meta)
            raise
        return True

    def available_count(self, limit: int) -> int:
        max_items = max(0, int(limit))
        if max_items <= 0:
            return 0
        return min(len(self._entries), max_items)

    def load_at(self, index: int, desktop_bounds: PixelRect, limit: int) -> LoadedHistoryScreenshot | None:
        """Load historical screenshot by 0-based or negative index when `limit != 0` (`0x140074280`)."""
        max_items = max(0, int(limit))
        if max_items <= 0 or not self._entries:
            return None
        window_entries = self._entries[-max_items:]
        n = len(window_entries)
        resolved_idx = index + n if index < 0 else index
        if resolved_idx < 0 or resolved_idx >= n:
            return None
        meta = window_entries[resolved_idx]
        image_path = self._image_path(meta)
        if image_path is None:
            return None
        img = QImage(str(image_path))
        if img.isNull():
            return None
        raw_sel = PixelRect(
            desktop_bounds.x + meta.dx,
            desktop_bounds.y + meta.dy,
            meta.width,
            meta.height,
        )
        clipped_sel = raw_sel.intersection(desktop_bounds) or PixelRect(
            desktop_bounds.x,
            desktop_bounds.y,
            min(meta.width, desktop_bounds.width),
            min(meta.height, desktop_bounds.height),
        )
        frame_rect = PixelRect(
            desktop_bounds.x + meta.frame_dx,
            desktop_bounds.y + meta.frame_dy,
            meta.frame_width,
            meta.frame_height,
        )
        return LoadedHistoryScreenshot(
            key=meta.key,
            frame_image=img,
            frame_rect=frame_rect,
            selection=clipped_sel,
        )
