"""Tests for Screenshot/ConfirmOnCloseByKey (capture_confirm_close_by_key)."""
from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication, QMessageBox

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class ConfirmCloseSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1] / "work", prefix="confirm-cfg-")
        self.root = Path(self.temp.name)
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()
        self.dialogs = []

    def tearDown(self):
        for dialog in self.dialogs:
            dialog.close()
            dialog.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_defaults_validation_persistence_transfer_and_dialog_sync(self):
        defaults = Settings()
        self.assertFalse(defaults.capture_confirm_close_by_key)
        defaults_file = Path(__file__).resolve().parents[1] / "config" / "defaults.json"
        raw_defaults = json.loads(defaults_file.read_text(encoding="utf-8"))
        self.assertFalse(raw_defaults["capture_confirm_close_by_key"])

        for bad_value in ("yes", 1, None):
            with self.subTest(bad_value=bad_value), self.assertRaises(ValueError):
                replace(defaults, capture_confirm_close_by_key=bad_value).validate()

        saved = Settings(capture_confirm_close_by_key=True, desktop_toolbar_mode=0)
        saved.save()
        self.assertTrue(Settings.load().capture_confirm_close_by_key)

        profile = self.root / "confirm-close-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertTrue(imported.capture_confirm_close_by_key)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

        dialog = SettingsDialog(Settings(capture_confirm_close_by_key=True, settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)

        box = dialog.extra_controls["capture_confirm_close_by_key"]
        self.assertTrue(box.isChecked())
        self.assertTrue(box.font().bold())

        dialog.sync_external_options(Settings(capture_confirm_close_by_key=False, settings_nondefault_plain=False))
        self.assertFalse(box.isChecked())

        box.setChecked(True)
        self.assertTrue(emitted[-1].capture_confirm_close_by_key)
        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertFalse(dialog.candidate().capture_confirm_close_by_key)


class ConfirmCloseOverlayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1] / "work", prefix="confirm-ovl-")
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()
        geometry = self.app.primaryScreen().geometry()
        self.width = max(500, geometry.width())
        self.height = max(400, geometry.height())
        self.mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, self.width, self.height),
            PixelRect(geometry.x(), geometry.y(), self.width, self.height),
            1,
        )
        self.image = QImage(self.width, self.height, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#1e293b"))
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

    def make_session(self, selection=PixelRect(100, 100, 120, 80), **pref_overrides):
        prefs = Settings(capture_switch_animation=False, element_detection=0, **pref_overrides)
        with patch("ui.overlay.cursor_position", return_value=(140, 140)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image.copy(), "synthetic")],
                10_000_000,
                preferences=prefs,
            )
            session.selection = selection
            session.show()
            if selection is not None:
                session.show_selection_tools()
        session.timer.stop()
        self.app.processEvents()
        self.sessions.append(session)
        return session

    def send_key(self, widget, key, modifiers=Qt.KeyboardModifier.NoModifier):
        self.app.sendEvent(widget, QKeyEvent(QEvent.Type.KeyPress, key, modifiers))
        self.app.processEvents()

    def send_mouse(self, window, event_type, pos, button=Qt.MouseButton.LeftButton, buttons=Qt.MouseButton.LeftButton):
        pt = QPointF(pos[0], pos[1])
        self.app.sendEvent(window, QMouseEvent(event_type, pt, pt, button, buttons, Qt.KeyboardModifier.NoModifier))
        self.app.processEvents()

    def test_disabled_option_closes_immediately_on_escape(self):
        session = self.make_session(capture_confirm_close_by_key=False)
        cancelled = []
        session.cancelled.connect(lambda: cancelled.append(True))

        self.send_key(session.windows[0], Qt.Key.Key_Escape)
        self.assertIsNone(session.close_confirm_dialog)
        self.assertFalse(session.active)
        self.assertEqual(len(cancelled), 1)

    def test_enabled_option_prompts_reject_keeps_session_and_200ms_cooldown(self):
        initial = PixelRect(100, 100, 120, 80)
        session = self.make_session(selection=initial, capture_confirm_close_by_key=True)
        win = session.windows[0]
        cancelled = []
        session.cancelled.connect(lambda: cancelled.append(True))

        # 1. Press Esc opens confirmation dialog without cancelling capture.
        self.send_key(win, Qt.Key.Key_Escape)
        dialog = session.close_confirm_dialog
        self.assertIsNotNone(dialog)
        self.assertEqual(dialog.windowTitle(), "关闭确认")
        self.assertEqual(dialog.message_label.text(), "确认退出截图吗？")
        self.assertFalse(dialog.dont_ask_checkbox.isChecked())
        self.assertTrue(session.active)

        # 2. Clicking 'No' keeps the session and selection intact, and arms 200ms cooldown.
        dialog.no_button.click()
        self.app.processEvents()
        self.assertIsNone(session.close_confirm_dialog)
        self.assertTrue(session.active)
        self.assertEqual(session.selection, initial)
        self.assertEqual(cancelled, [])

        # Immediate repeated Esc inside 200ms cooldown is ignored (0x1401f5020).
        self.send_key(win, Qt.Key.Key_Escape)
        self.assertIsNone(session.close_confirm_dialog)
        self.assertTrue(session.active)

        # 3. After cooldown expires, Esc opens dialog again; pressing Enter confirms exit.
        session._confirm_close_cooldown_until = time.monotonic() - 0.01
        self.send_key(win, Qt.Key.Key_Escape)
        dialog2 = session.close_confirm_dialog
        self.assertIsNotNone(dialog2)
        self.send_key(dialog2, Qt.Key.Key_Return)
        self.assertFalse(session.active)
        self.assertEqual(len(cancelled), 1)

    def test_dont_ask_again_persists_false_and_syncs_open_settings_dialog(self):
        settings = Settings(capture_confirm_close_by_key=True, desktop_toolbar_mode=0)
        settings.save()
        settings_dialog = SettingsDialog(settings)
        self.dialogs.append(settings_dialog)
        receiver = SimpleNamespace(
            settings=settings,
            settings_dialog=settings_dialog,
            notify=Mock(),
        )

        session = self.make_session(capture_confirm_close_by_key=True)
        session.confirm_close_changed.connect(
            lambda enabled: Controller.save_confirm_close_option(receiver, enabled)
        )

        self.send_key(session.windows[0], Qt.Key.Key_Escape)
        dialog = session.close_confirm_dialog
        self.assertIsNotNone(dialog)
        dialog.dont_ask_checkbox.setChecked(True)
        dialog.yes_button.click()
        self.app.processEvents()

        self.assertFalse(session.active)
        self.assertFalse(receiver.settings.capture_confirm_close_by_key)
        self.assertFalse(Settings.load().capture_confirm_close_by_key)
        self.assertFalse(settings_dialog.extra_controls["capture_confirm_close_by_key"].isChecked())
        receiver.notify.assert_not_called()

    def test_sub_editors_right_click_and_toolbar_cancel_bypass_confirmation(self):
        session = self.make_session(capture_confirm_close_by_key=True)
        win = session.windows[0]

        # 1. Text annotation editor Esc only closes text editor, no confirmation popup.
        session.set_active_tool("text")
        session.begin_annotation((120, 120), owner=win)
        self.assertIsNotNone(session.text_editor)
        self.send_key(session.text_editor, Qt.Key.Key_Escape)
        self.assertIsNone(session.text_editor)
        self.assertIsNone(session.close_confirm_dialog)
        self.assertTrue(session.active)

        # 2. In-progress annotation drag Esc only cancels stroke, no confirmation popup.
        session.set_active_tool("geometry")
        session.begin_annotation((110, 110), owner=win)
        session.update_annotation((150, 150))
        self.assertTrue(session.annotation_dragging)
        self.send_key(win, Qt.Key.Key_Escape)
        self.assertFalse(session.annotation_dragging)
        self.assertIsNone(session.close_confirm_dialog)
        self.assertTrue(session.active)

        # 3. Toolbar cancel action closes immediately without confirmation popup.
        win.toolbar.action_requested.emit("cancel")
        self.app.processEvents()
        self.assertIsNone(session.close_confirm_dialog)
        self.assertFalse(session.active)

        # 4. Right-click no longer closes the capture session accidentally.
        session2 = self.make_session(selection=None, capture_confirm_close_by_key=True)
        self.send_mouse(
            session2.windows[0],
            QEvent.Type.MouseButtonPress,
            (200, 200),
            button=Qt.MouseButton.RightButton,
            buttons=Qt.MouseButton.RightButton,
        )
        self.assertIsNone(session2.close_confirm_dialog)
        self.assertTrue(session2.active)
        session2.cancel()


if __name__ == "__main__":
    unittest.main()
