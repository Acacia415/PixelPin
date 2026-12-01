"""Clean-room Pin multi-selection manager (`0x1400ae520`) and outward content drag helpers (`0x1400d9b40`)."""
from __future__ import annotations

import json
from pathlib import Path
import time
import weakref

from shiboken6 import isValid

from PySide6.QtCore import QObject, QPoint, QPointF, QRect, QUrl, Qt, Signal
from PySide6.QtGui import QColor, QImage, QPainter, QPixmap, QPolygonF
from PySide6.QtWidgets import QApplication, QWidget

from core.pin_lock import PinLockType
from utils.settings import data_directory

MAX_DRAG_PREVIEW_SIDE = 256
DRAG_PREVIEW_OPACITY = 0.8
MULTI_SELECT_BADGE_SIZE = 28.0


def load_multi_select_close_dont_ask() -> bool:
    """Read persisted `MultiSelectCloseConfirm` skip-prompt flag (`0x1400b2bd0`)."""
    path = data_directory() / "pin_ui_state.json"
    try:
        if not path.exists() or path.stat().st_size > 16384:
            return False
        raw = json.loads(path.read_text(encoding="utf-8"))
        if isinstance(raw, dict):
            return bool(raw.get("multi_select_close_dont_ask", False))
    except (OSError, ValueError, TypeError):
        pass
    return False


def save_multi_select_close_dont_ask(dont_ask: bool) -> None:
    """Persist `MultiSelectCloseConfirm` skip-prompt flag (`0x1400b2bd0`)."""
    path = data_directory() / "pin_ui_state.json"
    current: dict[str, object] = {}
    try:
        if path.exists() and path.stat().st_size <= 16384:
            loaded = json.loads(path.read_text(encoding="utf-8"))
            if isinstance(loaded, dict):
                current = dict(loaded)
    except (OSError, ValueError, TypeError):
        current = {}
    current["multi_select_close_dont_ask"] = bool(dont_ask)
    tmp = path.with_suffix(".json.tmp")
    try:
        tmp.write_text(json.dumps(current, ensure_ascii=False), encoding="utf-8")
        tmp.replace(path)
    except OSError:
        pass


