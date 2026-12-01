"""Magnifier formatting, coordinate modes, placement, visibility, and shortcuts."""
import os
import unittest
from dataclasses import replace
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.magnifier import (
    ColorFormatSpec,
    DEFAULT_COLOR_FORMATS,
    MagnifierContent,
    MagnifierOptions,
    can_use_relative_coordinates,
    enabled_color_formats,
    format_color_value,
    format_magnifier_coordinate,
    magnifier_coordinate,
    magnifier_dimensions,
    magnifier_position,
    next_color_format,
    parse_color_formats,
)
from ui.magnifier_formats import MagnifierFormatsDialog
from ui.overlay import CaptureSession
from ui.theme import apply_theme
from utils.settings import Settings


class MagnifierPureLogicTests(unittest.TestCase):
    def test_default_enabled_formats_and_hex_lowercase_semantics(self):
        enabled = [item.name for item in enabled_color_formats(DEFAULT_COLOR_FORMATS)]
        self.assertEqual(enabled, ["RGB", "#HEX"])
        self.assertEqual(next_color_format("RGB").name, "#HEX")
        self.assertEqual(next_color_format("#HEX").name, "RGB")
        self.assertEqual(format_color_value((196, 196, 196), "RGB"), "rgb(196, 196, 196)")
        self.assertEqual(format_color_value((196, 196, 196), "#HEX"), "#c4c4c4")
        self.assertEqual(format_color_value((196, 196, 196), "HEX"), "c4c4c4")
        self.assertEqual(format_color_value((18, 52, 171), "#%ReX%GrX%BlX"), "#1234AB")
        self.assertEqual(format_color_value((18, 52, 86), "BGR"), "bgr(86, 52, 18)")
        self.assertEqual(format_color_value((255, 0, 0), "HSV"), "hsv(0, 100%, 100%)")
        self.assertEqual(format_color_value((255, 0, 0), "HSL"), "hsl(0, 100%, 50%)")
        rect = PixelRect(937, 493, 581, 331)
        self.assertEqual(
            format_color_value((196, 196, 196), "%Mx,%My %Rx,%Ry %Rw×%Rh", cursor=(1517, 823), selection=rect),
            "1517,823 937,493 581×331",
        )

    def test_coordinate_width_alignment_and_relative_eligibility(self):
        self.assertEqual(format_magnifier_coordinate(1517, 823), "(1517 ,  823)")
        self.assertEqual(format_magnifier_coordinate(-12, 5), "( -12 ,    5)")
        screen = PixelRect(0, 0, 2560, 1440)
        self.assertFalse(can_use_relative_coordinates(None, screen))
        self.assertFalse(can_use_relative_coordinates(screen, screen))
        self.assertFalse(can_use_relative_coordinates(PixelRect(0, 0, 400, 300), screen))
        selection = PixelRect(937, 493, 581, 331)
        self.assertTrue(can_use_relative_coordinates(selection, screen))
        point, is_rel, avail = magnifier_coordinate((1517, 823), selection, screen, relative_enabled=True)
        self.assertEqual((point, is_rel, avail), ((580, 330), True, True))
        point_global, is_rel_off, _ = magnifier_coordinate((1517, 823), selection, screen, relative_enabled=False)
        self.assertEqual((point_global, is_rel_off), ((1517, 823), False))

    def test_cursor_offset_and_screen_edge_flipping(self):
        size_with_p = magnifier_dimensions(True)
        size_without_p = magnifier_dimensions(False)
        self.assertEqual(size_with_p, (165, 187))
        self.assertEqual(size_without_p, (165, 167))
        self.assertEqual(magnifier_position((1517, 823), size_with_p, (2560, 1440)), (1527, 843))
        self.assertEqual(magnifier_position((2500, 1400), size_with_p, (2560, 1440)), (2500 - 10 - 165, 1400 - 20 - 187))


class MagnifierOverlayInteractionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        geometry = self.app.primaryScreen().geometry()
        self.mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, geometry.width(), geometry.height()),
            PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height()),
            1,
        )
        self.image = QImage(geometry.size(), QImage.Format.Format_RGB32)
        self.image.fill(QColor("#123456"))
        self.image.setPixelColor(220, 180, QColor(196, 196, 196))
        self.sessions = []

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def make_session(self, cursor=(220, 180), options=None):
        with patch("ui.overlay.cursor_position", return_value=cursor):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image, "synthetic")],
                10_000_000,
                magnifier_options=options or MagnifierOptions(),
            )
        session.cursor = cursor
        session.show()
        session.timer.stop()
        self.app.processEvents()
        self.sessions.append(session)
        return session

    def tap_shift(self, window):
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Shift, Qt.KeyboardModifier.ShiftModifier))
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyRelease, Qt.Key.Key_Shift, Qt.KeyboardModifier.NoModifier))

    def test_visibility_on_selection_handles_and_hiding_over_toolbar_or_editor(self):
        session = self.make_session(cursor=(220, 180))
        window = session.windows[0]
        self.assertTrue(window.magnifier.testAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents))
        self.assertEqual(window.magnifier.focusPolicy(), Qt.FocusPolicy.NoFocus)
        self.assertTrue(window.should_show_magnifier())
        self.assertTrue(window.magnifier.isVisible())
        self.assertEqual(window.magnifier.height(), 167)

        # Hovering bottom-right corner handle of selection keeps magnifier visible with P hint row
        session.selection = PixelRect(70, 80, 151, 101)
        session.show_selection_tools()
        self.assertTrue(window.should_show_magnifier())
        self.assertTrue(window.magnifier.isVisible())
        self.assertEqual(window.magnifier.height(), 187)
        self.assertGreater(window.children().index(window.magnifier), window.children().index(window.toolbar))

        # Moving cursor over the capture toolbar hides magnifier
        toolbar_center = window.toolbar.geometry().center()
        session.cursor = (toolbar_center.x(), toolbar_center.y())
        session.refresh_magnifiers()
        self.assertFalse(window.should_show_magnifier())
        self.assertTrue(window.magnifier.isHidden())

        # Moving cursor back onto canvas restores magnifier, opening SelectionEditor hides it
        session.cursor = (220, 180)
        session.refresh_magnifiers()
        self.assertTrue(window.should_show_magnifier())
        self.assertTrue(window.magnifier.isVisible())
        session.edit_measurements(window)
        self.assertFalse(window.should_show_magnifier())
        self.assertTrue(window.magnifier.isHidden())
        session.measurement_editor.reject()
        self.assertTrue(window.should_show_magnifier())
        self.assertTrue(window.magnifier.isVisible())

    def test_shift_tap_switches_format_while_shift_drag_and_shift_arrow_do_not(self):
        session = self.make_session(cursor=(220, 180))
        window = session.windows[0]
        self.assertEqual(session.magnifier_options.color_format, "RGB")
        self.assertEqual(session.magnifier_color_text(), "rgb(196, 196, 196)")

        # Bare Shift tap toggles RGB -> #HEX (lowercase)
        self.tap_shift(window)
        self.assertEqual(session.magnifier_options.color_format, "#HEX")
        self.assertEqual(session.magnifier_color_text(), "#c4c4c4")

        # Shift + Left Drag (manual selection) must not flip color format on Shift release
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Shift, Qt.KeyboardModifier.ShiftModifier))
        session.begin_drag((60, 70), manual=True)
        session.end_drag((220, 180))
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyRelease, Qt.Key.Key_Shift, Qt.KeyboardModifier.NoModifier))
        self.assertEqual(session.magnifier_options.color_format, "#HEX")

        # Shift + Arrow (shrink edge) must not flip color format on Shift release
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Shift, Qt.KeyboardModifier.ShiftModifier))
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Right, Qt.KeyboardModifier.ShiftModifier))
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyRelease, Qt.Key.Key_Shift, Qt.KeyboardModifier.NoModifier))
        self.assertEqual(session.magnifier_options.color_format, "#HEX")

        # Inside the unmarked selection, C copies the original pixel in lowercase HEX.
        session.selection = PixelRect(60, 70, 310, 220)
        session.cursor = (220, 180)
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_C, Qt.KeyboardModifier.NoModifier))
        self.assertEqual(self.app.clipboard().text(), "#c4c4c4")
        self.assertFalse(session.active)

    def test_grid_setting_changes_real_pixels_and_power_changes_visible_span(self):
        options = MagnifierOptions(content=int(MagnifierContent.GRID), power=20,
                                   grid_color='#ffff3300', show_shortcut_tips=False)
        session = self.make_session(options=options)
        magnifier = session.windows[0].magnifier
        rendered = magnifier.grab().toImage()
        self.assertEqual((rendered.width(), rendered.height()), (160, 106))
        self.assertEqual(rendered.pixelColor(10, 2), QColor('#ff3300'))
        self.assertEqual(rendered.pixelColor(13, 2), QColor('#123456'))
        self.assertEqual(magnifier.sample_color(), QColor('#c4c4c4'))

    def test_scene_overlay_bits_change_the_sample_without_changing_capture_pixels(self):
        session = self.make_session()
        session.selection = PixelRect(70, 80, 149, 150)
        session.show_selection_tools()
        self.assertEqual(session.magnifier_sample(), self.app.palette().highlight().color())
        session.magnifier_options = replace(session.magnifier_options, content=0)
        session.refresh_magnifiers()
        self.assertEqual(session.magnifier_sample(), QColor('#c4c4c4'))
        self.assertEqual(session.sample(), QColor('#c4c4c4'))

    def test_format_editor_output_drives_sampling_and_shift_order(self):
        editor = MagnifierFormatsDialog('')
        editor.add_row(ColorFormatSpec('拾色', '值 %ReX-%GrX-%BlX @%Mx', True))
        editor.table.item(0, 0).setCheckState(Qt.CheckState.Unchecked)
        editor.table.setCurrentCell(editor.table.rowCount()-1, 1)
        editor.move_format(-1)
        editor.accept()
        formats = parse_color_formats(editor.saved_value)
        self.assertEqual(formats[-2].name, '拾色')
        preferences = replace(Settings(), magnifier_color_formats=editor.saved_value)
        session = self.make_session(options=MagnifierOptions.from_settings(preferences))
        self.assertEqual(session.magnifier_color_text(), '#c4c4c4')
        self.tap_shift(session.windows[0])
        self.assertEqual(session.magnifier_color_text(), '值 C4-C4-C4 @220')
        editor.deleteLater()

    def test_p_switches_relative_coordinates_without_committing_pin(self):
        session = self.make_session(cursor=(220, 180))
        window = session.windows[0]
        commits = []
        session.completed.connect(lambda *args: commits.append(args))

        # Without selection, P does nothing and does not commit pin
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_P, Qt.KeyboardModifier.NoModifier))
        self.assertFalse(session.magnifier_options.relative_coordinates)
        self.assertEqual(commits, [])

        # With valid non-zero selection, P toggles relative coordinates relative to selection top-left
        session.selection = PixelRect(70, 80, 151, 101)
        session.show_selection_tools()
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_P, Qt.KeyboardModifier.NoModifier))
        self.assertTrue(session.magnifier_options.relative_coordinates)
        self.assertEqual(session.magnifier_coordinates(), ((150, 100), True, True))
        self.assertTrue(session.active)
        self.assertEqual(commits, [])

        # Rendered overlay paints cleanly without crashing
        rendered = window.grab().toImage()
        self.assertFalse(rendered.isNull())

        # Full-screen selection disables relative display while preserving stored preference
        session.select_screen()
        self.assertEqual(session.magnifier_coordinates(), ((220, 180), False, False))
        self.assertTrue(session.magnifier_options.relative_coordinates)


if __name__ == "__main__":
    unittest.main()
