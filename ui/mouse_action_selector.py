"""Compound modifier + mouse trigger selector matching `PdConf::ConfWidgetMouseAction`."""
from __future__ import annotations

from typing import Sequence

from PySide6.QtCore import QSignalBlocker, Qt, Signal
from PySide6.QtGui import QColor, QPalette
from PySide6.QtWidgets import QComboBox, QHBoxLayout, QLabel, QWidget

from core.mouse_actions import (
    MOUSE_MODIFIER_CHOICES,
    TRIGGER_LEFT_CLICK,
    TRIGGER_NONE,
    MouseActionKind,
    are_mouse_actions_conflicting,
    format_mouse_action_label,
    split_mouse_action,
    trigger_choices_for_kind,
)
from ui.settings_flags import SettingsFlagsCombo


class MouseActionSelector(QWidget):
    """Independent clean-room widget for `addConfMouseAction` (`0x18000dde0` / `0x18000f230`)."""

    valueChanged = Signal(int)

    def __init__(
        self,
        kind: MouseActionKind | int,
        value: int = 0,
        *,
        action_title: str = "",
        modifier_required: bool = False,
        parent: QWidget | None = None,
    ):
        super().__init__(parent)
        self.kind = MouseActionKind(int(kind))
        self.action_title = action_title
        self.modifier_required = bool(modifier_required)
        self._peers: list[MouseActionSelector] = []
        self._committed_value = 0

        layout = QHBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(6)

        init_mods, init_trigger = split_mouse_action(value)
        self.modifiers_combo = SettingsFlagsCombo(MOUSE_MODIFIER_CHOICES, init_mods, self)
        self.modifiers_combo.setProperty("settingsInternalControl", True)
        self.modifiers_combo.combo.setMinimumContentsLength(8)
        self.modifiers_combo.setFixedWidth(116)
        layout.addWidget(self.modifiers_combo)

        self.plus_label = QLabel("+", self)
        self.plus_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        layout.addWidget(self.plus_label)

        self.trigger_combo = QComboBox(self)
        self.trigger_combo.setProperty("settingsInternalControl", True)
        for label, code in trigger_choices_for_kind(self.kind):
            self.trigger_combo.addItem(label, code)
        self.trigger_combo.setFixedWidth(134)
        layout.addWidget(self.trigger_combo)

        self.status_label = QLabel("", self)
        self.status_label.setObjectName("mouseActionStatus")
        self.status_label.setFixedWidth(22)
        self.status_label.setAlignment(Qt.AlignmentFlag.AlignCenter)
        font = self.status_label.font()
        font.setPixelSize(13)
        font.setBold(True)
        self.status_label.setFont(font)
        self._badge_cache: tuple[str, str] | None = None
        layout.addWidget(self.status_label)
        layout.addStretch()

        self._apply_ui_value(value)
        self.modifiers_combo.valueChanged.connect(self._on_ui_changed)
        self.trigger_combo.currentIndexChanged.connect(self._on_ui_changed)

    def set_peers(self, peers: Sequence[MouseActionSelector], *, refresh: bool = True) -> None:
        self._peers = list(peers)
        if refresh:
            self.refresh_conflict_state()

    def _apply_ui_value(self, value: int) -> None:
        raw = int(value)
        mods, trigger = split_mouse_action(raw)
        if trigger == TRIGGER_NONE:
            mods = 0
            raw = 0
        with QSignalBlocker(self.modifiers_combo), QSignalBlocker(self.trigger_combo):
            self.modifiers_combo.setValue(mods)
            idx = self.trigger_combo.findData(trigger)
            self.trigger_combo.setCurrentIndex(max(0, idx))
        if not self._is_invalid_raw(raw):
            self._committed_value = raw
        self.refresh_conflict_state()

    def raw_value(self) -> int:
        trigger = int(self.trigger_combo.currentData() or 0)
        if trigger == TRIGGER_NONE:
            return TRIGGER_NONE
        return int(self.modifiers_combo.value()) | trigger

    def _is_invalid_raw(self, raw: int) -> bool:
        trigger = raw & 0xFFFF
        if trigger == TRIGGER_NONE:
            return False
        if raw == TRIGGER_LEFT_CLICK:
            return True
        if self.modifier_required and (raw & ~0xFFFF) == 0:
            return True
        return False

    def value(self) -> int:
        return int(self._committed_value)

    def setValue(self, value: int) -> None:
        self._apply_ui_value(value)

    def state_kind(self) -> str:
        return str(self.status_label.property("statusKind") or "none")

    def _set_status_badge(self, kind: str, glyph: str, color: str, tip: str) -> None:
        if self._badge_cache == (kind, tip):
            return
        self._badge_cache = (kind, tip)
        self.status_label.setProperty("statusKind", kind)
        self.status_label.setText(glyph)
        pal = self.status_label.palette()
        pal.setColor(QPalette.ColorRole.WindowText, QColor(color))
        self.status_label.setPalette(pal)
        self.status_label.setToolTip(tip)
        self.setToolTip(tip)

    def refresh_conflict_state(self) -> None:
        raw = self.raw_value()
        trigger = raw & 0xFFFF
        if trigger == TRIGGER_NONE:
            self._set_status_badge("none", "○", "#999999", "未设置")
            return
        if self.modifier_required and (raw & ~0xFFFF) == 0:
            self._set_status_badge("error", "!", "#d93025", "必须同时设置辅助修饰键")
            return
        if raw == TRIGGER_LEFT_CLICK:
            self._set_status_badge("error", "!", "#d93025", "不能单独设置鼠标左键单击")
            return
        conflicts = [
            peer.action_title or "其他动作"
            for peer in self._peers
            if peer is not self and are_mouse_actions_conflicting(raw, peer.raw_value())
        ]
        if conflicts:
            joined = "、".join(conflicts)
            self._set_status_badge("conflict", "⚠", "#e37400", f"与「{joined}」冲突")
            return
        self._set_status_badge("ok", "✓", "#1e8e3e", format_mouse_action_label(raw))

    def refresh_all_conflict_states(self) -> None:
        targets = self._peers if self._peers else [self]
        for selector in targets:
            selector.refresh_conflict_state()

    def _on_ui_changed(self, *_) -> None:
        raw = self.raw_value()
        changed_commit = False
        if not self._is_invalid_raw(raw) and raw != self._committed_value:
            self._committed_value = raw
            changed_commit = True
        self.refresh_all_conflict_states()
        if changed_commit:
            self.valueChanged.emit(self._committed_value)