def build_drag_preview_pixmap(image: QImage) -> QPixmap:
    """Build drag preview pixmap (`<= 256` side, `0.8` opacity when scaled, `0x1400d9b40`)."""
    src = QPixmap.fromImage(image)
    w = src.width()
    h = src.height()
    if w <= 0 or h <= 0:
        return src
    if w <= MAX_DRAG_PREVIEW_SIDE and h <= MAX_DRAG_PREVIEW_SIDE:
        return src
    if w > MAX_DRAG_PREVIEW_SIDE:
        h = max(1, (h * MAX_DRAG_PREVIEW_SIDE) // w)
        w = MAX_DRAG_PREVIEW_SIDE
    if h > MAX_DRAG_PREVIEW_SIDE:
        w = max(1, (w * MAX_DRAG_PREVIEW_SIDE) // h)
        h = MAX_DRAG_PREVIEW_SIDE
    canvas = QPixmap(w, h)
    canvas.fill(Qt.GlobalColor.transparent)
    painter = QPainter(canvas)
    try:
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)
        painter.setOpacity(DRAG_PREVIEW_OPACITY)
        painter.drawPixmap(QRect(0, 0, w, h), src)
    finally:
        painter.end()
    return canvas


def write_drag_export_temp_png(image: QImage, *, digest_hex: str = "") -> Path | None:
    """Write exported image into D-drive `data_directory() / 'drag-export'` for `QMimeData.setUrls`."""
    try:
        folder = data_directory() / "drag-export"
        folder.mkdir(parents=True, exist_ok=True)
        tag = digest_hex[:12] if digest_hex else "pin"
        target = folder / f"PixelPin_drag_{tag}.png"
        if image.save(str(target), "PNG"):
            return target
    except OSError:
        pass
    return None


def multi_select_badge_polygon(right: float, top: float, width: float, height: float) -> QPolygonF:
    """Build top-right right-triangle badge polygon (`[(0,0), (-S,0), (0,S)]` at top-right, `0x1400bd450`)."""
    span = min(MULTI_SELECT_BADGE_SIZE, max(6.0, width * 0.4), max(6.0, height * 0.4))
    return QPolygonF(
        [
            QPointF(right, top),
            QPointF(right - span, top),
            QPointF(right, top + span),
        ]
    )


class PinMultiSelectManager(QObject):
    """Coordinator for multi-selected `PinWindow` instances (`PinMutilSelect` at `0x1400ae520`)."""

    selection_changed = Signal()

    def __init__(self, parent: QObject | None = None) -> None:
        super().__init__(parent)
        self._selected: list[QWidget] = []
        self._last_active_ref: weakref.ReferenceType[QWidget] | None = None
        self._drag_active: bool = False
        self._drag_leader: QWidget | None = None
        self._drag_start_global: QPointF = QPointF()
        self._drag_initial_positions: dict[QWidget, QPoint] = {}
        self._recent_click_clear: tuple[float, QWidget, list[QWidget]] | None = None

    def _prune_dead(self) -> None:
        alive = [
            pin
            for pin in self._selected
            if isValid(pin) and not getattr(pin, "_closed", False)
        ]
        if len(alive) != len(self._selected):
            self._selected = alive

    @property
    def selected_pins(self) -> tuple[QWidget, ...]:
        self._prune_dead()
        return tuple(self._selected)

    def count(self) -> int:
        self._prune_dead()
        return len(self._selected)

    def is_selected(self, pin: QWidget | None) -> bool:
        if pin is None:
            return False
        self._prune_dead()
        return pin in self._selected

    def is_in_active_group(self, pin: QWidget | None) -> bool:
        """Return True when `pin` is selected and at least 2 pins are selected (`> 1` gate in `0x1400d8da0` / `0x1400c0cd0`)."""
        return self.is_selected(pin) and len(self._selected) >= 2

    def last_active_pin(self) -> QWidget | None:
        if self._last_active_ref is None:
            return None
        pin = self._last_active_ref()
        if pin is None or not isValid(pin) or getattr(pin, "_closed", False):
            self._last_active_ref = None
            return None
        return pin

    def record_active_pin(self, pin: QWidget | None, *, holding_multi_modifier: bool = False) -> None:
        """Track most recently activated visible pin (`0x1400dcc30`)."""
        if pin is None or not isValid(pin) or getattr(pin, "_closed", False):
            return
        prev = self.last_active_pin()
        if (
            holding_multi_modifier
            and len(self._selected) == 0
            and prev is not None
            and prev.isVisible()
            and not prev.isMinimized()
        ):
            return
        self._last_active_ref = weakref.ref(pin)

    def _set_pin_visual_flag(self, pin: QWidget, selected: bool) -> None:
        if not isValid(pin):
            return
        setattr(pin, "multi_selected", bool(selected))
        pin.update()

    def add_pin(self, pin: QWidget) -> bool:
        if pin is None or not isValid(pin) or getattr(pin, "_closed", False):
            return False
        self._prune_dead()
        if pin in self._selected:
            return False
        self._selected.append(pin)
        self._set_pin_visual_flag(pin, True)
        self.selection_changed.emit()
        return True

    def remove_pin(self, pin: QWidget) -> bool:
        self._prune_dead()
        if pin not in self._selected:
            return False
        self._selected.remove(pin)
        self._drag_initial_positions.pop(pin, None)
        if self._drag_leader is pin:
            self.end_group_drag()
        self._set_pin_visual_flag(pin, False)
        self.selection_changed.emit()
        return True

    def toggle_pin(self, pin: QWidget) -> bool:
        """Toggle `pin` in multi-selection; auto-include `last_active_pin` on first multi-select (`0x1400ae920`)."""
        if pin is None or not isValid(pin) or getattr(pin, "_closed", False):
            return False
        self._prune_dead()
        if not self._selected:
            prev = self.last_active_pin()
            if (
                prev is not None
                and prev is not pin
                and prev.isVisible()
                and not prev.isMinimized()
            ):
                self._selected.append(prev)
                self._set_pin_visual_flag(prev, True)

        if pin in self._selected:
            self._selected.remove(pin)
            self._set_pin_visual_flag(pin, False)
            now_selected = False
        else:
            self._selected.append(pin)
            self._set_pin_visual_flag(pin, True)
            now_selected = True

        self._last_active_ref = weakref.ref(pin)
        self.selection_changed.emit()
        return now_selected

    def clear_selection(self) -> bool:
        """Clear all multi-selected pins (`0x1400ae760`)."""
        self._recent_click_clear = None
        self._prune_dead()
        self.end_group_drag()
        if not self._selected:
            return False
        old = list(self._selected)
        self._selected.clear()
        for pin in old:
            self._set_pin_visual_flag(pin, False)
        self.selection_changed.emit()
        return True

    def clear_selection_from_single_click(self, clicked_pin: QWidget) -> bool:
        """Clear multi-selection on plain release, caching a brief snapshot for immediate double-click (`0x1400dc510`)."""
        self._prune_dead()
        was_member = clicked_pin in self._selected and len(self._selected) >= 2
        snapshot = list(self._selected) if was_member else []
        cleared = self.clear_selection()
        if cleared and was_member:
            self._recent_click_clear = (time.monotonic(), clicked_pin, snapshot)
        return cleared

    def restore_recent_click_clear_if_matching(self, clicked_pin: QWidget) -> bool:
        """Restore multi-selection if a double-click immediately followed the first click's release on the same pin."""
        record = self._recent_click_clear
        self._recent_click_clear = None
        if record is None or self._selected:
            return False
        cleared_at, owner, pins = record
        if owner is not clicked_pin:
            return False
        app = QApplication.instance()
        interval_sec = (app.doubleClickInterval() if app is not None else 500) / 1000.0
        if time.monotonic() - cleared_at > max(0.25, interval_sec):
            return False
        alive = [p for p in pins if isValid(p) and not getattr(p, "_closed", False)]
        if len(alive) < 2:
            return False
        self._selected = alive
        for p in alive:
            self._set_pin_visual_flag(p, True)
        self.selection_changed.emit()
        return True

    def start_group_drag(self, leader: QWidget, start_global: QPointF) -> bool:
        """Record initial positions of all selected pins when dragging a selected pin (`0x1400d8da0`)."""
        if not self.is_in_active_group(leader):
            self.end_group_drag()
            return False
        self._drag_active = True
        self._drag_leader = leader
        self._drag_start_global = QPointF(start_global)
        self._drag_initial_positions = {
            pin: QPoint(pin.pos())
            for pin in self._selected
            if isValid(pin) and not getattr(pin, "_closed", False)
        }
        return True

    def update_group_drag(self, leader: QWidget, current_global: QPointF) -> None:
        """Move peer selected pins by identical global delta `(dx, dy)` (`0x1400d9140`)."""
        if not self._drag_active or self._drag_leader is not leader:
            return
        dx = round(current_global.x() - self._drag_start_global.x())
        dy = round(current_global.y() - self._drag_start_global.y())
        for pin, start_pos in list(self._drag_initial_positions.items()):
            if pin is leader or not isValid(pin) or getattr(pin, "_closed", False):
                continue
            if hasattr(pin, "is_lock_prohibited") and pin.is_lock_prohibited(PinLockType.DISABLE_MOVE):
                continue
            target = QPoint(start_pos.x() + dx, start_pos.y() + dy)
            if pin.pos() != target:
                if getattr(pin, "thumbnail_mode", False):
                    setattr(pin, "_thumb_moved", True)
                pin.move(target)

    def end_group_drag(self) -> None:
        self._drag_active = False
        self._drag_leader = None
        self._drag_initial_positions.clear()

    def propagate_opacity_delta(self, leader: QWidget, delta_opacity: float) -> None:
        """Apply identical opacity delta to peer selected pins (`0x1400de730`)."""
        if not self.is_in_active_group(leader):
            return
        for pin in list(self._selected):
            if pin is leader or not isValid(pin) or getattr(pin, "_closed", False):
                continue
            if hasattr(pin, "is_lock_prohibited") and pin.is_lock_prohibited(PinLockType.DISABLE_MOVE):
                continue
            pin.set_opacity(pin.opacity + delta_opacity)

    def propagate_zoom_delta(self, leader: QWidget, delta_zoom: float) -> None:
        """Apply identical zoom delta around each peer pin's content center (`0x1400b2730`)."""
        if not self.is_in_active_group(leader):
            return
        for pin in list(self._selected):
            if pin is leader or not isValid(pin) or getattr(pin, "_closed", False):
                continue
            if hasattr(pin, "is_lock_prohibited") and pin.is_lock_prohibited(PinLockType.DISABLE_MOVE):
                continue
            if getattr(pin, "thumbnail_mode", False) and not getattr(
                pin.preferences, "pin_wheel_zoom_in_thumbnail", False
            ):
                continue
            pin.set_zoom(pin.zoom + delta_zoom, pin.content_rect().center())


_DEFAULT_MANAGER: PinMultiSelectManager | None = None


def default_multi_select_manager() -> PinMultiSelectManager:
    """Return process-level default `PinMultiSelectManager` singleton (`0x1400ae520`)."""
    global _DEFAULT_MANAGER
    if _DEFAULT_MANAGER is None or not isValid(_DEFAULT_MANAGER):
        _DEFAULT_MANAGER = PinMultiSelectManager()
    return _DEFAULT_MANAGER
