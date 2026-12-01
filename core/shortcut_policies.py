"""Shortcut & synthetic keystroke macro policies (#103, #104, #126).

Grounded in `docs/research/shortcuts-clipboard-macros-settings.md`:
- `#103` `disableOnGameFullScreen` (`0x14062bf81`, `qxtglobalshortcut.dll` `0x1800031f0`/`0x1800034e0`,
  `PixSystemUtils.dll::IsInGameMode` `0x180010eb0`): polls `SHQueryUserNotificationState` every `8000 ms`
  for `QUNS_RUNNING_D3D_FULL_SCREEN == 3`.
- `#104` `MixingKeypadMainKeyboard` (`0x14062c539`, `0x140009350`): normalizes `Qt::KeypadModifier` (`0x20000000`),
  `Key_Enter <-> Key_Return`, and `Key_Plus <-> Key_Equal` when enabled; isolates keypad events when disabled.
- `#126` `IgnoreCopyMacros` (`0x14062c0b4`, `PixSyntheticEventFilter::eventFilter` `0x140107820`): filters synthetic
  `Ctrl+C` keystrokes arriving within `<= 300 ms` (`< 0x12d`) of `MouseButtonRelease` with `|t_c - t_ctrl| <= 100 ms` (`< 0x65`).
"""
from __future__ import annotations

import ctypes
import logging
import os
import time
from typing import Callable

from PySide6.QtCore import QEvent, QKeyCombination, QObject, Qt
from PySide6.QtGui import QKeySequence

log = logging.getLogger("pixelpin.shortcuts")

QUNS_RUNNING_D3D_FULL_SCREEN = 3
GAME_MODE_POLL_INTERVAL_MS = 8000
SYNTHETIC_RELEASE_WINDOW_MS = 300
SYNTHETIC_CTRL_C_DELTA_MS = 100
MODIFIER_KEY_NAMES = {
    Qt.Key.Key_Control: "Ctrl",
    Qt.Key.Key_Alt: "Alt",
    Qt.Key.Key_Shift: "Shift",
    Qt.Key.Key_Meta: "Meta",
}
_SHIFTED_NUMBER_KEYS = dict(zip(map(ord, ")!@#$%^&*("), map(ord, "0123456789")))


def is_d3d_fullscreen_game_running() -> bool:
    """Return True when `shell32.SHQueryUserNotificationState` reports `QUNS_RUNNING_D3D_FULL_SCREEN` (`3`)."""
    if os.name != "nt":
        return False
    try:
        shell32 = getattr(ctypes, "windll", None)
        if shell32 is None or not hasattr(shell32, "shell32"):
            return False
        state = ctypes.c_int(0)
        hr = int(shell32.shell32.SHQueryUserNotificationState(ctypes.byref(state)))
        return hr == 0 and state.value == QUNS_RUNNING_D3D_FULL_SCREEN
    except (AttributeError, OSError, ValueError):
        return False


def normalize_builtin_key_event(
    key: int | Qt.Key,
    modifiers: Qt.KeyboardModifier,
    *,
    mix_keypad: bool = True,
) -> tuple[int, Qt.KeyboardModifier, bool]:
    """Normalize or block numpad key events for built-in window shortcuts (REA `0x140009350`).

    Returns `(normalized_key, normalized_modifiers, blocked_by_keypad_isolation)`.
    """
    raw_key = int(key)
    has_keypad = bool(modifiers & Qt.KeyboardModifier.KeypadModifier)
    stripped_mods = modifiers & ~Qt.KeyboardModifier.KeypadModifier

    if not mix_keypad:
        if has_keypad or raw_key == int(Qt.Key.Key_Enter):
            return (raw_key, modifiers, True)
        return (raw_key, stripped_mods, False)

    if has_keypad or raw_key == int(Qt.Key.Key_Enter):
        if raw_key == int(Qt.Key.Key_Enter):
            return (int(Qt.Key.Key_Return), stripped_mods, False)
        if raw_key == int(Qt.Key.Key_Plus) and not (stripped_mods & Qt.KeyboardModifier.ShiftModifier):
            return (int(Qt.Key.Key_Equal), stripped_mods, False)
    return (raw_key, stripped_mods, False)


def portable_shortcut_from_event(key, modifiers, *, mix_keypad=True) -> str:
    key, modifiers, blocked = normalize_builtin_key_event(key, modifiers, mix_keypad=mix_keypad)
    if blocked or key in (0, Qt.Key.Key_unknown):
        return ""
    if key in MODIFIER_KEY_NAMES:
        return MODIFIER_KEY_NAMES[key]
    if modifiers & Qt.KeyboardModifier.ShiftModifier:
        key = _SHIFTED_NUMBER_KEYS.get(key, key)
    return QKeySequence(QKeyCombination(modifiers, Qt.Key(key))).toString(
        QKeySequence.SequenceFormat.PortableText
    )


def _default_clock_ms() -> int:
    return int(time.monotonic() * 1000)


class SyntheticCopyMacroFilter(QObject):
    """Application-level event filter matching `PixSyntheticEventFilter::eventFilter` (`0x140107820`)."""

    def __init__(
        self,
        parent: QObject | None = None,
        *,
        enabled: bool = True,
        clock_ms: Callable[[], int] = _default_clock_ms,
    ) -> None:
        super().__init__(parent)
        self.enabled: bool = bool(enabled)
        self._clock_ms = clock_ms
        self._last_mouse_release_ms: int = 0
        self._last_ctrl_press_ms: int = 0
        self._last_c_press_ms: int = 0
        self.filtered_count: int = 0

    def reset_timestamps(self) -> None:
        self._last_mouse_release_ms = 0
        self._last_ctrl_press_ms = 0
        self._last_c_press_ms = 0

    def eventFilter(self, watched: QObject, event: QEvent) -> bool:
        if self.enabled and event is not None:
            etype = event.type()
            if etype == QEvent.Type.MouseButtonRelease:
                self._last_mouse_release_ms = max(1, int(self._clock_ms()))
            elif etype == QEvent.Type.KeyPress:
                now_ms = max(1, int(self._clock_ms()))
                key_fn = getattr(event, "key", None)
                raw_key = int(key_fn()) if callable(key_fn) else 0
                if raw_key in (int(Qt.Key.Key_Control),):
                    self._last_ctrl_press_ms = now_ms
                elif raw_key == int(Qt.Key.Key_C):
                    self._last_c_press_ms = now_ms
                    mod_fn = getattr(event, "modifiers", None)
                    mods = mod_fn() if callable(mod_fn) else Qt.KeyboardModifier.NoModifier
                    rel_ms = self._last_mouse_release_ms
                    ctrl_ms = self._last_ctrl_press_ms
                    if (
                        bool(mods & Qt.KeyboardModifier.ControlModifier)
                        and rel_ms > 0
                        and ctrl_ms > 0
                        and 0 <= (now_ms - rel_ms) <= SYNTHETIC_RELEASE_WINDOW_MS
                        and 0 <= (ctrl_ms - rel_ms) <= SYNTHETIC_RELEASE_WINDOW_MS
                        and abs(now_ms - ctrl_ms) <= SYNTHETIC_CTRL_C_DELTA_MS
                    ):
                        self.filtered_count += 1
                        log.warning(
                            "[SyntheticCopyMacroFilter] Synthetic Ctrl+C event detected and filtered"
                        )
                        return True
        return super().eventFilter(watched, event)
