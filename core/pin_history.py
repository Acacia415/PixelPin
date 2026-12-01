"""D-drive persistence for live and closed pins, with serial background writes."""
from __future__ import annotations

from contextlib import contextmanager
from dataclasses import dataclass, field
import json
import math
from pathlib import Path
import sqlite3
from uuid import uuid4

from PySide6.QtCore import QObject, QPoint, QRectF, QRunnable, QSize, QThreadPool, Signal
from PySide6.QtGui import QImage

from core.image_export import encode_image_bytes
from core.pin_geometry import DEFAULT_THUMBNAIL_SIZE


@dataclass(frozen=True)
class PinSnapshot:
    image: QImage
    pos: QPoint
    zoom: float
    opacity: float
    always_on_top: bool = True
    locked: bool = False
    thumbnail_mode: bool = False
    saved_normal_zoom: float = 1.0
    thumb_source_rect: QRectF = field(default_factory=QRectF)
    thumb_size: QSize = field(default_factory=lambda: QSize(DEFAULT_THUMBNAIL_SIZE, DEFAULT_THUMBNAIL_SIZE))
    display_image: QImage | None = None
    hidden: bool = False
    title: str = ""
    text_selectable: bool | None = None


@dataclass(frozen=True)
class ClosedPinEntry:
    key: str
    created: int
    closed: int
    title: str


@dataclass(eq=False)
class PinRecord:
    key: str
    created: int
    closed: int | None = None
    snapshot: PinSnapshot | None = None


def _snapshot_metadata(snapshot):
    rect = snapshot.thumb_source_rect
    payload = {
        'version': 1,
        'pos': [snapshot.pos.x(), snapshot.pos.y()],
        'zoom': snapshot.zoom,
        'opacity': snapshot.opacity,
        'top': snapshot.always_on_top,
        'locked': snapshot.locked,
        'thumbnail': snapshot.thumbnail_mode,
        'normal_zoom': snapshot.saved_normal_zoom,
        'thumb_rect': [rect.x(), rect.y(), rect.width(), rect.height()],
        'thumb_size': [snapshot.thumb_size.width(), snapshot.thumb_size.height()],
        'dpr': snapshot.image.devicePixelRatio(),
        'hidden': snapshot.hidden,
        'title': snapshot.title,
    }
    if snapshot.text_selectable is not None:
        payload['text_selectable'] = bool(snapshot.text_selectable)
    return json.dumps(payload, allow_nan=False)


def _read_snapshot(metadata, payload, display_payload):
    values = json.loads(metadata)
    if not isinstance(values, dict) or values.get('version') != 1:
        raise ValueError('贴图记录的格式无效')
    try:
        zoom, normal_zoom = float(values['zoom']), float(values['normal_zoom'])
        opacity, dpr = float(values['opacity']), float(values['dpr'])
        x, y = values['pos']
        if (any(not 0 < v <= 100 for v in (zoom, normal_zoom, dpr)) or not 0 <= opacity <= 1
                or any(type(v) is not int or abs(v) > 10_000_000 for v in (x, y))):
            raise ValueError('贴图位置或比例无效')
        rect = values['thumb_rect']
        if len(rect) != 4 or not all(math.isfinite(v) for v in rect):
            raise ValueError('贴图缩略图区域无效')
        width, height = values['thumb_size']
        if any(type(v) is not int or not 1 <= v <= 100_000 for v in (width, height)):
            raise ValueError('贴图缩略图尺寸无效')
        if any(type(values[k]) is not bool for k in ('top', 'locked', 'thumbnail')):
            raise ValueError('贴图状态无效')
        hidden = values.get('hidden', False)
        if type(hidden) is not bool:
            raise ValueError('贴图隐藏状态无效')
        title = values.get('title', '')
        if not isinstance(title, str) or len(title) > 4096:
            raise ValueError('贴图标题无效')
        text_selectable = values.get('text_selectable', None)
        if text_selectable is not None and type(text_selectable) is not bool:
            raise ValueError('贴图文字可选状态无效')
    except (KeyError, TypeError, OverflowError) as exc:
        raise ValueError('贴图记录的结构无效') from exc
    image = QImage.fromData(payload, 'PNG')
    display = QImage.fromData(display_payload, 'PNG') if display_payload is not None else None
    if image.isNull() or (display is not None and display.size() != image.size()):
        raise ValueError('贴图图像无法读取')
    image.setDevicePixelRatio(dpr)
    if display is not None:
        display.setDevicePixelRatio(dpr)
    return PinSnapshot(
        image,
        QPoint(x, y),
        zoom,
        opacity,
        values['top'],
        values['locked'],
        values['thumbnail'],
        normal_zoom,
        QRectF(*rect),
        QSize(width, height),
        display,
        hidden,
        title,
        text_selectable,
    )


