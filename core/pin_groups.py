"""Persistent pin groups backed by the existing pin archive on D:."""
from __future__ import annotations

from collections.abc import Iterable
from dataclasses import dataclass
from uuid import uuid4

from core.pin_history import PinHistoryStore, PinRecord


DEFAULT_PIN_GROUP = "default"


@dataclass(frozen=True)
class PinGroup:
    key: str
    name: str


class PinGroupStore:
    def __init__(self, history: PinHistoryStore):
        self.history = history
        with history._connect() as db:
            db.execute("""
                CREATE TABLE IF NOT EXISTS pin_groups (
                    key TEXT PRIMARY KEY, name TEXT NOT NULL,
                    folded_name TEXT NOT NULL UNIQUE, position INTEGER NOT NULL
                )
            """)
            db.execute("""
                CREATE TABLE IF NOT EXISTS pin_group_members (
                    pin_key TEXT PRIMARY KEY, group_key TEXT NOT NULL
                )
            """)
            db.execute("CREATE INDEX IF NOT EXISTS pin_group_members_group ON pin_group_members(group_key)")
            db.execute("""
                CREATE TABLE IF NOT EXISTS pin_group_active (
                    id INTEGER PRIMARY KEY CHECK(id = 1), group_key TEXT NOT NULL
                )
            """)
            db.execute("INSERT OR IGNORE INTO pin_groups VALUES (?, ?, ?, 0)",
                       (DEFAULT_PIN_GROUP, "默认", "默认"))
            db.execute("INSERT OR IGNORE INTO pin_group_active VALUES (1, ?)", (DEFAULT_PIN_GROUP,))

    @staticmethod
    def _clean_name(name: str) -> str:
        name = name.strip()
        if not name or len(name) > 128:
            raise ValueError("请输入 1 至 128 个字符的贴图组名称")
        return name

    @staticmethod
    def _validate_group(db, key: str) -> None:
        if db.execute("SELECT 1 FROM pin_groups WHERE key = ?", (key,)).fetchone() is None:
            raise ValueError("找不到贴图组")

    @staticmethod
    def _ensure_unique(db, name: str, ignored_key: str = "") -> None:
        if db.execute(
            "SELECT 1 FROM pin_groups WHERE folded_name = ? AND key != ?", (name.casefold(), ignored_key)
        ).fetchone():
            raise ValueError("已有同名贴图组")

    def groups(self) -> tuple[PinGroup, ...]:
        with self.history._connect() as db:
            return tuple(PinGroup(*row) for row in db.execute(
                "SELECT key, name FROM pin_groups ORDER BY position"
            ))

    @property
    def active_group(self) -> str:
        with self.history._connect() as db:
            return db.execute("SELECT group_key FROM pin_group_active WHERE id = 1").fetchone()[0]

    def create(self, name: str) -> PinGroup:
        name = self._clean_name(name)
        key = uuid4().hex
        with self.history._connect() as db:
            db.execute("BEGIN IMMEDIATE")
            self._ensure_unique(db, name)
            db.execute("""
                INSERT INTO pin_groups
                SELECT ?, ?, ?, MAX(position) + 1 FROM pin_groups
            """, (key, name, name.casefold()))
        return PinGroup(key, name)

    def rename(self, key: str, name: str) -> None:
        name = self._clean_name(name)
        with self.history._connect() as db:
            db.execute("BEGIN IMMEDIATE")
            self._validate_group(db, key)
            self._ensure_unique(db, name, key)
            db.execute("UPDATE pin_groups SET name = ?, folded_name = ? WHERE key = ?",
                       (name, name.casefold(), key))

    def activate(self, key: str) -> str:
        with self.history._connect() as db:
            db.execute("BEGIN IMMEDIATE")
            self._validate_group(db, key)
            db.execute("UPDATE pin_group_active SET group_key = ? WHERE id = 1", (key,))
        return key

    def cycle(self, step: int = 1) -> str:
        with self.history._connect() as db:
            db.execute("BEGIN IMMEDIATE")
            keys = [row[0] for row in db.execute("SELECT key FROM pin_groups ORDER BY position")]
            active = db.execute("SELECT group_key FROM pin_group_active WHERE id = 1").fetchone()[0]
            next_key = keys[(keys.index(active) + step) % len(keys)]
            db.execute("UPDATE pin_group_active SET group_key = ? WHERE id = 1", (next_key,))
        return next_key

    def assign(self, pin_key: str, group_key: str | None = None) -> str:
        if not pin_key:
            raise ValueError("贴图标识不能为空")
        with self.history._connect() as db:
            db.execute("BEGIN IMMEDIATE")
            if group_key is None:
                group_key = db.execute("SELECT group_key FROM pin_group_active WHERE id = 1").fetchone()[0]
            self._validate_group(db, group_key)
            if db.execute("SELECT 1 FROM discarded_pin_keys WHERE key = ?", (pin_key,)).fetchone():
                raise ValueError("该贴图已清理")
            db.execute("""
                INSERT INTO pin_group_members VALUES (?, ?)
                ON CONFLICT(pin_key) DO UPDATE SET group_key = excluded.group_key
            """, (pin_key, group_key))
        return group_key

    def assignments(self) -> dict[str, str]:
        with self.history._connect() as db:
            return dict(db.execute("SELECT pin_key, group_key FROM pin_group_members"))

    def group_for(self, pin_key: str) -> str:
        with self.history._connect() as db:
            row = db.execute("SELECT group_key FROM pin_group_members WHERE pin_key = ?", (pin_key,)).fetchone()
        return row[0] if row else DEFAULT_PIN_GROUP

    def visibility_for(self, live_keys: Iterable[str], user_hidden: Iterable[str] = ()) -> dict[str, bool]:
        hidden = set(user_hidden)
        with self.history._connect() as db:
            db.execute("BEGIN")
            active = db.execute("SELECT group_key FROM pin_group_active WHERE id = 1").fetchone()[0]
            assignments = dict(db.execute("SELECT pin_key, group_key FROM pin_group_members"))
        return {
            key: key not in hidden and assignments.get(key, DEFAULT_PIN_GROUP) == active
            for key in live_keys
        }

    def latest_closed(self, *, by_creation: bool = False, group_key: str | None = None) -> PinRecord | None:
        order = "created" if by_creation else "closed"
        with self.history._connect() as db:
            if group_key is None:
                group_key = db.execute("SELECT group_key FROM pin_group_active WHERE id = 1").fetchone()[0]
            row = db.execute(f"""
                SELECT pins.key, created, closed FROM pins
                LEFT JOIN pin_group_members AS m ON pins.key = m.pin_key
                WHERE COALESCE(m.group_key, ?) = ? AND closed IS NOT NULL
                ORDER BY {order} DESC, closed DESC, pins.key DESC LIMIT 1
            """, (DEFAULT_PIN_GROUP, group_key)).fetchone()
        return PinRecord(*row) if row else None

    @staticmethod
    def _clear(db, group_key: str) -> tuple[str, ...]:
        keys = tuple(row[0] for row in db.execute("""
            SELECT pin_key FROM pin_group_members WHERE group_key = ?
            UNION
            SELECT pins.key FROM pins LEFT JOIN pin_group_members AS m ON pins.key = m.pin_key
            WHERE m.pin_key IS NULL AND ? = ?
        """, (group_key, group_key, DEFAULT_PIN_GROUP)))
        db.executemany("INSERT OR IGNORE INTO discarded_pin_keys VALUES (?)", ((key,) for key in keys))
        db.executemany("DELETE FROM pins WHERE key = ?", ((key,) for key in keys))
        db.execute("DELETE FROM pin_group_members WHERE group_key = ?", (group_key,))
        return keys

    def clear_group(self, key: str) -> tuple[str, ...]:
        """Discard both live and closed keys. The controller closes returned live windows."""
        with self.history._connect() as db:
            db.execute("BEGIN IMMEDIATE")
            self._validate_group(db, key)
            return self._clear(db, key)

    def delete(self, key: str, *, move_to: str | None = None) -> tuple[str, ...]:
        if key == DEFAULT_PIN_GROUP or key == move_to:
            raise ValueError("无法删除默认贴图组或将贴图移至待删除组")
        with self.history._connect() as db:
            db.execute("BEGIN IMMEDIATE")
            self._validate_group(db, key)
            discarded = ()
            if move_to is None:
                discarded = self._clear(db, key)
            else:
                self._validate_group(db, move_to)
                db.execute("UPDATE pin_group_members SET group_key = ? WHERE group_key = ?", (move_to, key))
            db.execute("UPDATE pin_group_active SET group_key = ? WHERE group_key = ?",
                       (move_to or DEFAULT_PIN_GROUP, key))
            db.execute("DELETE FROM pin_groups WHERE key = ?", (key,))
        return discarded


def dispatch_pin_group_action(token: str, groups: PinGroupStore) -> str | None:
    """Handle the pin-group action tokens exposed to the custom dispatcher."""
    if token == "pin_group_next":
        return groups.cycle()
    if token == "pin_group_previous":
        return groups.cycle(-1)
    prefix = "pin_group_activate:"
    if token.startswith(prefix):
        return groups.activate(token[len(prefix):])
    return None
