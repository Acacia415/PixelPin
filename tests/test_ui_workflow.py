"""Qt event/component tests. The offscreen plugin never injects Windows input."""
import os
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.theme import apply_theme


class UIWorkflowTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        screen = self.app.primaryScreen()
        geometry = screen.geometry()
        self.mapping = ScreenMapping("synthetic", PixelRect(0, 0, geometry.width(), geometry.height()),
                                     PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height()), 1)
        self.image = QImage(geometry.size(), QImage.Format.Format_RGB32)
        self.image.fill(QColor("#123456"))
        self.sessions = []

    def session(self):
        with patch("ui.overlay.cursor_position", return_value=(100, 100)):
            session = CaptureSession(self.app, [ScreenFrame(self.mapping, self.image, "synthetic")], 10_000_000)
        session.cursor = (100, 100)
        self.sessions.append(session)
        return session

    def key(self, window, key, modifiers=Qt.KeyboardModifier.NoModifier):
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, key, modifiers))

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def test_overlay_paints_and_keeps_window_alive_until_cancel(self):
        session = self.session()
        session.show()
        session.timer.stop()
        self.app.processEvents()
        self.assertEqual(len(session.windows), 1)
        self.assertTrue(session.windows[0].isVisible())
        rendered = session.windows[0].grab().toImage()
        self.assertFalse(rendered.isNull())
        self.assertEqual(rendered.size(), self.image.size())
        cancelled = []
        session.cancelled.connect(lambda: cancelled.append(True))
        self.key(session.windows[0], Qt.Key.Key_Escape)
        self.assertFalse(session.active)
        self.assertEqual(cancelled, [True])

    def test_drag_toolbar_and_enter_emit_exact_raw_pixels(self):
        session = self.session()
        results = []
        session.completed.connect(lambda image, rect, action: results.append((image, rect, action)))
        session.begin_drag((50, 60))
        session.end_drag((250, 160))
        self.assertEqual(session.selection, PixelRect(50, 60, 201, 101))
        window = session.windows[0]
        self.assertFalse(window.toolbar.isHidden())
        self.assertGreaterEqual(window.toolbar.x(), 0)
        self.assertLessEqual(window.toolbar.geometry().right(), window.width())
        self.key(window, Qt.Key.Key_Return)
        self.assertEqual(results[0][1:], (PixelRect(50, 60, 201, 101), "copy"))
        self.assertEqual(results[0][0].size().width(), 201)
        self.assertEqual(results[0][0].pixelColor(0, 0), QColor("#123456"))
        self.assertFalse(session.active)

    def test_mouse_events_use_physical_positions_and_release_finalizes_selection(self):
        session = self.session()
        window = session.windows[0]
        with patch("ui.overlay.cursor_position", return_value=(60, 70)):
            event = QMouseEvent(QEvent.Type.MouseButtonPress, QPointF(60, 70), QPointF(60, 70),
                                Qt.MouseButton.LeftButton, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier)
            self.app.sendEvent(window, event)
        self.assertTrue(session.dragging)
        with patch("ui.overlay.cursor_position", return_value=(260, 170)):
            event = QMouseEvent(QEvent.Type.MouseButtonRelease, QPointF(260, 170), QPointF(260, 170),
                                Qt.MouseButton.LeftButton, Qt.MouseButton.NoButton, Qt.KeyboardModifier.NoModifier)
            self.app.sendEvent(window, event)
        self.assertFalse(session.dragging)
        self.assertEqual(session.selection, PixelRect(60, 70, 201, 101))

    def test_pointer_poll_handles_release_after_crossing_to_another_window(self):
        session = self.session()
        session.begin_drag((50, 60))
        with patch("ui.overlay.cursor_position", return_value=(350, 260)), patch("ui.overlay.left_button_down", return_value=False):
            session.tick()
        self.assertFalse(session.dragging)
        self.assertEqual(session.selection, PixelRect(50, 60, 301, 201))

    def test_control_c_copies_image_instead_of_color(self):
        session = self.session()
        result = []
        session.completed.connect(lambda image, rect, action: result.append(action))
        session.begin_drag((1, 1))
        session.end_drag((8, 8))
        self.key(session.windows[0], Qt.Key.Key_C, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual(result, ["copy"])

    def test_pin_and_save_shortcuts_are_distinct_actions(self):
        for key, modifiers, action in [(Qt.Key.Key_T, Qt.KeyboardModifier.ControlModifier, "pin"),
                                        (Qt.Key.Key_S, Qt.KeyboardModifier.ControlModifier, "save")]:
            with self.subTest(action=action):
                session = self.session()
                results = []
                session.completed.connect(lambda image, rect, value: results.append(value))
                session.begin_drag((0, 0))
                session.end_drag((40, 30))
                self.key(session.windows[0], key, modifiers)
                self.assertEqual(results, [action])

    def test_color_copy_uses_frozen_source_not_dimmed_overlay(self):
        for switch_hex, expected in [(False, "rgb(18, 52, 86)"), (True, "#123456")]:
            with self.subTest(switch_hex=switch_hex):
                session = self.session()
                window = session.windows[0]
                session.show()
                session.timer.stop()
                if switch_hex:
                    self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Shift, Qt.KeyboardModifier.ShiftModifier))
                    self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyRelease, Qt.Key.Key_Shift, Qt.KeyboardModifier.NoModifier))
                self.key(window, Qt.Key.Key_C)
                self.assertEqual(self.app.clipboard().text(), expected)
                self.assertFalse(session.active)

    def test_right_click_does_not_cancel_session_to_prevent_accidental_close(self):
        session = self.session()
        completed = []
        session.completed.connect(lambda *args: completed.append(True))
        event = QMouseEvent(QEvent.Type.MouseButtonPress, QPointF(10, 10), QPointF(10, 10),
                            Qt.MouseButton.RightButton, Qt.MouseButton.RightButton, Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(session.windows[0], event)
        self.assertTrue(session.active)
        self.assertEqual(completed, [])
        session.cancel()

    def test_pin_close_emits_once_and_retains_image_pixels(self):
        from utils.settings import Settings

        pin = PinWindow(self.image, preferences=Settings(pin_confirmation_flags=0))
        closed = []
        pin.closed.connect(lambda value: closed.append(value))
        self.assertEqual(pin.image.pixelColor(0, 0), QColor("#123456"))
        self.key(pin, Qt.Key.Key_Escape)
        self.assertEqual(closed, [pin])


if __name__ == "__main__":
    unittest.main()