class PinHistoryStore:
    def __init__(self, root):
        from utils.storage_policy import require_storage_path
        self.path = require_storage_path(Path(root) / 'pin-history.sqlite3', '贴图历史')
        self.epoch = uuid4().hex  # QImage cache keys are only stable in this process.
        with self._connect() as db:
            db.execute('PRAGMA journal_mode=WAL')
            db.execute('''CREATE TABLE IF NOT EXISTS pins (
                key TEXT PRIMARY KEY, created INTEGER NOT NULL, closed INTEGER,
                metadata TEXT NOT NULL, pixels TEXT NOT NULL, image BLOB NOT NULL, display BLOB
            )''')
            db.execute('CREATE INDEX IF NOT EXISTS pin_closed_idx ON pins (closed, key)')
            db.execute('CREATE TABLE IF NOT EXISTS discarded_pin_keys (key TEXT PRIMARY KEY)')

    @contextmanager
    def _connect(self):
        db = sqlite3.connect(self.path, timeout=4)
        try:
            db.execute('PRAGMA temp_store=MEMORY')
            with db:
                yield db
        finally:
            db.close()

    def list_records(self):
        with self._connect() as db:
            rows = db.execute('SELECT key, created, closed FROM pins ORDER BY closed, key')
            return [PinRecord(key, created, closed) for key, created, closed in rows]

    def read(self, key):
        with self._connect() as db:
            row = db.execute('SELECT metadata, image, display FROM pins WHERE key = ?', (key,)).fetchone()
        if row is None:
            raise ValueError('贴图档案中找不到该记录')
        return _read_snapshot(*row)

    def closed_entries(self) -> list[ClosedPinEntry]:
        entries = []
        with self._connect() as db:
            rows = db.execute("""
                SELECT key, created, closed, metadata FROM pins
                WHERE closed IS NOT NULL ORDER BY closed DESC, key DESC
            """)
            for key, created, closed, encoded in rows:
                try:
                    metadata = json.loads(encoded)
                    title = metadata.get("title", "") if isinstance(metadata, dict) else ""
                except ValueError:
                    title = ""
                entries.append(ClosedPinEntry(key, created, closed, title if isinstance(title, str) else ""))
        return entries

    def discard_closed(self, key: str, *, expected_closed: int | None = None) -> bool:
        """Explicitly remove a closed record, keeping any queued write from recreating it."""
        with self._connect() as db:
            db.execute("BEGIN IMMEDIATE")
            row = db.execute("SELECT closed FROM pins WHERE key = ?", (key,)).fetchone()
            if row is None or row[0] is None or (expected_closed is not None and row[0] != expected_closed):
                return False
            db.execute("INSERT OR IGNORE INTO discarded_pin_keys VALUES (?)", (key,))
            db.execute("DELETE FROM pins WHERE key = ?", (key,))
            groups = db.execute("SELECT 1 FROM sqlite_master WHERE name = 'pin_group_members'").fetchone()
            if groups:
                db.execute("DELETE FROM pin_group_members WHERE pin_key = ?", (key,))
        return True

    def prune_invalid(self) -> tuple[str, ...]:
        removed = []
        for entry in self.closed_entries():
            try:
                self.read(entry.key)
            except ValueError:
                if self.discard_closed(entry.key, expected_closed=entry.closed):
                    removed.append(entry.key)
        return tuple(removed)

    def write(self, record, limit):
        snapshot = record.snapshot
        display = snapshot.display_image
        pixels = f'{self.epoch}:{snapshot.image.cacheKey()}:{display.cacheKey() if display is not None else 0}'
        metadata = _snapshot_metadata(snapshot)
        with self._connect() as db:
            prior = db.execute('SELECT pixels FROM pins WHERE key = ?', (record.key,)).fetchone()
            if prior and prior[0] == pixels:
                db.execute('UPDATE pins SET closed = ?, metadata = ? WHERE key = ?',
                           (record.closed, metadata, record.key))
            else:
                image_bytes = encode_image_bytes(snapshot.image, 'png', 50)
                display_bytes = encode_image_bytes(display, 'png', 50) if display is not None else None
                db.execute('''INSERT INTO pins
                    SELECT ?, ?, ?, ?, ?, ?, ?
                    WHERE NOT EXISTS (SELECT 1 FROM discarded_pin_keys WHERE key = ?)
                    ON CONFLICT(key) DO UPDATE SET closed=excluded.closed, metadata=excluded.metadata,
                        pixels=excluded.pixels, image=excluded.image, display=excluded.display''',
                    (record.key, record.created, record.closed, metadata, pixels, image_bytes, display_bytes, record.key))
            if record.closed is not None:
                self._trim(db, limit)

    def delete(self, key):
        with self._connect() as db:
            db.execute('DELETE FROM pins WHERE key = ?', (key,))

    def trim(self, limit):
        with self._connect() as db:
            self._trim(db, limit)

    @staticmethod
    def _trim(db, limit):
        db.execute('''DELETE FROM pins WHERE key IN (
            SELECT key FROM pins WHERE closed IS NOT NULL
            ORDER BY closed DESC, key DESC LIMIT -1 OFFSET ?
        )''', (limit,))


