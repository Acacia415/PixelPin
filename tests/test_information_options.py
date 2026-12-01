"""Information display choices on synthetic images and simulated DPI maps."""
import os
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication, QWidget

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.measurements import MeasurementOptions, measurement_text
from ui.overlay import CaptureSession
from ui.theme import apply_theme


class MeasurementFormattingTests(unittest.TestCase):
    def test_dp_rounds_signed_halves_without_changing_pixel_rect(self):
        rect = PixelRect(-1, -3, 101, 5)
        mapping = ScreenMapping("2x", PixelRect(-200, -200, 400, 400), PixelRect(0, 0, 200, 200), 2)
        self.assertEqual(measurement_text(rect, MeasurementOptions("dp"), [mapping]), "0,-1  51 × 3  dp")
        self.assertEqual(measurement_text(rect), "-1,-3  101 × 5  px")
        self.assertEqual(rect, PixelRect(-1, -3, 101, 5))

    def test_cross_display_values_use_center_scale_and_global_origin(self):
        left = ScreenMapping("left", PixelRect(-800, 0, 800, 600), PixelRect(-640, 0, 640, 480), 1.25)
        right = ScreenMapping("right", PixelRect(0, 0, 1200, 900), PixelRect(99, 0, 800, 600), 1.5)
        rect = PixelRect(-30, 30, 300, 120)
        self.assertEqual(measurement_text(rect, MeasurementOptions("dp"), [left, right]), "-20,20  200 × 80  dp")
        self.assertEqual(measurement_text(rect, MeasurementOptions("dp", False, False), [left, right]), "200 × 80 ")


class InformationOptionsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        geometry = self.app.primaryScreen().geometry()
        physical = PixelRect(0, 0, geometry.width() * 2, geometry.height() * 2)
        self.mapping = ScreenMapping("simulated 2x", physical,
            PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height()), 2)
        image = QImage(physical.width, physical.height, QImage.Format.Format_RGB32)
        image.fill(QColor("#123456"))
        image.setPixelColor(280, 800, QColor("#abcdef"))
        with patch("ui.overlay.cursor_position", return_value=(300, 500)):
            self.session = CaptureSession(self.app, [ScreenFrame(self.mapping, image, "synthetic")], 10_000_000)
        self.original = self.session.selection = PixelRect(80, 700, 201, 101)
        self.session.show()
        self.session.timer.stop()
        self.session.show_selection_tools()
        self.app.processEvents()
        self.window = self.session.windows[0]
        self.panel = self.window.information_options

    def tearDown(self):
        if self.session.active:
            self.session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def mouse(self, target, kind, point, button=Qt.MouseButton.LeftButton):
        pressed = kind == QEvent.Type.MouseButtonPress
        event = QMouseEvent(kind, QPointF(point), QPointF(target.mapToGlobal(point.toPoint())),
                            button, button if pressed else Qt.MouseButton.NoButton,
                            Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(target, event)

    def click(self, target):
        point = QPointF(target.rect().center())
        self.mouse(target, QEvent.Type.MouseButtonPress, point)
        self.mouse(target, QEvent.Type.MouseButtonRelease, point)

    def hover(self):
        point = self.window.information_geometry(self.session.selection).center()
        self.mouse(self.window, QEvent.Type.MouseMove, point, Qt.MouseButton.NoButton)
        self.assertTrue(self.panel.isVisible())

    def test_choices_resize_panel_keep_unit_and_export_original_pixels(self):
        self.hover()
        changed = []
        self.session.measurement_options_changed.connect(changed.append)
        self.click(self.panel.dp_button)
        self.assertEqual(self.session.information_text(self.original), "40,350  101 × 51  dp")
        self.click(self.panel.position_switch)
        self.assertEqual(self.session.information_text(self.original), "101 × 51  dp")
        expanded_height = self.panel.height()
        self.click(self.panel.unit_switch)
        self.app.processEvents()
        self.assertTrue(self.panel.unit_section.isHidden())
        self.assertLess(self.panel.height(), expanded_height)
        self.assertEqual(self.session.information_text(self.original), "101 × 51 ")
        self.click(self.panel.unit_switch)
        self.assertTrue(self.panel.dp_button.isChecked())
        self.assertEqual(len(changed), 4)
        self.assertIs(QWidget.keyboardGrabber(), self.window)
        self.assertEqual(self.session.selection, self.original)
        exports = []
        self.session.completed.connect(lambda image, rect, action: exports.append((image, rect)))
        self.session.commit("copy")
        image, rect = exports[0]
        self.assertEqual(rect, self.original)
        self.assertEqual((image.width(), image.height()), (201, 101))
        self.assertEqual(image.pixelColor(0, 0), QColor("#123456"))
        self.assertEqual(image.pixelColor(200, 100), QColor("#abcdef"))

    def test_pointer_poll_keeps_popup_through_gap_and_hides_after_leaving(self):
        self.hover()
        anchor = self.window.information_geometry(self.original)
        gap = QPointF(anchor.center().x(), (self.panel.geometry().bottom() + anchor.top()) / 2)
        for point in (gap, QPointF(self.panel.geometry().center())):
            physical = self.mapping.local_to_physical(point.x(), point.y())
            with patch("ui.overlay.cursor_position", return_value=physical):
                self.session.tick()
            self.assertTrue(self.panel.isVisible())
        with patch("ui.overlay.cursor_position", return_value=(1400, 1400)):
            self.session.tick()
        self.assertTrue(self.panel.isHidden())

    def test_editing_dragging_and_escape_close_the_popup(self):
        self.hover()
        point = self.window.information_geometry(self.original).center()
        self.mouse(self.window, QEvent.Type.MouseButtonPress, point)
        self.assertIsNotNone(self.session.measurement_editor)
        self.assertTrue(self.panel.isHidden())
        self.session.measurement_editor.reject()
        self.hover()
        self.session.begin_drag((150, 750))
        self.assertTrue(self.panel.isHidden())
        self.session.end_drag((150, 750))
        self.hover()
        self.app.sendEvent(QWidget.keyboardGrabber(), QKeyEvent(QEvent.Type.KeyPress,
                           Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.assertFalse(self.session.active)

    def test_blank_panel_clicks_do_not_change_selection_or_commit(self):
        self.hover()
        exports = []
        self.session.completed.connect(lambda *args: exports.append(True))
        self.click(self.panel)
        self.mouse(self.panel, QEvent.Type.MouseButtonDblClick, QPointF(8, 8))
        self.assertFalse(self.session.dragging)
        self.assertEqual(self.session.selection, self.original)
        self.assertFalse(exports)
