"""Offline tests for `disableOnGameFullScreen` (#103), `MixingKeypadMainKeyboard` (#104) & `IgnoreCopyMacros` (#126)."""
from __future__ import annotations

import ctypes
from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import MagicMock, patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPoint, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.hotkeys import HotkeyManager
from core.settings_transfer import export_settings, import_settings
from core.shortcut_policies import (
    GAME_MODE_POLL_INTERVAL_MS,
    QUNS_RUNNING_D3D_FULL_SCREEN,
    SyntheticCopyMacroFilter,
    is_d3d_fullscreen_game_running,
    normalize_builtin_key_event,
)
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class ShortcutsAndClipboardMacrosTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="sc-macro-")
        self.root = Path(self._tmp.name).resolve()
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env.start()
        self.sessions: list[CaptureSession] = []
        self.pins: list[PinWindow] = []
        self.dialogs: list[SettingsDialog] = []

    def tearDown(self):
        for s in self.sessions:
            s.dispose()
        for p in self.pins:
            p.close()
            p.deleteLater()
        for dlg in self.dialogs:
            dlg.close_for_shutdown()
            dlg.deleteLater()
        self.app.processEvents()
        self._env.stop()
        self._tmp.cleanup()

    def _make_session(self, preferences: Settings | None = None):
        prefs = preferences or Settings()
        geometry = self.app.primaryScreen().geometry()
        image = QImage(geometry.size(), QImage.Format.Format_ARGB32)
        image.fill(QColor("#1e293b"))
        mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, image.width(), image.height()),
            PixelRect(geometry.x(), geometry.y(), image.width(), image.height()),
            1.0,
        )
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(mapping, image, "synthetic")],
                10_000_000,
                detector=None,
                preferences=prefs,
            )
            self.sessions.append(session)
            session.selection = PixelRect(80, 80, 240, 180)
            session.show()
            session.timer.stop()
            session.show_selection_tools()
            self.app.processEvents()
        return session, session.windows[0]

    def test_defaults_validation_and_transfer_roundtrip(self):
        defaults_json = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertIs(defaults_json["shortcuts_disable_fullscreen_game"], False)
        self.assertIs(defaults_json["shortcuts_mix_keypad"], True)
        self.assertIs(defaults_json["ignore_copy_macros"], True)

        s = Settings()
        self.assertIs(s.shortcuts_disable_fullscreen_game, False)
        self.assertIs(s.shortcuts_mix_keypad, True)
        self.assertIs(s.ignore_copy_macros, True)
        s.validate()

        for bad in (
            {"shortcuts_disable_fullscreen_game": 1},
            {"shortcuts_mix_keypad": "true"},
            {"ignore_copy_macros": 0},
        ):
            with self.assertRaises(ValueError):
                replace(s, **bad).validate()

        exported = self.root / "sc_profile.json"
        custom = replace(
            s,
            shortcuts_disable_fullscreen_game=True,
            shortcuts_mix_keypad=False,
            ignore_copy_macros=False,
        )
        export_settings(custom, exported)
        restored = import_settings(exported, s)
        self.assertIs(restored.shortcuts_disable_fullscreen_game, True)
        self.assertIs(restored.shortcuts_mix_keypad, False)
        self.assertIs(restored.ignore_copy_macros, False)

    def test_shqueryusernotificationstate_and_hotkey_game_mode_suspension(self):
        def _fake_query(state_val: int, hr: int = 0):
            def _impl(ptr):
                ctypes.cast(ptr, ctypes.POINTER(ctypes.c_int))[0] = state_val
                return hr

            return _impl

        with patch("ctypes.windll.shell32.SHQueryUserNotificationState", side_effect=_fake_query(QUNS_RUNNING_D3D_FULL_SCREEN, 0)):
            self.assertTrue(is_d3d_fullscreen_game_running())
        with patch("ctypes.windll.shell32.SHQueryUserNotificationState", side_effect=_fake_query(5, 0)):
            self.assertFalse(is_d3d_fullscreen_game_running())
        with patch("ctypes.windll.shell32.SHQueryUserNotificationState", side_effect=_fake_query(QUNS_RUNNING_D3D_FULL_SCREEN, -1)):
            self.assertFalse(is_d3d_fullscreen_game_running())

        game_flag = [False]
        fake_user32 = MagicMock()
        fake_user32.RegisterHotKey.return_value = 1
        fake_user32.UnregisterHotKey.return_value = 1

        with patch("core.hotkeys.user32", fake_user32):
            mgr = HotkeyManager(self.app, game_detector=lambda: game_flag[0])
            try:
                status = mgr.configure("F1", "F3")
                self.assertTrue(status["capture"]["registered"])
                self.assertEqual(len(mgr.registered), 2)

                # Turn on game mode check while not in game -> timer runs at 8000ms, hotkeys stay registered
                mgr.set_game_mode_disable(True)
                self.assertTrue(mgr._game_timer.isActive())
                self.assertEqual(mgr._game_timer.interval(), GAME_MODE_POLL_INTERVAL_MS)
                self.assertFalse(mgr.in_game_mode)

                # Enter D3D full-screen game -> unregisters hotkeys cleanly with game_suspended=True (no conflict error)
                game_flag[0] = True
                self.assertTrue(mgr.check_game_mode_status())
                self.assertTrue(mgr.in_game_mode)
                self.assertEqual(mgr.registered, {})
                self.assertTrue(mgr.status["capture"].get("game_suspended"))
                self.assertTrue(mgr.status["capture"].get("disabled"))

                # Exit game -> automatically re-registers hotkeys
                game_flag[0] = False
                self.assertTrue(mgr.check_game_mode_status())
                self.assertFalse(mgr.in_game_mode)
                self.assertEqual(len(mgr.registered), 2)

                # Turning off option while in game immediately restores hotkeys & stops timer
                game_flag[0] = True
                mgr.check_game_mode_status()
                self.assertEqual(mgr.registered, {})
                mgr.set_game_mode_disable(False)
                self.assertFalse(mgr._game_timer.isActive())
                self.assertEqual(len(mgr.registered), 2)
            finally:
                mgr.shutdown()

    def test_mixing_keypad_and_main_keyboard_in_overlay_and_pin(self):
        # Pure helper verification (REA 0x140009350)
        k_ret, m_ret, blk_ret = normalize_builtin_key_event(
            Qt.Key.Key_Enter, Qt.KeyboardModifier.KeypadModifier, mix_keypad=True
        )
        self.assertEqual(k_ret, int(Qt.Key.Key_Return))
        self.assertEqual(m_ret, Qt.KeyboardModifier.NoModifier)
        self.assertFalse(blk_ret)

        k_plus, _, _ = normalize_builtin_key_event(
            Qt.Key.Key_Plus, Qt.KeyboardModifier.KeypadModifier, mix_keypad=True
        )
        self.assertEqual(k_plus, int(Qt.Key.Key_Equal))

        _, _, blk_off = normalize_builtin_key_event(
            Qt.Key.Key_Enter, Qt.KeyboardModifier.KeypadModifier, mix_keypad=False
        )
        self.assertTrue(blk_off)

        # Overlay: mix_keypad=False ignores Keypad Right & Keypad Enter, accepts Main Right & Main Return
        s_iso, w_iso = self._make_session(Settings(shortcuts_mix_keypad=False))
        orig_sel = s_iso.selection
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            self.app.sendEvent(
                w_iso,
                QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Right, Qt.KeyboardModifier.KeypadModifier),
            )
            self.assertEqual(s_iso.selection, orig_sel)
            self.app.sendEvent(
                w_iso,
                QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Enter, Qt.KeyboardModifier.KeypadModifier),
            )
            self.assertTrue(s_iso.active)  # Not committed by numpad Enter!
            self.app.sendEvent(
                w_iso,
                QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Right, Qt.KeyboardModifier.NoModifier),
            )
            self.assertEqual(s_iso.selection.x, orig_sel.x + 1)

        # Overlay: mix_keypad=True accepts Keypad Right & Keypad Enter
        s_mix, w_mix = self._make_session(Settings(shortcuts_mix_keypad=True))
        committed: list[str] = []
        s_mix.completed.connect(lambda _img, _sel, act: committed.append(act))
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            self.app.sendEvent(
                w_mix,
                QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Right, Qt.KeyboardModifier.KeypadModifier),
            )
            self.assertEqual(s_mix.selection.x, 81)
            self.app.sendEvent(
                w_mix,
                QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Enter, Qt.KeyboardModifier.KeypadModifier),
            )
            self.assertEqual(committed, ["copy"])

        # PinWindow: Keypad arrow moves pin when mix_keypad=True, blocked when mix_keypad=False
        pin_img = QImage(120, 90, QImage.Format.Format_ARGB32)
        pin_img.fill(QColor("#3b82f6"))
        pin = PinWindow(
            pin_img,
            PixelRect(100, 100, 120, 90),
            preferences=Settings(shortcuts_mix_keypad=True),
        )
        self.pins.append(pin)
        pin.show()
        self.app.processEvents()
        start_x = pin.x()
        self.app.sendEvent(pin, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Right, Qt.KeyboardModifier.KeypadModifier))
        self.assertEqual(pin.x(), start_x + 1)

        pin.set_preferences(Settings(shortcuts_mix_keypad=False))
        cur_x = pin.x()
        self.app.sendEvent(pin, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Right, Qt.KeyboardModifier.KeypadModifier))
        self.assertEqual(pin.x(), cur_x)

    def test_synthetic_copy_macro_filter_blocks_post_release_macro_but_allows_human_ctrl_c(self):
        now = [1000]
        flt = SyntheticCopyMacroFilter(self.app, enabled=True, clock_ms=lambda: now[0])
        self.app.installEventFilter(flt)
        try:
            session, window = self._make_session(Settings(ignore_copy_macros=True))
            committed: list[str] = []
            session.completed.connect(lambda _img, _sel, act: committed.append(act))

            # 1) Mouse release at t=1000ms, synthetic Ctrl at t=1120ms, synthetic C at t=1150ms -> FILTERED!
            local = QPointF(150.0, 140.0)
            rel_ev = QMouseEvent(
                QEvent.Type.MouseButtonRelease,
                local,
                window.mapToGlobal(local),
                Qt.MouseButton.LeftButton,
                Qt.MouseButton.NoButton,
                Qt.KeyboardModifier.NoModifier,
            )
            with patch("ui.overlay.cursor_position", return_value=(150, 140)):
                self.app.sendEvent(window, rel_ev)
            now[0] = 1120
            self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Control, Qt.KeyboardModifier.ControlModifier))
            now[0] = 1150
            self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_C, Qt.KeyboardModifier.ControlModifier))
            self.assertEqual(flt.filtered_count, 1)
            self.assertEqual(committed, [])
            self.assertTrue(session.active)

            # 2) Human Ctrl+C at t=1600ms (> 300ms after mouse release) -> ALLOWED!
            now[0] = 1580
            self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Control, Qt.KeyboardModifier.ControlModifier))
            now[0] = 1620
            self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_C, Qt.KeyboardModifier.ControlModifier))
            self.assertEqual(flt.filtered_count, 1)
            self.assertEqual(committed, ["copy"])

            # 3) When disabled (`ignore_copy_macros=False`), post-release macro is NOT filtered
            flt.enabled = False
            s2, w2 = self._make_session(Settings(ignore_copy_macros=False))
            committed2: list[str] = []
            s2.completed.connect(lambda _img, _sel, act: committed2.append(act))
            now[0] = 2000
            with patch("ui.overlay.cursor_position", return_value=(150, 140)):
                self.app.sendEvent(w2, rel_ev)
            now[0] = 2050
            self.app.sendEvent(w2, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Control, Qt.KeyboardModifier.ControlModifier))
            now[0] = 2080
            self.app.sendEvent(w2, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_C, Qt.KeyboardModifier.ControlModifier))
            self.assertEqual(committed2, ["copy"])
        finally:
            self.app.removeEventFilter(flt)

    def test_settings_dialog_and_tray_sync_for_new_shortcut_and_macro_options(self):
        dlg = SettingsDialog(Settings())
        self.dialogs.append(dlg)
        chk_game = dlg.extra_controls["shortcuts_disable_fullscreen_game"]
        chk_mix = dlg.extra_controls["shortcuts_mix_keypad"]
        chk_macro = dlg.extra_controls["ignore_copy_macros"]

        self.assertFalse(chk_game.isChecked())
        self.assertTrue(chk_mix.isChecked())
        self.assertTrue(chk_macro.isChecked())

        emitted: list[Settings] = []
        dlg.settings_changed.connect(emitted.append)
        chk_game.setChecked(True)
        chk_mix.setChecked(False)
        chk_macro.setChecked(False)
        self.assertTrue(emitted)
        self.assertIs(emitted[-1].shortcuts_disable_fullscreen_game, True)
        self.assertIs(emitted[-1].shortcuts_mix_keypad, False)
        self.assertIs(emitted[-1].ignore_copy_macros, False)

        # Verify external sync (e.g. toggled from tray menu) updates checkbox cleanly
        dlg.sync_external_options(replace(emitted[-1], shortcuts_disable_fullscreen_game=False))
        self.assertFalse(chk_game.isChecked())


if __name__ == "__main__":
    unittest.main()
