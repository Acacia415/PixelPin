"""Qt synthetic events only: toolbar drag must never alter captured pixels."""
import os
import unittest
from unittest.mock import patch

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication, QWidget

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from ui.overlay import CaptureSession
from ui.theme import apply_theme


class ToolbarDragTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        geometry = self.app.primaryScreen().geometry()
        image = QImage(geometry.size(), QImage.Format.Format_RGB32)
        image.fill(QColor('#123456'))
        mapping = ScreenMapping('synthetic', PixelRect(0, 0, image.width(), image.height()),
            PixelRect(geometry.x(), geometry.y(), image.width(), image.height()), 1)
        with patch('ui.overlay.cursor_position', return_value=(100, 100)):
            self.session = CaptureSession(self.app, [ScreenFrame(mapping, image, 'synthetic')], 10_000_000)
        self.session.selection = PixelRect(100, 160, 201, 101)
        self.session.show()
        self.session.timer.stop()
        self.session.show_selection_tools()
        self.window = self.session.windows[0]
        self.grip = self.window.toolbar_grip

    def tearDown(self):
        if self.session.active:
            self.session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def mouse(self, kind, global_position, button, buttons):
        event = QMouseEvent(kind, QPointF(8, 14), QPointF(*global_position), button, buttons,
                            Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(self.grip, event)

    def drag(self, dx=120, dy=-50):
        origin = self.window.toolbar.pos()
        self.mouse(QEvent.Type.MouseButtonPress, (1000, 900), Qt.MouseButton.LeftButton, Qt.MouseButton.LeftButton)
        self.mouse(QEvent.Type.MouseMove, (1000 + dx, 900 + dy), Qt.MouseButton.NoButton, Qt.MouseButton.LeftButton)
        self.mouse(QEvent.Type.MouseButtonRelease, (1000 + dx, 900 + dy), Qt.MouseButton.LeftButton, Qt.MouseButton.NoButton)
        return origin

    def test_global_delta_moves_only_toolbar_and_keeps_keyboard_capture(self):
        original = self.session.selection
        origin = self.drag()
        self.assertEqual(self.window.toolbar.pos(), origin + QPointF(120, -50).toPoint())
        self.assertIs(self.session.manual_toolbar_owner, self.window)
        self.assertEqual(self.session.selection, original)
        self.assertIs(QWidget.keyboardGrabber(), self.window)
        results = []
        self.session.completed.connect(lambda image, rect, action: results.append((image, rect)))
        self.session.commit('copy')
        self.assertEqual(results[0][1], original)
        self.assertEqual((results[0][0].width(), results[0][0].height()), (201, 101))
        self.assertEqual(results[0][0].pixelColor(200, 100), QColor('#123456'))

    def test_manual_position_survives_selection_changes_and_named_hiding(self):
        self.drag()
        manual = self.window.toolbar.pos()
        self.session.nudge(20, 0, 'move')
        self.session.begin_drag((400, 400))
        self.session.end_drag((600, 550))
        self.assertEqual(self.window.toolbar.pos(), manual)
        self.session.toggle_toolbar()
        self.assertTrue(self.window.toolbar.isHidden())
        self.session.toggle_toolbar()
        self.assertEqual(self.window.toolbar.pos(), manual)
        self.assertFalse(self.window.toolbar.isHidden())

    def test_double_click_restores_automatic_without_committing_selection(self):
        self.drag()
        self.session.nudge(20, 0, 'move')
        manual = self.window.toolbar.pos()
        results = []
        self.session.completed.connect(lambda *args: results.append(args))
        self.mouse(QEvent.Type.MouseButtonDblClick, (1120, 850), Qt.MouseButton.LeftButton, Qt.MouseButton.LeftButton)
        self.assertIsNone(self.session.manual_toolbar_owner)
        self.assertIsNone(self.window.manual_toolbar_position)
        self.assertNotEqual(self.window.toolbar.pos(), manual)
        self.assertTrue(self.session.active)
        self.assertFalse(results)

    def test_only_left_drag_and_fresh_press_can_move_the_toolbar(self):
        origin = self.window.toolbar.pos()
        self.mouse(QEvent.Type.MouseMove, (1100, 900), Qt.MouseButton.NoButton, Qt.MouseButton.LeftButton)
        self.assertIsNone(self.session.manual_toolbar_owner)
        self.mouse(QEvent.Type.MouseButtonPress, (1000, 900), Qt.MouseButton.LeftButton, Qt.MouseButton.LeftButton)
        self.mouse(QEvent.Type.MouseMove, (1100, 900), Qt.MouseButton.NoButton,
                   Qt.MouseButton.LeftButton | Qt.MouseButton.RightButton)
        self.assertEqual(self.window.toolbar.pos(), origin)
        self.session.toggle_toolbar()
        self.session.toggle_toolbar()
        self.mouse(QEvent.Type.MouseMove, (1100, 900), Qt.MouseButton.NoButton, Qt.MouseButton.LeftButton)
        self.assertEqual(self.window.toolbar.pos(), origin)
        self.assertIsNone(self.session.manual_toolbar_owner)

    def test_manual_position_is_not_clamped_by_automatic_layout(self):
        self.drag(-500, -500)
        manual = self.window.toolbar.pos()
        self.assertLess(manual.x(), 0)
        self.session.show_selection_tools()
        self.assertEqual(self.window.toolbar.pos(), manual)
        self.session.reset_toolbar_position()
        self.assertGreaterEqual(self.window.toolbar.x(), 0)

    def test_fullscreen_auto_toolbar_avoids_information_and_escape_still_cancels(self):
        self.session.selection = self.session.bounds
        self.session.show_selection_tools()
        info = self.window.information_geometry(self.session.selection)
        self.assertFalse(info.intersects(self.window.toolbar.geometry().toRectF()))
        self.assertGreaterEqual(self.window.toolbar.y(), 0)
        self.assertLess(self.window.toolbar.geometry().bottom(), self.window.height())
        self.app.sendEvent(self.window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.assertFalse(self.session.active)
