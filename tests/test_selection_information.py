"""Synthetic selection editing; no real desktop input, hotkeys or clipboard."""
import os
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication, QWidget

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.selection import fit_rect
from ui.overlay import CaptureSession
from ui.selection_info import SelectionEditor, measurement_text
from ui.theme import apply_theme


class SelectionInformationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.sessions = []
        self.editors = []

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        for editor in self.editors:
            editor.close()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def session(self, physical=None):
        geometry = self.app.primaryScreen().geometry()
        physical = physical or PixelRect(0, 0, geometry.width(), geometry.height())
        mapping = ScreenMapping("synthetic", physical,
            PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height()),
            physical.width / geometry.width())
        image = QImage(physical.width, physical.height, QImage.Format.Format_RGB32)
        image.fill(QColor("#123456"))
        with patch("ui.overlay.cursor_position", return_value=(physical.x + 100, physical.y + 100)):
            session = CaptureSession(self.app, [ScreenFrame(mapping, image, "synthetic")], 10_000_000)
        self.sessions.append(session)
        return session

    def editor(self, rect=PixelRect(-200, 50, 200, 100), bounds=PixelRect(-500, 0, 1300, 800)):
        editor = SelectionEditor(rect, bounds)
        self.editors.append(editor)
        return editor

    def test_measurements_use_physical_pixels_and_signed_origin(self):
        self.assertEqual(measurement_text(PixelRect(-123, -45, 201, 101)), "-123,-45  201 × 101  px")
        session = self.session(PixelRect(-1600, -200, 1600, 1600))
        session.selection = PixelRect(-1500, -100, 200, 100)
        window = session.windows[0]
        window.grab()
        self.assertEqual(session.information_owner(session.selection), window)
        self.assertTrue(window.rect().contains(window.information_rect.toAlignedRect()))

    def test_information_bar_stays_inside_at_top_and_right_edges(self):
        session = self.session()
        window = session.windows[0]
        for rect in (PixelRect(0, 0, 1, 1), PixelRect(window.width() - 1, 0, 1, 1), session.bounds):
            with self.subTest(rect=rect):
                session.selection = rect
                window.grab()
                self.assertFalse(window.information_rect.isEmpty())
                self.assertTrue(window.rect().contains(window.information_rect.toAlignedRect()))

    def test_clicking_information_opens_editor_without_starting_drag(self):
        session = self.session()
        session.selection = PixelRect(50, 80, 201, 101)
        window = session.windows[0]
        window.grab()
        point = window.information_rect.center()
        event = QMouseEvent(QEvent.Type.MouseButtonPress, point, point,
            Qt.MouseButton.LeftButton, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(window, event)
        self.assertIsNotNone(session.measurement_editor)
        self.assertFalse(session.dragging)
        session.edit_measurements(window)  # A second click cannot open a second editor.
        self.assertEqual(session.measurement_editor.width_input.value(), 201)

    def test_accept_editor_changes_exported_pixels_and_restores_keyboard(self):
        session = self.session()
        session.show()
        session.timer.stop()
        session.selection = PixelRect(50, 60, 201, 101)
        window = session.windows[0]
        session.edit_measurements(window)
        editor = session.measurement_editor
        self.assertIsNone(QWidget.keyboardGrabber())
        editor.width_input.setValue(83)
        editor.height_input.setValue(47)
        editor.x_input.setValue(20)
        editor.y_input.setValue(30)
        results = []
        session.completed.connect(lambda image, rect, action: results.append((image, rect, action)))
        session.commit("copy")
        self.assertFalse(results)
        editor.accept()
        self.assertIsNone(session.measurement_editor)
        self.assertIs(QWidget.keyboardGrabber(), window)
        self.assertEqual(session.selection, PixelRect(20, 30, 83, 47))
        session.commit("copy")
        self.assertEqual(results[0][1:], (PixelRect(20, 30, 83, 47), "copy"))
        self.assertEqual((results[0][0].width(), results[0][0].height()), (83, 47))
        self.assertEqual(results[0][0].pixelColor(82, 46), QColor("#123456"))

    def test_cancel_editor_preserves_selection_and_escape_exits_capture(self):
        session = self.session()
        original = session.selection = PixelRect(50, 60, 201, 101)
        session.edit_measurements(session.windows[0])
        session.measurement_editor.width_input.setValue(83)
        session.measurement_editor.reject()
        self.assertEqual(session.selection, original)
        self.assertTrue(session.active)
        session.edit_measurements(session.windows[0])
        cancelled = []
        session.cancelled.connect(lambda: cancelled.append(True))
        self.app.sendEvent(session.measurement_editor, QKeyEvent(QEvent.Type.KeyPress,
            Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.assertFalse(session.active)
        self.assertIsNone(session.measurement_editor)
        self.assertEqual(cancelled, [True])

    def test_ratio_swap_and_disabled_fields(self):
        editor = self.editor()
        editor.lock_ratio.setChecked(True)
        editor.width_input.setValue(400)
        self.assertEqual(editor.height_input.value(), 200)
        editor.height_input.setValue(150)
        self.assertEqual(editor.width_input.value(), 300)
        editor.swap_dimensions()
        self.assertEqual((editor.width_input.value(), editor.height_input.value()), (150, 300))
        editor.width_input.setValue(100)
        self.assertEqual(editor.height_input.value(), 200)
        editor.size_enabled.setChecked(False)
        editor.position_enabled.setChecked(False)
        self.assertEqual(editor.requested_rect(), editor.original)

    def test_fit_preserves_size_and_negative_origin_at_desktop_boundary(self):
        bounds = PixelRect(-500, -200, 1300, 1000)
        self.assertEqual(fit_rect(PixelRect(799, 799, 200, 100), bounds), PixelRect(600, 700, 200, 100))
        self.assertEqual(fit_rect(PixelRect(-800, -300, 200, 100), bounds), PixelRect(-500, -200, 200, 100))
        self.assertEqual(fit_rect(PixelRect(-800, -300, 2000, 2000), bounds), bounds)

    def test_editor_input_uses_desktop_bounds_and_applies_uncommitted_text(self):
        editor = self.editor()
        editor.x_input.setValue(-400)
        editor.y_input.setValue(799)
        editor.width_input.lineEdit().setText("83")
        self.assertEqual(editor.requested_rect(), PixelRect(-400, 700, 83, 100))
        editor.lock_ratio.setChecked(True)
        editor.width_input.setValue(editor.bounds.width)
        rect = editor.requested_rect()
        self.assertLessEqual(rect.width, editor.bounds.width)
        self.assertLessEqual(rect.height, editor.bounds.height)

    def test_editor_freezes_other_selection_commands_and_keeps_space_hidden(self):
        session = self.session()
        original = session.selection = PixelRect(50, 60, 201, 101)
        session.toggle_toolbar()
        session.edit_measurements(session.windows[0])
        session.begin_drag((100, 100))
        session.nudge(1, 0, "move")
        session.select_screen()
        self.assertEqual(session.selection, original)
        session.measurement_editor.accept()
        self.assertTrue(session.toolbar_hidden)
        self.assertTrue(session.windows[0].toolbar.isHidden())
