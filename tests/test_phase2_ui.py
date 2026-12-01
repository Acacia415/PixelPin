"""Phase 2 event tests on Qt's offscreen platform; no global key injection."""
from dataclasses import replace
import os
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PySide6.QtCore import QEvent, QObject, QPoint, QPointF, Qt, Signal
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent, QWheelEvent
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame
from core.element_detector import Detection
from core.geometry import PixelRect, ScreenMapping
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.theme import apply_theme


class SimulatedDetector(QObject):
    changed = Signal(object)

    def __init__(self):
        super().__init__()
        self.ended, self.paused = False, False

    def begin_session(self, exclude):
        self.exclude = exclude

    def request(self, point):
        self.point = point

    def pause(self):
        self.paused = True

    def end_session(self):
        self.ended = True


class Phase2UITests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.objects = []

    def tearDown(self):
        for obj in self.objects:
            if isinstance(obj, CaptureSession):
                if obj.active:
                    obj.cancel()
            else:
                obj.close()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def session(self):
        geometry = self.app.primaryScreen().geometry()
        image = QImage(geometry.size(), QImage.Format.Format_RGB32)
        image.fill(QColor("#123456"))
        mapping = ScreenMapping("synthetic", PixelRect(0, 0, image.width(), image.height()),
                                PixelRect(geometry.x(), geometry.y(), image.width(), image.height()), 1)
        detector = SimulatedDetector()
        with patch("ui.overlay.cursor_position", return_value=(100, 100)):
            session = CaptureSession(self.app, [ScreenFrame(mapping, image, "synthetic")], 10_000_000, detector)
        session.show()
        session.timer.stop()
        self.objects.append(session)
        return session, detector

    def pin(self):
        image = QImage(400, 240, QImage.Format.Format_RGB32)
        image.fill(QColor("#2596be"))
        pin = PinWindow(image)
        self.objects.append(pin)
        return pin

    def key(self, window, key, modifiers=Qt.KeyboardModifier.NoModifier):
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, key, modifiers))

    def test_hover_click_selects_control_and_escape_cancels_helper(self):
        session, detector = self.session()
        rect = PixelRect(70, 80, 160, 90)
        detector.changed.emit(Detection((100, 100), 1, rect, 123, "control", "fixture"))
        self.assertEqual(session.hover.rect, rect)
        session.begin_drag((100, 100))
        session.end_drag((101, 100))
        self.assertEqual(session.selection, rect)
        self.assertTrue(detector.paused)
        self.key(session.windows[0], Qt.Key.Key_Escape)
        self.assertTrue(detector.ended)
        self.assertFalse(session.active)
        self.assertFalse(session.timer.isActive())

    def test_drag_and_shift_override_hover_and_late_results_are_ignored(self):
        for manual, end, expected in [(False, (210, 150), PixelRect(100, 100, 111, 51)),
                                      (True, (100, 100), PixelRect(100, 100, 1, 1))]:
            with self.subTest(manual=manual):
                session, detector = self.session()
                detector.changed.emit(Detection((100, 100), 1, PixelRect(70, 80, 160, 90), 123))
                session.begin_drag((100, 100), manual=manual)
                detector.changed.emit(Detection((100, 100), 2, PixelRect(0, 0, 300, 300), 123))
                self.assertIsNone(session.hover)
                session.end_drag(end)
                self.assertEqual(session.selection, expected)

    def test_outdated_pointer_result_is_ignored(self):
        session, detector = self.session()
        detector.changed.emit(Detection((25, 25), 1, PixelRect(10, 10, 30, 30), 123))
        self.assertIsNone(session.hover)

    def test_zoom_preserves_source_point_under_mouse(self):
        pin = self.pin()
        pin.move(100, 120)
        anchor = QPointF(pin.MARGIN + 120, pin.MARGIN + 80)
        before = QPointF(pin.pos()) + anchor
        pin.set_zoom(2.0, anchor)
        after = QPointF(pin.pos()) + QPointF(pin.MARGIN + 0.3 * pin.content_rect().width(),
                                           pin.MARGIN + (80 / 240) * pin.content_rect().height())
        self.assertLess((after - before).manhattanLength(), 1.1)
        self.assertEqual(pin.content_rect().width(), 800)
        pin.set_zoom(1000)
        self.assertLessEqual(pin.width() - 2 * pin.MARGIN, 8192)

    def test_wheel_zoom_and_ctrl_wheel_opacity_are_separate(self):
        pin = self.pin()
        for modifiers in (Qt.KeyboardModifier.NoModifier, Qt.KeyboardModifier.ControlModifier):
            event = QWheelEvent(QPointF(114, 94), QPointF(300, 300), QPoint(), QPoint(0, -120),
                                Qt.MouseButton.NoButton, modifiers, Qt.ScrollPhase.NoScrollPhase, False)
            self.app.sendEvent(pin, event)
        self.assertAlmostEqual(pin.zoom, 0.9)
        self.assertAlmostEqual(pin.opacity, 0.95)
        pin.set_opacity(-100)
        self.assertEqual(pin.opacity, 0.1)
        pin.set_opacity(100)
        self.assertEqual(pin.opacity, 1)

    def test_edit_selection_then_copy_exports_changed_region(self):
        session, _ = self.session()
        results = []
        session.completed.connect(lambda image, rect, action: results.append((image, rect, action)))
        session.begin_drag((25, 30))
        session.end_drag((225, 150))
        session.begin_drag((100, 90))
        session.end_drag((125, 80))
        self.assertEqual(session.selection, PixelRect(50, 20, 201, 121))
        session.begin_drag((250, 140))
        session.end_drag((290, 170))
        self.assertEqual(session.selection, PixelRect(50, 20, 241, 151))
        self.key(session.windows[0], Qt.Key.Key_Return)
        self.assertEqual(results[0][1:], (PixelRect(50, 20, 241, 151), "copy"))
        self.assertEqual(results[0][0].size().width(), 241)
        self.assertEqual(results[0][0].size().height(), 151)

    def test_arrow_adjustments_toolbar_visibility_and_full_screen(self):
        session, _ = self.session()
        session.begin_drag((50, 60))
        session.end_drag((250, 160))
        window = session.windows[0]
        self.key(window, Qt.Key.Key_Right)
        self.key(window, Qt.Key.Key_Left, Qt.KeyboardModifier.ShiftModifier)
        self.key(window, Qt.Key.Key_Up, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual(session.selection, PixelRect(52, 59, 200, 102))
        self.key(window, Qt.Key.Key_Space)
        self.assertTrue(window.toolbar.isHidden())
        self.key(window, Qt.Key.Key_Space)
        self.assertFalse(window.toolbar.isHidden())
        self.key(window, Qt.Key.Key_A, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual(session.selection, session.frames[0].mapping.physical)

    def test_double_click_and_middle_click_accept_highlight(self):
        for event_type, button, expected in [(QEvent.Type.MouseButtonDblClick, Qt.MouseButton.LeftButton, "copy"),
                                              (QEvent.Type.MouseButtonPress, Qt.MouseButton.MiddleButton, "pin")]:
            with self.subTest(action=expected):
                session, detector = self.session()
                results = []
                session.completed.connect(lambda image, rect, action: results.append(action))
                detector.changed.emit(Detection((100, 100), 1, PixelRect(70, 80, 160, 90), 123))
                event = QMouseEvent(event_type, QPointF(100, 100), QPointF(100, 100), button, button,
                                    Qt.KeyboardModifier.NoModifier)
                with patch("ui.overlay.cursor_position", return_value=(100, 100)):
                    self.app.sendEvent(session.windows[0], event)
                self.assertEqual(results, [expected])

    def test_toolbar_refresh_during_drag_cannot_show_actions(self):
        session, _ = self.session()
        session.begin_drag((50, 60))
        session.end_drag((250, 160))
        window = session.windows[0]
        session.begin_drag((100, 100))
        session.show_selection_tools()
        window.place_toolbar()
        self.assertTrue(window.toolbar.isHidden())
        session.end_drag((120, 110))
        self.assertFalse(window.toolbar.isHidden())

    def test_user_hidden_toolbar_stays_hidden_after_reselection(self):
        session, _ = self.session()
        session.begin_drag((50, 60))
        session.end_drag((250, 160))
        window = session.windows[0]
        self.key(window, Qt.Key.Key_Space)
        session.begin_drag((300, 200))
        session.end_drag((400, 280))
        self.assertTrue(window.toolbar.isHidden())
        self.key(window, Qt.Key.Key_Space)
        self.assertFalse(window.toolbar.isHidden())

    def test_independent_toolbar_hide_reasons_do_not_release_each_other(self):
        session, _ = self.session()
        session.show_selection_tools()  # No selection yet.
        self.assertTrue(session.windows[0].toolbar.isHidden())
        session.begin_drag((50, 60))
        session.end_drag((250, 160))
        window = session.windows[0]
        session.set_toolbar_hidden("floating-panel", True)
        session.set_toolbar_hidden("floating-panel", True)
        self.key(window, Qt.Key.Key_Space)
        session.set_toolbar_hidden("floating-panel", False)
        session.set_toolbar_hidden("floating-panel", False)
        self.assertTrue(window.toolbar.isHidden())
        session.set_toolbar_hidden("floating-panel", True)
        self.key(window, Qt.Key.Key_Space)
        self.assertTrue(window.toolbar.isHidden())
        session.set_toolbar_hidden("floating-panel", False)
        self.assertFalse(window.toolbar.isHidden())
        session.cancel()
        session.set_toolbar_hidden("floating-panel", False)
        self.assertFalse(session.active)

    def test_control_t_pins_selection(self):
        session, _ = self.session()
        results = []
        session.completed.connect(lambda image, rect, action: results.append(action))
        session.begin_drag((50, 60))
        session.end_drag((250, 160))
        self.key(session.windows[0], Qt.Key.Key_T, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual(results, ["pin"])

    def test_pin_fine_zoom_keeps_top_left_and_middle_click_resets(self):
        pin = self.pin()
        pin.move(100, 120)
        event = QWheelEvent(QPointF(114, 94), QPointF(300, 300), QPoint(), QPoint(0, 120),
                            Qt.MouseButton.NoButton, Qt.KeyboardModifier.AltModifier, Qt.ScrollPhase.NoScrollPhase, False)
        self.app.sendEvent(pin, event)
        self.assertAlmostEqual(pin.zoom, 1.01)
        self.assertEqual((pin.x(), pin.y()), (100, 120))
        pin.set_opacity(0.4)
        event = QMouseEvent(QEvent.Type.MouseButtonPress, QPointF(50, 50), QPointF(150, 170),
                            Qt.MouseButton.MiddleButton, Qt.MouseButton.MiddleButton, Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(pin, event)
        self.assertEqual((pin.zoom, pin.opacity), (1.0, 1.0))

    def test_double_click_closes_pin_and_arrow_moves_one_pixel(self):
        pin = self.pin()
        pin.set_preferences(replace(pin.preferences, pin_confirmation_flags=0))
        pin.move(100, 120)
        self.key(pin, Qt.Key.Key_Right)
        self.assertEqual((pin.x(), pin.y()), (101, 120))
        closed = []
        pin.closed.connect(closed.append)
        event = QMouseEvent(QEvent.Type.MouseButtonDblClick, QPointF(50, 50), QPointF(151, 170),
                            Qt.MouseButton.LeftButton, Qt.MouseButton.LeftButton, Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(pin, event)
        self.assertEqual(closed, [pin])

    def test_copy_and_save_retain_source_after_display_transforms(self):
        pin = self.pin()
        saved = []
        pin.save_requested.connect(saved.append)
        pin.set_zoom(0.25)
        pin.set_opacity(0.4)
        self.key(pin, Qt.Key.Key_C, Qt.KeyboardModifier.ControlModifier)
        self.key(pin, Qt.Key.Key_S, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual(self.app.clipboard().image(), pin.image)
        self.assertEqual(saved, [pin.image])
        self.assertEqual(saved[0].size().width(), 400)

    def test_click_through_flags_can_be_restored(self):
        pin = self.pin()
        pin.set_click_through(True)
        self.assertTrue(pin.windowFlags() & Qt.WindowType.WindowTransparentForInput)
        self.assertTrue(pin.windowFlags() & Qt.WindowType.WindowDoesNotAcceptFocus)
        pin.set_click_through(False)
        self.assertFalse(pin.windowFlags() & Qt.WindowType.WindowTransparentForInput)
        self.assertFalse(pin.testAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents))


if __name__ == "__main__":
    unittest.main()
