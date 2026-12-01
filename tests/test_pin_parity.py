"""Offscreen unit and controller integration tests for Phase 2 PinWindow parity."""
import os
import tempfile
import unittest
from dataclasses import replace
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PySide6.QtCore import QEvent, QObject, QPoint, QPointF, QRect, QSize, Qt, Signal
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent, QPainter, QWheelEvent
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.pin_geometry import (
    ensure_pin_visible,
    fit_scale_for_screen,
    hit_test_pin_frame,
    place_penetration_bar,
)
from core.pin_shake import PinShake
from main import Controller
from ui.pin import PinSnapshot, PinWindow
from ui.theme import apply_theme
from utils.settings import Settings


class _StubCaptureService(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.stopped = False

    def capture(self, backend):
        geo = QApplication.primaryScreen().geometry()
        image = QImage(geo.width(), geo.height(), QImage.Format.Format_RGB32)
        image.fill(QColor("#1e293b"))
        painter = QPainter(image)
        painter.fillRect(120, 90, 260, 150, QColor("#38bdf8"))
        painter.end()
        mapping = ScreenMapping(
            "DISPLAY1",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        self.ready.emit(
            [ScreenFrame(mapping, image, "synthetic")],
            {"backends": ["synthetic"], "milliseconds": 1.0, "displays": 1},
        )

    def shutdown(self):
        self.stopped = True


class _StubHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.status = {}

    def configure(self, capture_key, pin_key, translate="", disabled=False):
        self.status = {
            "capture": {"key": capture_key, "registered": not disabled, "disabled": disabled},
            "pin": {"key": pin_key, "registered": not disabled, "disabled": disabled},
        }
        return self.status

    def shutdown(self):
        pass


class _StubDetector(QObject):
    changed = Signal(object)

    def __init__(self, parent=None):
        super().__init__(parent)

    def begin_session(self, exclude):
        pass

    def request(self, point):
        pass

    def pause(self):
        pass

    def end_session(self):
        pass

    def shutdown(self):
        pass


class PinParityTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_temp = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "work", "temp")
        os.makedirs(work_temp, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_temp, prefix="pin-parity-")
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()
        self.objects = []

    def tearDown(self):
        for obj in reversed(self.objects):
            if isinstance(obj, Controller):
                obj.shutdown()
            else:
                obj.close()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.env.stop()
        self.temp.cleanup()

    def make_image(self, width=320, height=200) -> QImage:
        image = QImage(width, height, QImage.Format.Format_RGB32)
        image.fill(QColor("#1d3557"))
        painter = QPainter(image)
        painter.fillRect(0, 0, width // 2, height // 2, QColor("#e63946"))
        painter.fillRect(width // 2, height // 2, width // 2, height // 2, QColor("#2a9d8f"))
        painter.end()
        return image

    def make_pin(self, width=320, height=200, origin_rect=None, mappings=None, show=True) -> PinWindow:
        pin = PinWindow(self.make_image(width, height), origin_rect=origin_rect, mappings=mappings)
        if show:
            pin.show()
        self.objects.append(pin)
        return pin

    def make_controller(self) -> Controller:
        geo = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            "DISPLAY1",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        settings = Settings(capture_directory=self.temp.name, pin_confirmation_flags=0)
        settings.validate()
        with (
            patch("main.CaptureService", _StubCaptureService),
            patch("main.HotkeyManager", _StubHotkeys),
            patch("main.ElementDetector", _StubDetector),
            patch("main.screen_mappings", return_value=[mapping]),
            patch("main.QSystemTrayIcon.isSystemTrayAvailable", return_value=True),
            patch("main.QSystemTrayIcon.show"),
        ):
            controller = Controller(self.app, settings)
        self.objects.append(controller)
        return controller

    def send_key(self, widget, key, modifiers=Qt.KeyboardModifier.NoModifier):
        self.app.sendEvent(widget, QKeyEvent(QEvent.Type.KeyPress, key, modifiers))

    def send_mouse(self, widget, event_type, local_pt: QPointF, button=Qt.MouseButton.LeftButton,
                   buttons=Qt.MouseButton.LeftButton, modifiers=Qt.KeyboardModifier.NoModifier):
        global_pt = QPointF(widget.pos()) + local_pt
        event = QMouseEvent(event_type, local_pt, global_pt, button, buttons, modifiers)
        self.app.sendEvent(widget, event)

    def test_geometry_helpers_fit_hit_test_and_bar_placement(self):
        screen = QRect(0, 0, 1920, 1080)
        self.assertEqual(fit_scale_for_screen(QSize(1200, 800), 1.0, screen, ratio=0.8), 1.0)
        oversized = fit_scale_for_screen(QSize(1920, 1080), 1.0, screen, ratio=0.8)
        self.assertAlmostEqual(oversized, 0.8)

        self.assertEqual(hit_test_pin_frame(QPointF(8, 8), 300, 200, margin=14), "nw")
        self.assertEqual(hit_test_pin_frame(QPointF(294, 194), 300, 200, margin=14), "se")
        self.assertEqual(hit_test_pin_frame(QPointF(10, 100), 300, 200, margin=14), "w")
        self.assertEqual(hit_test_pin_frame(QPointF(150, 10), 300, 200, margin=14), "n")
        self.assertIsNone(hit_test_pin_frame(QPointF(150, 100), 300, 200, margin=14))

        bar_above = place_penetration_bar(QRect(200, 100, 300, 200), QSize(280, 34), screen, gap=4)
        self.assertEqual(bar_above, QPoint(200, 62))
        bar_below = place_penetration_bar(QRect(200, 10, 300, 200), QSize(280, 34), screen, gap=4)
        self.assertEqual(bar_below, QPoint(200, 214))

        ok_on, _ = ensure_pin_visible(QRect(-10, 20, 100, 80), screen)
        ok_off, fallback = ensure_pin_visible(QRect(-90, 20, 100, 80), screen)
        self.assertTrue(ok_on)
        self.assertFalse(ok_off)
        self.assertEqual(fallback, screen.center())

    def test_in_place_screenshot_pin_vs_clipboard_pin_placement(self):
        geo = self.app.primaryScreen().geometry()
        mapping_hi_dpi = ScreenMapping(
            "DISPLAY_HIDPI",
            PixelRect(0, 0, geo.width() * 2, geo.height() * 2),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            2.0,
        )
        # In-place screenshot pin at physical (300, 180) on 200% DPI -> logical (150, 90), zoom=1.0
        pin_inplace = self.make_pin(
            width=400,
            height=260,
            origin_rect=PixelRect(300, 180, 400, 260),
            mappings=[mapping_hi_dpi],
        )
        self.assertAlmostEqual(pin_inplace.zoom, 1.0)
        self.assertEqual(pin_inplace.content_global_rect().topLeft(), QPoint(geo.x() + 150, geo.y() + 90))

        # Controller screenshot-to-pin places exact 1:1 over captured selection
        controller = self.make_controller()
        with patch("ui.overlay.cursor_position", return_value=(150, 120)):
            controller.start_capture()
            self.app.processEvents()
            # Trigger synchronous capture directly for deterministic offscreen assertion
            if controller.session is None:
                controller.service.capture("auto")
        session = controller.session
        self.assertIsNotNone(session)
        session.begin_drag((130, 95))
        session.end_drag((339, 214))
        session.commit("pin")
        self.assertEqual(len(controller.pins), 1)
        shot_pin = controller.pins[0]
        self.assertAlmostEqual(shot_pin.zoom, 1.0)
        self.assertEqual(shot_pin.content_global_rect().topLeft(), QPoint(130, 95))
        self.assertEqual(shot_pin.content_global_rect().size(), QSize(210, 120))

        # Oversized clipboard pin (>80% of screen) scales down proportionally around screen center
        avail = self.app.primaryScreen().availableGeometry()
        huge_pin = self.make_pin(width=avail.width() * 2, height=avail.height() * 2, origin_rect=None)
        self.assertAlmostEqual(huge_pin.zoom, 0.4, places=2)
        self.assertLessEqual(abs(huge_pin.content_global_rect().center().x() - avail.center().x()), 2)

    def test_pin_shake_requires_five_large_horizontal_segments_and_cooldown(self):
        shake = PinShake()

        def simulate(amplitude, interval, start, dpr=1):
            shake.start(0, start)
            return [shake.update(amplitude if i % 2 else 0, start + interval*i, dpr)
                    for i in range(1, 6)]

        self.assertFalse(any(simulate(29, 80, 0)))
        self.assertFalse(any(simulate(60, 151, 1000)))
        self.assertFalse(any(simulate(59, 80, 2000, dpr=2)))
        self.assertEqual(simulate(60, 120, 3000, dpr=2), [False, False, False, False, True])
        self.assertFalse(any(simulate(120, 80, 3650)))
        self.assertTrue(simulate(40, 80, 4600)[-1])

    def test_placement_settings_choose_cursor_or_explicit_center_for_new_pin(self):
        primary = self.app.primaryScreen()
        cursor = QPoint(125, 86)
        source = self.make_image(100, 80)
        origin = PixelRect(20, 42, 100, 80)
        with patch('ui.pin.QCursor.pos', return_value=cursor):
            for mode in (1, 2, 3):
                with self.subTest(mode=mode), patch('ui.pin.QApplication.screenAt', return_value=primary) as at:
                    config = replace(Settings(), pin_position=mode)
                    pin = PinWindow(source, origin_rect=origin, preferences=config)
                    self.objects.append(pin)
                    center = cursor if mode == 1 else primary.availableGeometry().center()
                    self.assertEqual(pin.content_global_rect().center(), center)
                    self.assertEqual(pin.zoom, 1.0)
                    if mode == 2:
                        at.assert_not_called()
                    else:
                        at.assert_called_once_with(cursor)

    def test_snapshot_preserves_offscreen_location_when_auto_visibility_is_off(self):
        original = PinSnapshot(self.make_image(90, 65), QPoint(-2500, -1000), 1.0, .8)
        off = PinWindow.from_snapshot(original, replace(Settings(), pin_ensure_displayed=False))
        on = PinWindow.from_snapshot(original, Settings())
        self.objects.extend((off, on))
        self.assertEqual(off.pos(), original.pos)
        self.assertNotEqual(on.pos(), original.pos)
        self.assertTrue(self.app.primaryScreen().availableGeometry().intersects(on.content_global_rect()))

    def test_edge_and_corner_drag_resize_preserves_anchor_and_source_image(self):
        pin = self.make_pin(width=300, height=200)
        pin.move(100, 120)
        start_top_left = pin.content_global_rect().topLeft()
        se_local = QPointF(pin.width() - 6, pin.height() - 6)

        self.send_mouse(pin, QEvent.Type.MouseMove, se_local, Qt.MouseButton.NoButton, Qt.MouseButton.NoButton)
        self.assertEqual(pin.cursor().shape(), Qt.CursorShape.SizeFDiagCursor)

        self.send_mouse(pin, QEvent.Type.MouseButtonPress, se_local)
        self.send_mouse(pin, QEvent.Type.MouseMove, se_local + QPointF(150, 100))
        self.send_mouse(pin, QEvent.Type.MouseButtonRelease, se_local + QPointF(150, 100))

        self.assertAlmostEqual(pin.zoom, 1.5, places=2)
        self.assertEqual(pin.content_global_rect().topLeft(), start_top_left)
        self.assertEqual(pin.content_global_rect().size(), QSize(450, 300))
        self.assertEqual(pin.image.size(), QSize(300, 200))

        # NW corner resize keeps bottom-right fixed
        fixed_bottom_right = pin.content_global_rect().bottomRight()
        nw_local = QPointF(8, 8)
        self.send_mouse(pin, QEvent.Type.MouseButtonPress, nw_local)
        self.send_mouse(pin, QEvent.Type.MouseMove, nw_local + QPointF(150, 100))
        self.send_mouse(pin, QEvent.Type.MouseButtonRelease, nw_local + QPointF(150, 100))
        self.assertAlmostEqual(pin.zoom, 1.0, places=2)
        self.assertEqual(pin.content_global_rect().bottomRight(), fixed_bottom_right)

    def test_lock_mode_blocks_move_resize_wheel_and_accidental_close(self):
        pin = self.make_pin(width=240, height=160)
        pin.move(110, 130)
        self.send_key(pin, Qt.Key.Key_L, Qt.KeyboardModifier.ControlModifier)
        self.assertTrue(pin.locked)

        # Dragging interior or border does not move or resize
        self.send_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(80, 80))
        self.send_mouse(pin, QEvent.Type.MouseMove, QPointF(140, 130))
        self.send_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(140, 130))
        self.assertEqual(pin.pos(), QPoint(110, 130))

        # Wheel zoom/opacity, arrow keys, Esc, and double-click close are blocked while locked
        wheel = QWheelEvent(
            QPointF(80, 80), QPointF(190, 210), QPoint(), QPoint(0, 120),
            Qt.MouseButton.NoButton, Qt.KeyboardModifier.NoModifier, Qt.ScrollPhase.NoScrollPhase, False,
        )
        self.app.sendEvent(pin, wheel)
        self.assertAlmostEqual(pin.zoom, 1.0)
        self.send_key(pin, Qt.Key.Key_Right)
        self.assertEqual(pin.pos(), QPoint(110, 130))
        self.send_key(pin, Qt.Key.Key_Escape)
        self.assertFalse(pin._closed)
        self.send_mouse(pin, QEvent.Type.MouseButtonDblClick, QPointF(80, 80))
        self.assertFalse(pin._closed)

        # Context menu still exposes Lock action to unlock
        menu = pin.build_context_menu()
        try:
            lock_actions = [a for a in menu.actions() if a.text().startswith("锁定")]
            self.assertEqual(len(lock_actions), 1)
            self.assertTrue(lock_actions[0].isChecked())
            lock_actions[0].trigger()
        finally:
            menu.deleteLater()
        self.assertFalse(pin.locked)
        self.send_key(pin, Qt.Key.Key_Right)
        self.assertEqual(pin.pos(), QPoint(111, 130))

    def test_thumbnail_mode_toggles_via_shift_double_click_and_restores_geometry(self):
        pin = self.make_pin(width=320, height=200)
        pin.move(120, 140)
        pin.set_zoom(1.5, QPointF(pin.MARGIN, pin.MARGIN))
        saved_pos = QPoint(pin.pos())
        saved_zoom = pin.zoom

        # Shift + Left double-click enters 60x60 thumbnail mode
        click_local = QPointF(100, 90)
        self.send_mouse(
            pin,
            QEvent.Type.MouseButtonDblClick,
            click_local,
            modifiers=Qt.KeyboardModifier.ShiftModifier,
        )
        self.assertTrue(pin.thumbnail_mode)
        self.assertEqual(pin.content_global_rect().size(), QSize(60, 60))

        # Copy in thumbnail mode still copies full source bitmap
        self.send_key(pin, Qt.Key.Key_C, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual(self.app.clipboard().image().size(), QSize(320, 200))

        # Exiting without moving restores exact saved zoom and window position
        pin.set_thumbnail_mode(False)
        self.assertFalse(pin.thumbnail_mode)
        self.assertAlmostEqual(pin.zoom, saved_zoom)
        self.assertEqual(pin.pos(), saved_pos)

        # Entering thumbnail mode, dragging to a new position, and exiting expands around new center
        pin.set_thumbnail_mode(True)
        self.send_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(40, 40))
        self.send_mouse(pin, QEvent.Type.MouseMove, QPointF(120, 100))
        self.send_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(120, 100))
        moved_center = pin.content_global_rect().center()
        pin.set_thumbnail_mode(False)
        self.assertLessEqual((pin.content_global_rect().center() - moved_center).manhattanLength(), 2)

    def test_mouse_penetration_auto_half_opacity_and_floating_recovery_bar(self):
        pin = self.make_pin(width=260, height=160)
        pin.move(160, 150)
        self.assertAlmostEqual(pin.opacity, 1.0)

        pin.set_click_through(True)
        self.assertTrue(pin.click_through)
        self.assertAlmostEqual(pin.opacity, 0.5)
        self.assertIsNotNone(pin.penetration_bar)
        self.assertTrue(pin.penetration_bar.isVisible())
        self.assertEqual(pin.penetration_bar.opacity_slider.value(), 50)

        # Dragging recovery bar move handle moves both pin and bar together
        pin_before = QPoint(pin.pos())
        bar_before = QPoint(pin.penetration_bar.pos())
        handle = pin.penetration_bar.drag_handle
        press_global = handle.mapToGlobal(QPoint(10, 10))
        self.app.sendEvent(
            handle,
            QMouseEvent(
                QEvent.Type.MouseButtonPress,
                QPointF(10, 10),
                QPointF(press_global),
                Qt.MouseButton.LeftButton,
                Qt.MouseButton.LeftButton,
                Qt.KeyboardModifier.NoModifier,
            ),
        )
        self.app.sendEvent(
            handle,
            QMouseEvent(
                QEvent.Type.MouseMove,
                QPointF(45, 30),
                QPointF(press_global + QPoint(35, 20)),
                Qt.MouseButton.LeftButton,
                Qt.MouseButton.LeftButton,
                Qt.KeyboardModifier.NoModifier,
            ),
        )
        self.app.sendEvent(
            handle,
            QMouseEvent(
                QEvent.Type.MouseButtonRelease,
                QPointF(45, 30),
                QPointF(press_global + QPoint(35, 20)),
                Qt.MouseButton.LeftButton,
                Qt.MouseButton.NoButton,
                Qt.KeyboardModifier.NoModifier,
            ),
        )
        self.assertEqual(pin.pos(), pin_before + QPoint(35, 20))
        self.assertEqual(pin.penetration_bar.pos(), bar_before + QPoint(35, 20))

        # Slider adjusts opacity live; exit button restores pre-penetration 100% opacity and hides bar
        pin.penetration_bar.opacity_slider.setValue(35)
        self.assertAlmostEqual(pin.opacity, 0.35)
        pin.penetration_bar.exit_button.click()
        self.assertFalse(pin.click_through)
        self.assertAlmostEqual(pin.opacity, 1.0)
        self.assertFalse(pin.penetration_bar.isVisible())

        # Already-low opacity (<=50%) is preserved without forced jump to 50%
        pin.set_opacity(0.30)
        pin.set_click_through(True)
        self.assertAlmostEqual(pin.opacity, 0.30)
        pin.set_click_through(False)
        self.assertAlmostEqual(pin.opacity, 0.30)

    def test_close_vs_destroy_and_restore_last_closed_pin(self):
        controller = self.make_controller()
        self.assertFalse(controller.restore_closed_pin_action.isEnabled())
        self.assertFalse(controller.restore_closed_pin_action.isEnabled())

        first = controller.pin_image(self.make_image(200, 120))
        first.move(140, 160)
        first.set_zoom(1.25, QPointF(first.MARGIN, first.MARGIN))
        first.set_opacity(0.8)
        saved_pos = QPoint(first.pos())

        # Normal Esc close records into closed_pins
        self.send_key(first, Qt.Key.Key_Escape)
        self.assertEqual(controller.pins, [])
        self.assertEqual(len(controller.closed_pins), 1)
        self.assertTrue(controller.restore_closed_pin_action.isEnabled())
        self.assertTrue(controller.restore_closed_pin_action.isEnabled())

        # Destroyed pin does NOT enter closed_pins
        ephemeral = controller.pin_image(self.make_image(90, 90))
        ephemeral.destroy_pin()
        self.assertEqual(controller.pins, [])
        self.assertEqual(len(controller.closed_pins), 1)

        # Restoring brings back `first` with its image, zoom, opacity, and position
        controller.restore_closed_pin_action.trigger()
        self.assertEqual(len(controller.pins), 1)
        self.assertEqual(len(controller.closed_pins), 0)
        self.assertFalse(controller.restore_closed_pin_action.isEnabled())
        restored = controller.pins[0]
        self.assertEqual(restored.image.size(), QSize(200, 120))
        self.assertAlmostEqual(restored.zoom, 1.25)
        self.assertAlmostEqual(restored.opacity, 0.8)
        self.assertEqual(restored.pos(), saved_pos)

        # Off-screen snapshot gets pulled onto visible primary screen via MakeSureDisplayed
        offscreen_snap = PinSnapshot(
            image=self.make_image(150, 100),
            pos=QPoint(-8000, -8000),
            zoom=1.0,
            opacity=1.0,
        )
        rescued = PinWindow.from_snapshot(offscreen_snap)
        self.objects.append(rescued)
        avail = self.app.primaryScreen().availableGeometry()
        self.assertTrue(avail.intersects(rescued.content_global_rect()))


if __name__ == "__main__":
    unittest.main()
