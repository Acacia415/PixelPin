"""Synthetic button events: no global hotkeys or Windows input injection."""
import os
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PySide6.QtCore import QEvent, QPoint, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication, QWidget

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from ui.overlay import CaptureSession
from ui.theme import apply_theme


class CaptureToolbarTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        geometry = self.app.primaryScreen().geometry()
        self.image = QImage(geometry.size(), QImage.Format.Format_RGB32)
        self.image.fill(QColor("#123456"))
        self.image.setPixelColor(59, 49, QColor("#abcdef"))
        self.mapping = ScreenMapping("synthetic", PixelRect(0, 0, self.image.width(), self.image.height()),
                                     PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height()), 1)
        self.sessions = []

    def session(self):
        with patch("ui.overlay.cursor_position", return_value=(100, 100)):
            session = CaptureSession(self.app, [ScreenFrame(self.mapping, self.image, "synthetic")], 10_000_000)
        self.sessions.append(session)
        session.selection = PixelRect(10, 20, 50, 30)
        session.show()
        session.timer.stop()
        session.show_selection_tools()
        self.app.processEvents()
        return session

    def mouse(self, button, kind, point):
        pressed = kind == QEvent.Type.MouseButtonPress
        event = QMouseEvent(kind, QPointF(point), QPointF(button.mapToGlobal(point)),
                            Qt.MouseButton.LeftButton,
                            Qt.MouseButton.LeftButton if pressed else Qt.MouseButton.NoButton,
                            Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(button, event)

    def click(self, button):
        point = button.rect().center()
        self.mouse(button, QEvent.Type.MouseButtonPress, point)
        self.mouse(button, QEvent.Type.MouseButtonRelease, point)

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def test_icon_actions_emit_once_with_unmodified_source_pixels(self):
        for action in ("pin", "save", "copy"):
            with self.subTest(action=action):
                session = self.session()
                results = []
                session.completed.connect(lambda image, rect, value: results.append((image, rect, value)))
                self.click(session.windows[0].toolbar.buttons[action])
                self.assertFalse(session.active)
                self.assertEqual(len(results), 1)
                image, rect, value = results[0]
                self.assertEqual((rect, value), (PixelRect(10, 20, 50, 30), action))
                self.assertEqual((image.width(), image.height()), (50, 30))
                self.assertEqual(image.pixelColor(0, 0), QColor("#123456"))
                self.assertEqual(image.pixelColor(49, 29), QColor("#abcdef"))

    def test_close_icon_cancels_without_exporting(self):
        session = self.session()
        exports, cancels = [], []
        session.completed.connect(lambda *args: exports.append(True))
        session.cancelled.connect(lambda: cancels.append(True))
        self.click(session.windows[0].toolbar.buttons["cancel"])
        self.assertFalse(session.active)
        self.assertEqual(cancels, [True])
        self.assertEqual(exports, [])

    def test_abandoned_button_press_keeps_selection_and_escape_capture(self):
        session = self.session()
        window = session.windows[0]
        button = window.toolbar.buttons["copy"]
        exports = []
        session.completed.connect(lambda *args: exports.append(True))
        self.mouse(button, QEvent.Type.MouseButtonPress, button.rect().center())
        self.assertIs(QWidget.keyboardGrabber(), window)
        self.mouse(button, QEvent.Type.MouseButtonRelease, QPoint(-8, -8))
        self.assertTrue(session.active)
        self.assertFalse(exports)
        self.assertEqual(session.selection, PixelRect(10, 20, 50, 30))
        self.app.sendEvent(QWidget.keyboardGrabber(),
                           QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.assertFalse(session.active)
        self.assertFalse(exports)
