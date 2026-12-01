"""Tests for Screenshot/MaxHistoryScreenshotAreasCount (capture_history_areas_limit)."""
from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent
from PySide6.QtWidgets import QApplication, QMessageBox

from core.area_history import AreaHistoryStore
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class AreaHistoryStoreTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1] / "work", prefix="area-hist-")
        self.root = Path(self.temp.name)

    def tearDown(self):
        self.temp.cleanup()

    def test_d_drive_guard_deduplication_fifo_limit_and_persistence(self):
        with self.assertRaises(ValueError):
            AreaHistoryStore("C:/forbidden-history-areas.json")

        path = self.root / "history_areas.json"
        store = AreaHistoryStore(path)
        desktop = PixelRect(-1920, -120, 3840, 1200)

        a = PixelRect(-1800, 0, 300, 200)
        b = PixelRect(100, 50, 400, 250)
        c = PixelRect(200, 120, 500, 300)
        d = PixelRect(300, 180, 320, 180)

        # Limit 0 never records
        self.assertFalse(store.record(a, desktop, 0))
        self.assertEqual(store.count, 0)

        # Consecutive tail deduplication (0x140074a70)
        self.assertTrue(store.record(a, desktop, 3))
        self.assertFalse(store.record(a, desktop, 3))
        self.assertEqual(store.count, 1)

        # FIFO eviction at limit=3: [a, b, c, d] -> [b, c, d]
        self.assertTrue(store.record(b, desktop, 3))
        self.assertTrue(store.record(c, desktop, 3))
        self.assertTrue(store.record(d, desktop, 3))
        self.assertEqual(store.areas_for_desktop(desktop, 3), (b, c, d))
        self.assertEqual(store.areas_for_desktop(desktop, 0), ())
        self.assertIsNone(store.latest_for_desktop(desktop, 0))
        self.assertEqual(store.latest_for_desktop(desktop, 3), d)

        # Reload from disk preserves exact FIFO order and negative desktop origin offsets
        reloaded = AreaHistoryStore(path)
        self.assertEqual(reloaded.areas_for_desktop(desktop, 3), (b, c, d))

        reloaded.trim(2)
        self.assertEqual(reloaded.areas_for_desktop(desktop, 10), (c, d))
        reloaded.trim(0)
        self.assertEqual(reloaded.count, 0)


class HistoryAreasSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1] / "work", prefix="area-cfg-")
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

    def test_range_validation_persistence_transfer_and_spinbox(self):
        defaults = Settings()
        self.assertEqual(defaults.capture_history_areas_limit, 100)
        raw_defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(raw_defaults["capture_history_areas_limit"], 100)

        replace(defaults, capture_history_areas_limit=0).validate()
        replace(defaults, capture_history_areas_limit=99999).validate()
        for bad_value in (-1, 100000, True, "50"):
            with self.subTest(bad_value=bad_value), self.assertRaises(ValueError):
                replace(defaults, capture_history_areas_limit=bad_value).validate()

        saved = Settings(capture_history_areas_limit=25, desktop_toolbar_mode=0)
        saved.save()
        self.assertEqual(Settings.load().capture_history_areas_limit, 25)

        profile = self.root / "history-areas-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertEqual(imported.capture_history_areas_limit, 25)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

        dialog = SettingsDialog(Settings(capture_history_areas_limit=12, settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)

        spin = dialog.extra_controls["capture_history_areas_limit"]
        self.assertEqual(spin.minimum(), 0)
        self.assertEqual(spin.maximum(), 99999)
        self.assertEqual(spin.value(), 12)
        self.assertTrue(spin._settings_label.font().bold())

        spin.setValue(100)
        self.assertEqual(emitted[-1].capture_history_areas_limit, 100)
        self.assertFalse(spin._settings_label.font().bold())

        spin.setValue(5)
        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertEqual(dialog.candidate().capture_history_areas_limit, 100)


class HistoryAreasOverlayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        geometry = self.app.primaryScreen().geometry()
        self.width = max(640, geometry.width())
        self.height = max(480, geometry.height())
        self.mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, self.width, self.height),
            PixelRect(geometry.x(), geometry.y(), self.width, self.height),
            1,
        )
        self.image = QImage(self.width, self.height, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#1e293b"))
        self.sessions = []

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def make_session(self, history_areas=(), **pref_overrides):
        prefs = Settings(capture_switch_animation=False, element_detection=0, **pref_overrides)
        with patch("ui.overlay.cursor_position", return_value=(300, 240)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image.copy(), "synthetic")],
                10_000_000,
                preferences=prefs,
                history_areas=history_areas,
            )
            session.show()
        session.timer.stop()
        self.app.processEvents()
        self.sessions.append(session)
        return session

    def send_key(self, widget, key, modifiers=Qt.KeyboardModifier.NoModifier):
        self.app.sendEvent(widget, QKeyEvent(QEvent.Type.KeyPress, key, modifiers))
        self.app.processEvents()

    def test_r_and_shift_r_step_cursor_clamping_tips_and_zero_limit_guard(self):
        a = PixelRect(40, 40, 120, 80)
        b = PixelRect(80, 90, 160, 100)
        c = PixelRect(140, 130, 200, 120)

        session = self.make_session(history_areas=(a, b, c), capture_history_areas_limit=10)
        win = session.windows[0]
        self.assertIn("使用历史截图区域", [desc for _, desc in win.shortcut_tips.rows])
        self.assertEqual(session.last_selection, c)

        # R steps backward (-1 -> c, -2 -> b, -3 -> a, clamped at -3)
        self.send_key(win, Qt.Key.Key_R)
        self.assertEqual(session.history_area_cursor, -1)
        self.assertEqual(session.selection, c)
        self.assertTrue(win.toolbar.isVisible())

        self.send_key(win, Qt.Key.Key_R)
        self.assertEqual(session.history_area_cursor, -2)
        self.assertEqual(session.selection, b)

        self.send_key(win, Qt.Key.Key_R)
        self.assertEqual(session.history_area_cursor, -3)
        self.assertEqual(session.selection, a)

        self.send_key(win, Qt.Key.Key_R)
        self.assertEqual(session.history_area_cursor, -3)
        self.assertEqual(session.selection, a)

        # Shift+R steps forward (-2 -> b, -1 -> c, 0 clamped while keeping c selected)
        self.send_key(win, Qt.Key.Key_R, Qt.KeyboardModifier.ShiftModifier)
        self.assertEqual(session.history_area_cursor, -2)
        self.assertEqual(session.selection, b)

        self.send_key(win, Qt.Key.Key_R, Qt.KeyboardModifier.ShiftModifier)
        self.assertEqual(session.history_area_cursor, -1)
        self.assertEqual(session.selection, c)

        self.send_key(win, Qt.Key.Key_R, Qt.KeyboardModifier.ShiftModifier)
        self.assertEqual(session.history_area_cursor, 0)
        self.assertEqual(session.selection, c)

        # Limit 0 hides tip, clears last_selection, and ignores R
        disabled = self.make_session(history_areas=(a, b, c), capture_history_areas_limit=0)
        win_disabled = disabled.windows[0]
        self.assertIsNone(disabled.last_selection)
        self.assertNotIn("使用历史截图区域", [desc for _, desc in win_disabled.shortcut_tips.rows])
        self.send_key(win_disabled, Qt.Key.Key_R)
        self.assertIsNone(disabled.selection)


if __name__ == "__main__":
    unittest.main()