class _HistoryTask(QRunnable):
    def __init__(self, worker, operation, arguments, record=None):
        super().__init__()
        self.worker = worker
        self.operation = operation
        self.arguments = arguments
        self.record = record

    def run(self):
        try:
            self.operation(*self.arguments)
        except Exception as exc:
            self.worker.failed.emit(str(exc))
        else:
            if self.record is not None:
                self.worker.stored.emit(self.record)


class PinHistoryWriter(QObject):
    stored = Signal(object)
    failed = Signal(str)

    def __init__(self, store, parent):
        super().__init__(parent)
        self.store = store
        self.pool = QThreadPool(self)
        self.pool.setMaxThreadCount(1)

    def closed_entries(self) -> list[ClosedPinEntry]:
        entries = []
        with self._connect() as db:
            rows = db.execute("""
                SELECT key, created, closed, metadata FROM pins
                WHERE closed IS NOT NULL ORDER BY closed DESC, key DESC
            """)
            for key, created, closed, encoded in rows:
                try:
                    metadata = json.loads(encoded)
                    title = metadata.get("title", "") if isinstance(metadata, dict) else ""
                except ValueError:
                    title = ""
                entries.append(ClosedPinEntry(key, created, closed, title if isinstance(title, str) else ""))
        return entries

    def discard_closed(self, key: str, *, expected_closed: int | None = None) -> bool:
        """Explicitly remove a closed record, keeping any queued write from recreating it."""
        with self._connect() as db:
            db.execute("BEGIN IMMEDIATE")
            row = db.execute("SELECT closed FROM pins WHERE key = ?", (key,)).fetchone()
            if row is None or row[0] is None or (expected_closed is not None and row[0] != expected_closed):
                return False
            db.execute("INSERT OR IGNORE INTO discarded_pin_keys VALUES (?)", (key,))
            db.execute("DELETE FROM pins WHERE key = ?", (key,))
            groups = db.execute("SELECT 1 FROM sqlite_master WHERE name = 'pin_group_members'").fetchone()
            if groups:
                db.execute("DELETE FROM pin_group_members WHERE pin_key = ?", (key,))
        return True

    def prune_invalid(self) -> tuple[str, ...]:
        removed = []
        for entry in self.closed_entries():
            try:
                self.read(entry.key)
            except ValueError:
                if self.discard_closed(entry.key, expected_closed=entry.closed):
                    removed.append(entry.key)
        return tuple(removed)

    def write(self, record, limit):
        self.pool.start(_HistoryTask(self, self.store.write, (record, limit), record))

    def delete(self, key):
        self.pool.start(_HistoryTask(self, self.store.delete, (key,)))

    def trim(self, limit):
        self.pool.start(_HistoryTask(self, self.store.trim, (limit,)))

    def shutdown(self):
        self.pool.waitForDone()
