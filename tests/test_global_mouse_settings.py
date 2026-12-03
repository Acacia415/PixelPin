"""Tests for Global Mouse screenshot actions, displayMaskOnShot (#123), and ignoreProcessList (#124)."""
from dataclasses import replace
import ctypes
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import MagicMock, patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QMouseEvent
from PySide6.QtWidgets import QApplication, QDialog, QMessageBox

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.global_mouse import (
    GlobalMouseManager,
    _mask_win_start_menu,
    format_ignore_process_list,
    is_process_ignored,
    parse_ignore_process_list,
    resolve_global_mouse_show_mask,
)
from core.mouse_actions import (
    MOD_ALT,
    MOD_CTRL,
    MOD_WIN,
    TRIGGER_LEFT_DRAG,
    TRIGGER_MIDDLE_DRAG,
    TRIGGER_NONE,
    TRIGGER_RIGHT_DRAG,
)
from core.settings_transfer import export_settings, import_settings
from ui.ignore_process_dialog import IgnoreProcessListSelector, ProcessIgnoreListDialog
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class GlobalMouseCoreTests(unittest.TestCase):
    def test_native_win_drag_masks_start_only_after_a_matching_drag(self):
        manager = GlobalMouseManager(foreground_process_provider=lambda: "")
        manager.configure(Settings(global_mouse_shot_and_edit=MOD_ALT | TRIGGER_LEFT_DRAG))
        events = []
        manager.triggered.connect(lambda action, *_: events.append(action))
        with patch("core.global_mouse._mask_win_start_menu", side_effect=lambda: events.append("mask")):
            manager._on_hook_move(100, 100)
            manager._on_hook_press(Qt.MouseButton.LeftButton, MOD_WIN, 10, 10)
            manager._on_hook_move(12, 10)
            manager._on_hook_release(Qt.MouseButton.LeftButton, 12, 10)
            manager._on_hook_move(50, 10)
            self.assertEqual(events, [])

            manager._on_hook_press(Qt.MouseButton.LeftButton, MOD_WIN, 10, 10)
            manager._on_hook_move(30, 10)
            manager._on_hook_move(50, 10)
            manager._on_hook_release(Qt.MouseButton.LeftButton, 50, 10)
            manager._on_hook_press(Qt.MouseButton.LeftButton, MOD_ALT, 10, 10)
            manager._on_hook_move(30, 10)
            self.assertEqual(events, ["mask", "pin", "edit"])

    def test_start_mask_leaves_both_physical_win_keys_untouched(self):
        for held_key in (0, 0x5B, 0x5C):
            with self.subTest(held_key=held_key):
                user32 = MagicMock()
                user32.GetAsyncKeyState.side_effect = lambda key: -32768 if key == held_key else 0
                with patch("core.global_mouse.os.name", "nt"), patch("ctypes.WinDLL", return_value=user32, create=True):
                    _mask_win_start_menu()
                if held_key:
                    count, pointer, size = user32.SendInput.call_args.args
                    self.assertEqual(count, 1)
                    self.assertEqual(size, ctypes.sizeof(pointer._obj))
                    self.assertEqual(pointer._obj.type, 1)
                    self.assertEqual(pointer._obj.union.ki.wVk, 0xFF)
                    self.assertEqual(pointer._obj.union.ki.dwFlags, 2)
                else:
                    user32.SendInput.assert_not_called()

    def test_ignore_process_parsing_formatting_and_case_insensitive_matching(self):
        parsed = parse_ignore_process_list(' acad.exe , "Game.EXE",acad.exe, , chrome.exe ')
        self.assertEqual(parsed, ("acad.exe", "Game.EXE", "chrome.exe"))
        self.assertEqual(format_ignore_process_list(parsed), "acad.exe,Game.EXE,chrome.exe")

        with self.assertRaises(ValueError):
            parse_ignore_process_list("acad.exe\nbad.exe", strict=True)

        raw = "acad.exe,steam,D:/Games/eldenring.exe"
        self.assertTrue(is_process_ignored(r"C:\Program Files\Autodesk\AutoCAD 2026\ACAD.EXE", raw))
        self.assertTrue(is_process_ignored("steam.exe", raw))
        self.assertTrue(is_process_ignored("eldenring.exe", raw))
        self.assertFalse(is_process_ignored(r"C:\Windows\notepad.exe", raw))
        self.assertFalse(is_process_ignored("", raw))

    def test_show_mask_policy_forces_mask_for_edit_only(self):
        for target in ("pin", "copy", "ocr", "quick_save", "translate", "save"):
            self.assertFalse(resolve_global_mouse_show_mask(target, False))
            self.assertTrue(resolve_global_mouse_show_mask(target, True))
        # REA 0x140108cd0 (`0x140108d81`): shotAndEdit always forces show_mask = True
        self.assertTrue(resolve_global_mouse_show_mask("edit", False))
        self.assertTrue(resolve_global_mouse_show_mask("edit", True))

    def test_state_machine_threshold_gates_and_process_exclusion(self):
        current_fg = [r"C:\Windows\explorer.exe"]
        in_game = [False]
        mgr = GlobalMouseManager(
            enable_native_hook=False,
            drag_threshold_px=6.0,
            foreground_process_provider=lambda: current_fg[0],
            fullscreen_game_provider=lambda: in_game[0],
        )
        events = []
        mgr.triggered.connect(lambda target, pos, btn: events.append((target, pos, btn)))

        settings = Settings(
            global_mouse_ignore_processes="acad.exe,code.exe",
            shortcuts_disable_fullscreen_game=True,
        )
        mgr.configure(settings)
        self.assertFalse(mgr.is_hook_installed)

        # Sub-threshold movement + release does not fire
        self.assertTrue(mgr.handle_mouse_press(Qt.MouseButton.LeftButton, Qt.KeyboardModifier.MetaModifier, (100, 100)))
        self.assertFalse(mgr.handle_mouse_move((103, 102)))
        mgr.handle_mouse_release(Qt.MouseButton.LeftButton, (103, 102))
        self.assertEqual(events, [])

        # Exceeding drag threshold triggers default Win + Middle Drag -> "copy"
        self.assertTrue(mgr.handle_mouse_press(Qt.MouseButton.MiddleButton, MOD_WIN, (200, 250)))
        self.assertTrue(mgr.handle_mouse_move((210, 250)))
        self.assertEqual(events, [("copy", (200, 250), Qt.MouseButton.MiddleButton)])

        # Ignored foreground process blocks arming
        current_fg[0] = r"D:\Autodesk\acad.exe"
        self.assertFalse(mgr.handle_mouse_press(Qt.MouseButton.LeftButton, MOD_WIN, (50, 50)))

        # Fullscreen game suppression blocks arming
        current_fg[0] = r"C:\Windows\explorer.exe"
        in_game[0] = True
        self.assertFalse(mgr.handle_mouse_press(Qt.MouseButton.RightButton, MOD_WIN, (50, 50)))

        # Disabling shortcuts clears active bindings
        in_game[0] = False
        mgr.configure(replace(settings, shortcuts_disabled=True))
        self.assertEqual(mgr.active_bindings, {})
        self.assertFalse(mgr.handle_mouse_press(Qt.MouseButton.LeftButton, MOD_WIN, (50, 50)))


class GlobalMouseSettingsAndOverlayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(
            dir=Path(__file__).resolve().parents[1] / "work",
            prefix="gm-ui-",
        )
        self.root = Path(self.temp.name)
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()
        geometry = self.app.primaryScreen().geometry()
        self.width = max(600, geometry.width())
        self.height = max(500, geometry.height())
        self.mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, self.width, self.height),
            PixelRect(geometry.x(), geometry.y(), self.width, self.height),
            1,
        )
        self.image = QImage(self.width, self.height, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#ffffff"))
        self.sessions = []
        self.dialogs = []

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        for dialog in self.dialogs:
            dialog.close()
            dialog.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_settings_validation_transfer_process_dialog_and_conflict_isolation(self):
        defaults = Settings()
        self.assertEqual(defaults.global_mouse_shot_and_pin, MOD_WIN | TRIGGER_LEFT_DRAG)
        self.assertEqual(defaults.global_mouse_shot_and_copy, MOD_WIN | TRIGGER_MIDDLE_DRAG)
        self.assertEqual(defaults.global_mouse_shot_and_ocr, MOD_WIN | TRIGGER_RIGHT_DRAG)
        self.assertEqual(defaults.global_mouse_shot_and_edit, TRIGGER_NONE)
        self.assertFalse(defaults.global_mouse_display_mask)
        self.assertEqual(defaults.global_mouse_ignore_processes, "")

        raw_defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertFalse(raw_defaults["global_mouse_display_mask"])
        self.assertEqual(raw_defaults["global_mouse_ignore_processes"], "")

        # ModifierRequired=true rejects bare drag without Ctrl/Shift/Alt/Win
        with self.assertRaises(ValueError):
            replace(defaults, global_mouse_shot_and_edit=TRIGGER_LEFT_DRAG).validate()
        with self.assertRaises(ValueError):
            replace(defaults, global_mouse_display_mask="false").validate()  # type: ignore[arg-type]

        # Test ProcessIgnoreListDialog check/add/clear behavior with deterministic enumerator
        proc_dlg = ProcessIgnoreListDialog(
            "acad.exe",
            process_enumerator=lambda: ["explorer.exe", "chrome.exe", "acad.exe"],
        )
        self.dialogs.append(proc_dlg)
        self.assertFalse(proc_dlg.is_changed())
        proc_dlg.input_edit.setText("blender.exe")
        proc_dlg._add_manual_entry()
        self.assertTrue(proc_dlg.is_changed())
        self.assertEqual(proc_dlg.process_list_string(), "blender.exe,acad.exe")

        # SettingsDialog wiring, separate conflict group & profile export/import
        custom = Settings(
            global_mouse_shot_and_edit=MOD_ALT | TRIGGER_RIGHT_DRAG,
            global_mouse_display_mask=True,
            global_mouse_ignore_processes="acad.exe,code.exe",
            desktop_toolbar_mode=0,
        )
        custom.save()
        profile = self.root / "gm-profile.json"
        export_settings(custom, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertEqual(imported.global_mouse_shot_and_edit, MOD_ALT | TRIGGER_RIGHT_DRAG)
        self.assertTrue(imported.global_mouse_display_mask)
        self.assertEqual(imported.global_mouse_ignore_processes, "acad.exe,code.exe")

        dialog = SettingsDialog(imported)
        self.dialogs.append(dialog)
        self.assertEqual(dialog.ignore_process_list.button.text(), "忽略进程列表(2)")
        # Ctrl + Left Drag is used in Pin group (`pin_mouse_drag_content`), must NOT conflict in Global Mouse group!
        edit_sel = dialog.extra_controls["global_mouse_shot_and_edit"]
        edit_sel.setValue(MOD_CTRL | TRIGGER_LEFT_DRAG)
        self.assertEqual(edit_sel.state_kind(), "ok")

        emitted = []
        dialog.settings_changed.connect(emitted.append)
        with (
            patch.object(ProcessIgnoreListDialog, "exec", return_value=QDialog.DialogCode.Accepted),
            patch.object(ProcessIgnoreListDialog, "is_changed", return_value=True),
            patch.object(ProcessIgnoreListDialog, "process_list_string", return_value="acad.exe,maya.exe,obs64.exe"),
        ):
            dialog.ignore_process_list.button.click()
        self.assertEqual(dialog.ignore_process_list.button.text(), "忽略进程列表(3)")
        self.assertEqual(emitted[-1].global_mouse_ignore_processes, "acad.exe,maya.exe,obs64.exe")

        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertFalse(dialog.candidate().global_mouse_display_mask)
        self.assertEqual(dialog.candidate().global_mouse_ignore_processes, "")

    def test_overlay_maskless_global_mouse_drag_and_non_left_button_release_commit(self):
        prefs = Settings(element_detection=0, capture_mask_color="#80000000")
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            session_no_mask = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image.copy(), "synthetic")],
                10_000_000,
                auto_commit_action="copy",
                preferences=prefs,
                show_capture_mask=False,
            )
            session_no_mask.show()
        session_no_mask.timer.stop()
        self.sessions.append(session_no_mask)
        win = session_no_mask.windows[0]

        # When show_capture_mask=False, _dimmed_pixmap stays pure white (#ffffff), not darkened
        self.assertEqual(win._dimmed_pixmap.toImage().pixelColor(10, 10), QColor("#ffffff"))

        completed_payloads = []
        session_no_mask.completed.connect(lambda img, rect, act: completed_payloads.append((rect, act)))

        # Begin drag with MiddleButton (e.g. Win + Middle Drag -> copy), move, and release MiddleButton
        session_no_mask.begin_drag((100, 100), manual=True, button=Qt.MouseButton.MiddleButton)
        session_no_mask.update_drag((240, 200))
        with patch("ui.overlay.cursor_position", return_value=(240, 200)):
            release_ev = QMouseEvent(
                QEvent.Type.MouseButtonRelease,
                QPointF(240, 200),
                QPointF(240, 200),
                Qt.MouseButton.MiddleButton,
                Qt.MouseButton.NoButton,
                Qt.KeyboardModifier.NoModifier,
            )
            self.app.sendEvent(win, release_ev)
        self.assertEqual(len(completed_payloads), 1)
        self.assertEqual(completed_payloads[0][1], "copy")
        self.assertEqual(completed_payloads[0][0], PixelRect(100, 100, 141, 101))

        # Controller integration: shotAndEdit forces show_capture_mask=True even when global_mouse_display_mask=False
        from main import Controller

        with (
            patch.object(HotkeyManager_target := __import__("main").HotkeyManager, "configure", return_value={}),
        ):
            ctrl = Controller(
                self.app,
                Settings(
                    element_detection=0,
                    desktop_toolbar_mode=2,
                    global_mouse_display_mask=False,
                ),
            )
            try:
                ctrl.service.capture = MagicMock()
                ctrl._on_global_mouse_triggered("edit", (80, 90), Qt.MouseButton.RightButton)
                self.assertIsNone(ctrl._capture_action)
                self.assertEqual(ctrl._global_mouse_drag_context, ((80, 90), Qt.MouseButton.RightButton, True))
                ctrl.busy = False
                ctrl._global_mouse_drag_context = None

                ctrl._on_global_mouse_triggered("pin", (80, 90), Qt.MouseButton.LeftButton)
                self.assertEqual(ctrl._capture_action, "pin")
                self.assertEqual(ctrl._global_mouse_drag_context, ((80, 90), Qt.MouseButton.LeftButton, False))
                ctrl.busy = False
            finally:
                ctrl.shutdown()


if __name__ == "__main__":
    unittest.main()
