"""RegisterHotKey integrates with Qt's message loop without a polling keyboard hook."""
from __future__ import annotations

import ctypes
from ctypes import wintypes
from dataclasses import dataclass

from PySide6.QtCore import QAbstractNativeEventFilter, QObject, QTimer, Signal

from core.shortcut_policies import GAME_MODE_POLL_INTERVAL_MS, is_d3d_fullscreen_game_running
from core.windows import user32

_MODIFIERS = {"ALT": 1, "CTRL": 2, "CONTROL": 2, "SHIFT": 4}
_NAMED_KEYS = {
    "BACKSPACE": 0x08, "TAB": 0x09, "ENTER": 0x0D, "RETURN": 0x0D,
    "SPACE": 0x20, "PGUP": 0x21, "PGDOWN": 0x22, "END": 0x23,
    "HOME": 0x24, "LEFT": 0x25, "UP": 0x26, "RIGHT": 0x27, "DOWN": 0x28,
    "INSERT": 0x2D, "INS": 0x2D, "DELETE": 0x2E, "DEL": 0x2E,
}


@dataclass(frozen=True)
class Hotkey:
    modifiers: int
    key: int

    @classmethod
    def parse(cls, text):
        parts = [part.strip().upper() for part in text.split("+")]
        modifiers = 0
        for part in parts[:-1]:
            if part not in _MODIFIERS:
                raise ValueError("快捷键修饰键只支持 Ctrl、Alt、Shift")
            modifiers |= _MODIFIERS[part]
        key = parts[-1]
        if key in ("ESC", "ESCAPE"):
            raise ValueError("Esc 只用于窗口内退出，不能注册为全局快捷键")
        if key.startswith("F") and key[1:].isdigit() and 1 <= int(key[1:]) <= 24:
            number = int(key[1:])
            if number == 12:
                raise ValueError("F12 是 Windows 调试器保留键")
            return cls(modifiers, 0x70 + number - 1)
        if len(key) == 1 and key.isascii() and key.isalnum() and modifiers:
            return cls(modifiers, ord(key))
        if modifiers and key in _NAMED_KEYS:
            return cls(modifiers, _NAMED_KEYS[key])
        raise ValueError("请使用 F1～F24（F12 除外）或带修饰键的字母、数字及导航键")


class _NativeFilter(QAbstractNativeEventFilter):
    def __init__(self, handler):
        super().__init__()
        self.handler = handler

    def nativeEventFilter(self, event_type, message):
        if bytes(event_type) in (b"windows_generic_MSG", b"windows_dispatcher_MSG"):
            msg = wintypes.MSG.from_address(int(message))
            if msg.message == 0x0312 and int(msg.wParam) in self.handler.registered:
                self.handler.dispatch_registered(int(msg.wParam))
                return True, 0
        return False, 0


class HotkeyManager(QObject):
    activated = Signal(str)
    game_mode_changed = Signal(bool)

    def __init__(self, app, *, game_detector=is_d3d_fullscreen_game_running):
        super().__init__(app)
        self.app = app
        self._game_detector = game_detector
        self._disable_in_game = False
        self._in_game_mode = False
        self._last_config: tuple[str, str, str, bool, str] | None = None
        self._game_timer = QTimer(self)
        self._game_timer.setInterval(GAME_MODE_POLL_INTERVAL_MS)
        self._game_timer.timeout.connect(self.check_game_mode_status)
        self.registered = {}
        self.status = {}
        self.filter = _NativeFilter(self)
        app.installNativeEventFilter(self.filter)

    @property
    def in_game_mode(self) -> bool:
        return self._in_game_mode

    def prepare_game_mode_flag(self, enabled: bool) -> None:
        self._disable_in_game = bool(enabled)
        if not self._disable_in_game:
            self._game_timer.stop()
            self._in_game_mode = False

    def set_game_mode_disable(self, enabled: bool) -> bool:
        """Enable/disable `8000 ms` D3D full-screen game check (`0x1800031f0`)."""
        enabled = bool(enabled)
        self._disable_in_game = enabled
        if enabled:
            self._game_timer.start(GAME_MODE_POLL_INTERVAL_MS)
            return self.check_game_mode_status()
        self._game_timer.stop()
        if self._in_game_mode:
            self._in_game_mode = False
            if self._last_config is not None:
                self.configure(*self._last_config)
            self.game_mode_changed.emit(False)
            return True
        return False

    def check_game_mode_status(self) -> bool:
        """Poll `IsInGameMode` and dynamically suspend/restore registered hotkeys (`0x1800034e0`)."""
        if not self._disable_in_game:
            return False
        detected = bool(self._game_detector())
        if detected != self._in_game_mode:
            self._in_game_mode = detected
            if self._last_config is not None:
                self.configure(*self._last_config)
            self.game_mode_changed.emit(detected)
            return True
        return False

    def configure_settings(self, settings):
        self.prepare_game_mode_flag(settings.shortcuts_disable_fullscreen_game)
        return self.configure(
            settings.capture_hotkey, settings.pin_hotkey, settings.translate_hotkey,
            settings.shortcuts_disabled, settings.global_shortcut_actions,
        )

    def dispatch_registered(self, identifier: int):
        action = self.registered[identifier]
        focus = self.app.focusWidget()
        receiver = getattr(focus, "accept_registered_hotkey", None)
        if callable(receiver):
            receiver(self.status[action]["key"])
        else:
            self.activated.emit(action)

    def configure(self, capture, pin, translate="", disabled=False, actions=""):
        from core.custom_actions import global_action_bindings

        translate = translate or ""
        labels = global_action_bindings(capture, pin, translate, actions)
        parsed = {action: Hotkey.parse(label) for action, label in labels.items()}
        self._last_config = (capture, pin, translate, bool(disabled), actions)

        self.unregister()
        self.status = {}
        if disabled:
            for action, label in labels.items():
                self.status[action] = {"key": label, "registered": False, "disabled": True, "error": 0}
            return self.status

        if self._disable_in_game:
            self._in_game_mode = bool(self._game_detector())
            if not self._game_timer.isActive():
                self._game_timer.start(GAME_MODE_POLL_INTERVAL_MS)
        else:
            self._in_game_mode = False

        if self._in_game_mode:
            for action, label in labels.items():
                self.status[action] = {
                    "key": label,
                    "registered": False,
                    "disabled": True,
                    "game_suspended": True,
                    "error": 0,
                }
            return self.status

        for identifier, (action, hotkey) in enumerate(parsed.items(), start=0x4A01):
            ok = bool(user32 and user32.RegisterHotKey(None, identifier,
                                                      hotkey.modifiers | 0x4000, hotkey.key))
            if ok:
                self.registered[identifier] = action
            self.status[action] = {"key": labels[action], "registered": ok,
                                   "error": 0 if ok else ctypes.get_last_error()}
        return self.status

    def unregister(self):
        for identifier in self.registered:
            user32.UnregisterHotKey(None, identifier)
        self.registered.clear()

    def shutdown(self):
        self._game_timer.stop()
        self.unregister()
        self.app.removeNativeEventFilter(self.filter)
