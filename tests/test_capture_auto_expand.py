"""Tests for Screenshot/AutoDetectBoundaries (click outside selection to expand)."""
from dataclasses import replace
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QMouseEvent
from PySide6.QtWidgets import QApplication, QMessageBox

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.selection import outside_expand_target
from core.settings_transfer import export_settings, import_settings
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class AutoExpandGeometryTests(unittest.TestCase):
    def test_outside_expand_target_eight_directions_and_edge_pixels(self):
        bounds = PixelRect(-100, -50, 1000, 700)
        rect = PixelRect(100, 100, 80, 60)  # [100..179] x [100..159], right=180, bottom=160

        self.assertIsNone(outside_expand_target(rect, (100, 100), bounds))
        self.assertIsNone(outside_expand_target(rect, (179, 159), bounds))

        # 1px outside each side matches half-open pixel inclusion (0x14014b230 + 0x1400d2750)
        self.assertEqual(outside_expand_target(rect, (180, 120), bounds), (PixelRect(100, 100, 81, 60), "e"))
        self.assertEqual(outside_expand_target(rect, (99, 120), bounds), (PixelRect(99, 100, 81, 60), "w"))
        self.assertEqual(outside_expand_target(rect, (120, 160), bounds), (PixelRect(100, 100, 80, 61), "s"))
        self.assertEqual(outside_expand_target(rect, (120, 99), bounds), (PixelRect(100, 99, 80, 61), "n"))

        # Four corner quadrants
        self.assertEqual(outside_expand_target(rect, (60, 70), bounds), (PixelRect(60, 70, 120, 90), "nw"))
        self.assertEqual(outside_expand_target(rect, (220, 70), bounds), (PixelRect(100, 70, 121, 90), "ne"))
        self.assertEqual(outside_expand_target(rect, (60, 210), bounds), (PixelRect(60, 100, 120, 111), "sw"))
        self.assertEqual(outside_expand_target(rect, (220, 210), bounds), (PixelRect(100, 100, 121, 111), "se"))

        # Clamped to bounds
        self.assertEqual(outside_expand_target(rect, (-200, -100), bounds), (PixelRect(-100, -50, 280, 210), "nw"))
        self.assertEqual(outside_expand_target(rect, (1200, 900), bounds), (PixelRect(100, 100, 800, 550), "se"))


class AutoExpandSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1] / "work", prefix="expand-cfg-")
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

    def test_validation_persistence_transfer_and_dialog_controls(self):
        defaults = Settings()
        self.assertTrue(defaults.capture_auto_expand)

        for bad_value in ("yes", 1, None):
            with self.subTest(bad_value=bad_value), self.assertRaises(ValueError):
                replace(defaults, capture_auto_expand=bad_value).validate()

        saved = Settings(capture_auto_expand=False, desktop_toolbar_mode=0)
        saved.save()
        self.assertFalse(Settings.load().capture_auto_expand)

        profile = self.root / "auto-expand-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertFalse(imported.capture_auto_expand)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

        dialog = SettingsDialog(Settings(capture_auto_expand=False, settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)

        box = dialog.extra_controls["capture_auto_expand"]
        self.assertFalse(box.isChecked())
        self.assertTrue(box.font().bold())

        box.setChecked(True)
        self.assertTrue(emitted[-1].capture_auto_expand)
        self.assertFalse(box.font().bold())

        box.setChecked(False)
        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertTrue(dialog.candidate().capture_auto_expand)
        self.assertFalse(box.font().bold())


class AutoExpandOverlayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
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

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def make_session(self, selection=PixelRect(100, 100, 80, 60), **pref_overrides):
        prefs = Settings(capture_switch_animation=False, element_detection=0, **pref_overrides)
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image.copy(), "synthetic")],
                10_000_000,
                preferences=prefs,
            )
            session.selection = selection
            session.show()
            session.show_selection_tools()
        session.timer.stop()
        self.app.processEvents()
        self.sessions.append(session)
        return session

    def send_mouse(self, window, event_type, pos, button=Qt.MouseButton.LeftButton, buttons=Qt.MouseButton.LeftButton):
        pt = QPointF(pos[0], pos[1])
        self.app.sendEvent(
            window,
            QMouseEvent(event_type, pt, pt, button, buttons, Qt.KeyboardModifier.NoModifier),
        )

    def test_outside_click_expands_continues_drag_and_modifiers(self):
        session = self.make_session(capture_auto_expand=True)
        win = session.windows[0]

        # 1. Click outside SE quadrant expands immediately on press and holds after release.
        self.send_mouse(win, QEvent.Type.MouseButtonPress, (220, 190))
        self.assertTrue(session.dragging)
        self.assertEqual(session.drag_operation, "se")
        self.assertEqual(session.selection, PixelRect(100, 100, 121, 91))
        self.send_mouse(win, QEvent.Type.MouseButtonRelease, (220, 190), buttons=Qt.MouseButton.NoButton)
        self.assertFalse(session.dragging)
        self.assertEqual(session.selection, PixelRect(100, 100, 121, 91))

        # 2. Press outside west and continue dragging farther west seamlessly resizes west edge.
        self.send_mouse(win, QEvent.Type.MouseButtonPress, (70, 130))
        self.assertEqual(session.drag_operation, "w")
        self.assertEqual(session.selection, PixelRect(70, 100, 151, 91))
        session.update_drag((50, 130))
        session.end_drag((50, 130))
        self.assertEqual(session.selection, PixelRect(50, 100, 171, 91))

        # 3. With Space held mid-drag after expanding above the info bar, selection pans cleanly.
        self.send_mouse(win, QEvent.Type.MouseButtonPress, (130, 40))
        self.assertEqual(session.drag_operation, "n")
        self.assertEqual(session.selection, PixelRect(50, 40, 171, 151))
        session.set_modifier("space", True)
        session.update_drag((140, 50))
        session.end_drag((140, 50))
        self.assertEqual(session.selection, PixelRect(60, 50, 171, 151))

        # 4. Locked aspect ratio also constrains expansion on outside click (centered vertically for 'e').
        session.locked_aspect_ratio = 2.0
        session.selection = PixelRect(100, 100, 80, 40)
        session.begin_drag((219, 139))
        session.end_drag((219, 139))
        self.assertEqual(session.selection, PixelRect(100, 90, 120, 60))

    def test_disabled_auto_expand_keeps_existing_selection_untouched(self):
        initial = PixelRect(100, 100, 80, 60)
        session = self.make_session(selection=initial, capture_auto_expand=False)
        win = session.windows[0]

        self.send_mouse(win, QEvent.Type.MouseButtonPress, (250, 220))
        self.assertFalse(session.dragging)
        self.assertEqual(session.selection, initial)
        self.assertFalse(win.toolbar.isHidden())
        self.send_mouse(win, QEvent.Type.MouseButtonRelease, (260, 230), buttons=Qt.MouseButton.NoButton)
        self.assertEqual(session.selection, initial)

        # Moving inside existing selection and handle resizing still work normally.
        session.begin_drag((120, 120))
        session.end_drag((130, 125))
        self.assertEqual(session.selection, PixelRect(110, 105, 80, 60))
        session.begin_drag((189, 164))
        session.end_drag((199, 174))
        self.assertEqual(session.selection, PixelRect(110, 105, 90, 70))
