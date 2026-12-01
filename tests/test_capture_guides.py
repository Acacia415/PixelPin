"""Capture auxiliary lines timing, geometry, painting, settings, and overlay tests."""
from dataclasses import replace
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication, QMessageBox

from core.capture import ScreenFrame
from core.capture_guides import (
    ALL_AUXILIARY_ITEMS,
    DEFAULT_AUXILIARY_ITEMS,
    DEFAULT_AUXILIARY_TIMING,
    AuxiliaryItem,
    AuxiliaryTiming,
    auxiliary_border_rect,
    build_guide_lines,
    can_toggle_auxiliary,
    initial_show_auxiliary,
    should_enable_magnifier,
)
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class CaptureGuidesPureLogicTests(unittest.TestCase):
    def test_defaults_and_timing_helpers(self):
        self.assertEqual(DEFAULT_AUXILIARY_TIMING, int(AuxiliaryTiming.PRESS_ALT))
        self.assertEqual(DEFAULT_AUXILIARY_ITEMS, 15)
        self.assertEqual(ALL_AUXILIARY_ITEMS, 31)
        self.assertFalse(initial_show_auxiliary(AuxiliaryTiming.NEVER))
        self.assertFalse(initial_show_auxiliary(AuxiliaryTiming.PRESS_ALT))
        self.assertTrue(initial_show_auxiliary(AuxiliaryTiming.ALWAYS))
        self.assertFalse(can_toggle_auxiliary(AuxiliaryTiming.NEVER))
        self.assertTrue(can_toggle_auxiliary(AuxiliaryTiming.PRESS_ALT))
        self.assertTrue(can_toggle_auxiliary(AuxiliaryTiming.ALWAYS))

    def test_auxiliary_border_rect_matches_even_and_odd_widths(self):
        rect = PixelRect(100, 100, 200, 150)
        self.assertEqual(auxiliary_border_rect(rect, 0), (100.0, 100.0, 200.0, 150.0))
        self.assertEqual(auxiliary_border_rect(rect, 1), (99.0, 99.0, 201.0, 151.0))
        self.assertEqual(auxiliary_border_rect(rect, 3), (98.0, 98.0, 203.0, 153.0))
        self.assertEqual(auxiliary_border_rect(rect, 4), (98.0, 98.0, 204.0, 154.0))

    def test_guide_geometry_flags_and_magnifier_rule(self):
        bounds = PixelRect(0, 0, 800, 600)
        selection = PixelRect(120, 90, 300, 180)
        mouse_only = build_guide_lines(bounds, (250, 160), None, int(AuxiliaryItem.MOUSE_LINE), 1)
        self.assertEqual(mouse_only.dashed_lines, ())
        self.assertEqual(mouse_only.mouse_lines, ((0.0, 160.0, 800.0, 160.0), (250.0, 0.0, 250.0, 600.0)))
        self.assertEqual(mouse_only.dash_width, 3.0)

        border_center_thirds = build_guide_lines(
            bounds,
            (250, 160),
            selection,
            int(AuxiliaryItem.SELECTION_BORDER | AuxiliaryItem.SELECTION_CENTER | AuxiliaryItem.THIRDS_GRID),
            border_width=6,
        )
        self.assertEqual(border_center_thirds.dash_width, 6.0)
        self.assertEqual(border_center_thirds.mouse_lines, ())
        # 4 border + 2 center + 4 thirds = 10 dashed lines
        self.assertEqual(len(border_center_thirds.dashed_lines), 10)
        self.assertEqual(border_center_thirds.dashed_lines[0], (117.0, 0.0, 117.0, 600.0))
        self.assertEqual(border_center_thirds.dashed_lines[4], (270.0, 0.0, 270.0, 600.0))
        self.assertEqual(border_center_thirds.dashed_lines[6], (220.0, 90.0, 220.0, 270.0))

        self.assertTrue(should_enable_magnifier(False, True, int(AuxiliaryItem.MAGNIFIER), False))
        self.assertFalse(should_enable_magnifier(True, True, int(AuxiliaryItem.MOUSE_LINE), False))
        self.assertFalse(should_enable_magnifier(False, True, int(AuxiliaryItem.MAGNIFIER), True))
        self.assertTrue(should_enable_magnifier(True, False, 0, False))


class CaptureGuidesSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1] / "work", prefix="guides-cfg-")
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

    def test_validation_persistence_and_profile_transfer(self):
        defaults = Settings()
        self.assertEqual(defaults.capture_auxiliary_timing, 1)
        self.assertEqual(defaults.capture_auxiliary_lines, 15)

        for field, bad_value in (
            ("capture_auxiliary_timing", -1),
            ("capture_auxiliary_timing", 3),
            ("capture_auxiliary_timing", True),
            ("capture_auxiliary_timing", "1"),
            ("capture_auxiliary_lines", -1),
            ("capture_auxiliary_lines", 32),
            ("capture_auxiliary_lines", False),
        ):
            with self.subTest(field=field, bad_value=bad_value), self.assertRaises(ValueError):
                replace(defaults, **{field: bad_value}).validate()

        saved = Settings(capture_auxiliary_timing=2, capture_auxiliary_lines=31, desktop_toolbar_mode=0)
        saved.save()
        loaded = Settings.load()
        self.assertEqual(loaded.capture_auxiliary_timing, 2)
        self.assertEqual(loaded.capture_auxiliary_lines, 31)

        profile = self.root / "guides-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertEqual(imported.capture_auxiliary_timing, 2)
        self.assertEqual(imported.capture_auxiliary_lines, 31)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

    def test_settings_dialog_controls_bolding_and_restore(self):
        initial = Settings(capture_auxiliary_timing=2, capture_auxiliary_lines=17, settings_nondefault_plain=False)
        dialog = SettingsDialog(initial)
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)

        timing_combo = dialog.extra_controls["capture_auxiliary_timing"]
        lines_combo = dialog.extra_controls["capture_auxiliary_lines"]
        self.assertEqual(timing_combo.currentData(), 2)
        self.assertEqual(lines_combo.value(), 17)
        self.assertTrue(timing_combo._settings_label.font().bold())
        self.assertTrue(lines_combo._settings_label.font().bold())

        lines_combo.toggle_row(2)  # toggle bit 4 (SELECTION_BORDER) -> 21
        self.assertEqual(dialog.candidate().capture_auxiliary_lines, 21)
        self.assertEqual(emitted[-1].capture_auxiliary_lines, 21)

        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertEqual(dialog.candidate().capture_auxiliary_timing, 1)
        self.assertEqual(dialog.candidate().capture_auxiliary_lines, 15)
        self.assertFalse(timing_combo._settings_label.font().bold())
        self.assertFalse(lines_combo._settings_label.font().bold())


class CaptureGuidesOverlayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        geometry = self.app.primaryScreen().geometry()
        self.width = max(400, geometry.width())
        self.height = max(300, geometry.height())
        self.mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, self.width, self.height),
            PixelRect(geometry.x(), geometry.y(), self.width, self.height),
            1,
        )
        self.image = QImage(self.width, self.height, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#000000"))
        for y in range(self.height):
            for x in range(self.width // 2, self.width):
                self.image.setPixelColor(x, y, QColor("#ffffff"))
        self.sessions = []

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def make_session(self, cursor=(150, 120), **pref_overrides):
        defaults = dict(
            capture_mask_color="#00000000",
            capture_border_color_mode="color",
            capture_border_color="#ffff0000",
            capture_border_width=4,
            capture_anchor_display=0,
            capture_show_info=False,
            capture_show_magnifier=False,
            capture_auxiliary_timing=1,
            capture_auxiliary_lines=15,
        )
        defaults.update(pref_overrides)
        preferences = Settings(**defaults)
        with patch("ui.overlay.cursor_position", return_value=cursor):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image.copy(), "synthetic")],
                10_000_000,
                preferences=preferences,
            )
            session.cursor = cursor
            session.show()
        session.timer.stop()
        self.app.processEvents()
        self.sessions.append(session)
        return session

    def send_key(self, window, event_type, key, modifiers=Qt.KeyboardModifier.NoModifier, auto_repeat=False):
        event = QKeyEvent(event_type, key, modifiers, "", auto_repeat)
        self.app.sendEvent(window, event)

    def has_red_pixel(self, image: QImage, x0: int, y0: int, x1: int, y1: int) -> bool:
        for y in range(max(0, y0), min(image.height(), y1 + 1)):
            for x in range(max(0, x0), min(image.width(), x1 + 1)):
                color = image.pixelColor(x, y)
                if color.red() >= 220 and color.green() <= 40 and color.blue() <= 40:
                    return True
        return False

    def test_timing_modes_and_alt_toggle_without_breaking_alt_drag(self):
        never = self.make_session(capture_auxiliary_timing=0)
        self.assertFalse(never.show_auxiliary)
        self.send_key(never.windows[0], QEvent.Type.KeyPress, Qt.Key.Key_Alt, Qt.KeyboardModifier.AltModifier)
        self.assertFalse(never.show_auxiliary)

        press_alt = self.make_session(capture_auxiliary_timing=1)
        win = press_alt.windows[0]
        self.assertFalse(press_alt.show_auxiliary)
        self.send_key(win, QEvent.Type.KeyPress, Qt.Key.Key_Alt, Qt.KeyboardModifier.AltModifier, auto_repeat=True)
        self.assertFalse(press_alt.show_auxiliary)
        self.send_key(win, QEvent.Type.KeyPress, Qt.Key.Key_Alt, Qt.KeyboardModifier.AltModifier)
        self.assertTrue(press_alt.show_auxiliary)
        self.send_key(win, QEvent.Type.KeyRelease, Qt.Key.Key_Alt)
        self.assertTrue(press_alt.show_auxiliary)
        self.send_key(win, QEvent.Type.KeyPress, Qt.Key.Key_Alt, Qt.KeyboardModifier.AltModifier)
        self.assertFalse(press_alt.show_auxiliary)
        self.send_key(win, QEvent.Type.KeyRelease, Qt.Key.Key_Alt)

        # Ctrl+Alt does not toggle auxiliary lines.
        self.send_key(
            win,
            QEvent.Type.KeyPress,
            Qt.Key.Key_Alt,
            Qt.KeyboardModifier.AltModifier | Qt.KeyboardModifier.ControlModifier,
        )
        self.assertFalse(press_alt.show_auxiliary)
        self.send_key(win, QEvent.Type.KeyRelease, Qt.Key.Key_Alt)

        # Alt during active drag drives symmetric resize without flipping show_auxiliary.
        press_alt.selection = PixelRect(120, 100, 101, 81)
        press_alt.begin_drag((220, 140))
        press_alt.update_drag((240, 140))
        self.send_key(win, QEvent.Type.KeyPress, Qt.Key.Key_Alt, Qt.KeyboardModifier.AltModifier)
        self.assertFalse(press_alt.show_auxiliary)
        self.assertEqual(press_alt.selection, PixelRect(100, 100, 141, 81))
        self.send_key(win, QEvent.Type.KeyRelease, Qt.Key.Key_Alt)
        self.assertEqual(press_alt.selection, PixelRect(120, 100, 121, 81))
        press_alt.end_drag((240, 140))

        always = self.make_session(capture_auxiliary_timing=2)
        self.assertTrue(always.show_auxiliary)
        self.send_key(always.windows[0], QEvent.Type.KeyPress, Qt.Key.Key_Alt, Qt.KeyboardModifier.AltModifier)
        self.assertFalse(always.show_auxiliary)

    def test_visual_guide_lines_pixels_and_mouse_inversion(self):
        # 1. Mouse indicator line: inverts black -> white on left, white -> black on right, and follows MouseMove.
        session = self.make_session(
            cursor=(100, 120),
            capture_auxiliary_timing=2,
            capture_auxiliary_lines=int(AuxiliaryItem.MOUSE_LINE),
        )
        win = session.windows[0]
        rendered = win.grab().toImage()
        self.assertEqual(rendered.pixelColor(20, 120).name(), "#ffffff")
        self.assertEqual(rendered.pixelColor(self.width - 20, 120).name(), "#000000")
        self.assertEqual(rendered.pixelColor(100, 20).name(), "#ffffff")
        self.assertEqual(rendered.pixelColor(20, 20).name(), "#000000")

        move_event = QMouseEvent(
            QEvent.Type.MouseMove,
            QPointF(140, 180),
            QPointF(140, 180),
            Qt.MouseButton.NoButton,
            Qt.MouseButton.NoButton,
            Qt.KeyboardModifier.NoModifier,
        )
        with patch("ui.overlay.cursor_position", return_value=(140, 180)):
            self.app.sendEvent(win, move_event)
        moved = win.grab().toImage()
        self.assertEqual(moved.pixelColor(20, 120).name(), "#000000")
        self.assertEqual(moved.pixelColor(20, 180).name(), "#ffffff")
        self.assertEqual(moved.pixelColor(140, 20).name(), "#ffffff")

        # 2. Selection border extended dashed lines outside selection.
        border_session = self.make_session(
            capture_auxiliary_timing=2,
            capture_auxiliary_lines=int(AuxiliaryItem.SELECTION_BORDER),
            capture_border_width=4,
        )
        border_session.selection = PixelRect(120, 100, 120, 90)
        border_session.show_selection_tools()
        b_img = border_session.windows[0].grab().toImage()
        self.assertTrue(self.has_red_pixel(b_img, 116, 10, 120, 60))
        self.assertTrue(self.has_red_pixel(b_img, 10, 96, 60, 100))

        # 3. Selection center dashed lines outside selection.
        center_session = self.make_session(
            capture_auxiliary_timing=2,
            capture_auxiliary_lines=int(AuxiliaryItem.SELECTION_CENTER),
            capture_border_width=4,
        )
        center_session.selection = PixelRect(120, 100, 120, 90)  # center (180, 145)
        center_session.show_selection_tools()
        c_img = center_session.windows[0].grab().toImage()
        self.assertTrue(self.has_red_pixel(c_img, 178, 10, 182, 60))
        self.assertTrue(self.has_red_pixel(c_img, 10, 143, 60, 147))

        # 4. Rule of thirds grid strictly inside selection.
        thirds_session = self.make_session(
            capture_auxiliary_timing=2,
            capture_auxiliary_lines=int(AuxiliaryItem.THIRDS_GRID),
            capture_border_width=4,
        )
        thirds_session.selection = PixelRect(120, 100, 120, 90)  # x1=160, x2=200, y1=130, y2=160
        thirds_session.show_selection_tools()
        t_img = thirds_session.windows[0].grab().toImage()
        self.assertTrue(self.has_red_pixel(t_img, 158, 110, 162, 180))
        self.assertFalse(self.has_red_pixel(t_img, 158, 10, 162, 80))

    def test_auxiliary_magnifier_flag_override_and_annotation_fallback(self):
        # Global magnifier off, auxiliary magnifier bit on -> shows when auxiliary active, falls back on tool.
        s1 = self.make_session(
            capture_show_magnifier=False,
            capture_auxiliary_timing=2,
            capture_auxiliary_lines=int(AuxiliaryItem.MAGNIFIER),
        )
        win1 = s1.windows[0]
        self.assertTrue(win1.should_show_magnifier())
        self.assertTrue(win1.magnifier.isVisible())

        self.send_key(win1, QEvent.Type.KeyPress, Qt.Key.Key_Alt, Qt.KeyboardModifier.AltModifier)
        self.assertFalse(win1.should_show_magnifier())
        self.assertTrue(win1.magnifier.isHidden())

        self.send_key(win1, QEvent.Type.KeyPress, Qt.Key.Key_Alt, Qt.KeyboardModifier.AltModifier)
        self.assertTrue(win1.should_show_magnifier())
        s1.selection = PixelRect(80, 80, 120, 100)
        s1.set_active_tool("geometry")
        self.assertFalse(win1.should_show_magnifier())

        # Global magnifier on, auxiliary magnifier bit off -> hides while auxiliary active, restores on Alt off.
        s2 = self.make_session(
            capture_show_magnifier=True,
            capture_auxiliary_timing=2,
            capture_auxiliary_lines=int(AuxiliaryItem.MOUSE_LINE),
        )
        win2 = s2.windows[0]
        self.assertFalse(win2.should_show_magnifier())
        self.send_key(win2, QEvent.Type.KeyPress, Qt.Key.Key_Alt, Qt.KeyboardModifier.AltModifier)
        self.assertTrue(win2.should_show_magnifier())

    def test_pixel_purity_for_color_copy_and_exported_image(self):
        cursor = (150, 120)
        expected = QColor(18, 171, 52)
        session = self.make_session(
            cursor=cursor,
            capture_show_magnifier=True,
            capture_auxiliary_timing=2,
            capture_auxiliary_lines=ALL_AUXILIARY_ITEMS,
        )
        session.frames[0].image.setPixelColor(*cursor, expected)
        session.selection = PixelRect(100, 80, 140, 110)
        session.show_selection_tools()
        self.assertEqual(session.magnifier_sample(), expected)
        self.send_key(session.windows[0], QEvent.Type.KeyPress, Qt.Key.Key_C)
        self.assertEqual(self.app.clipboard().text(), "rgb(18, 171, 52)")
        self.assertFalse(session.active)

        export_session = self.make_session(
            cursor=cursor,
            capture_auxiliary_timing=2,
            capture_auxiliary_lines=ALL_AUXILIARY_ITEMS,
        )
        export_session.selection = PixelRect(100, 80, 120, 90)
        captured = []
        export_session.completed.connect(lambda image, *_: captured.append(image))
        export_session.commit("copy")
        self.assertEqual(len(captured), 1)
        out = captured[0]
        self.assertEqual(out.pixelColor(0, 0).name(), "#000000")
        self.assertEqual(out.pixelColor(50, 40).name(), "#000000")
        self.assertEqual(out.pixelColor(119, 89).name(), "#000000")
