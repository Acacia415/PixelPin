"""Offscreen validation for pin entrance, steady updates, and shadow contours."""
from __future__ import annotations

from dataclasses import replace
import unittest
from unittest.mock import patch

from PySide6.QtCore import QEvent, QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication
from shiboken6 import isValid

from ui.pin import PinWindow
from ui.pin_shadow import (
    SHADOW_ENTRANCE_FRAMES,
    SHADOW_FRAME_INTERVAL_MS,
    SHADOW_MARGIN,
    entrance_shadow_color,
    pin_outline,
    shadow_backdrop,
)
from utils.settings import Settings


class PinShadowAnimationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.pins = []
        self.image = QImage(90, 60, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#123456"))

    def tearDown(self):
        for pin in self.pins:
            if isValid(pin):
                pin.close()
                pin.deleteLater()
        self.app.processEvents()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def make_pin(self, *, radius=0.0):
        preferences = Settings(
            pin_through_toolbar=False, pin_show_lock_tips=False, pin_default_text_selectable=False,
        )
        pin = PinWindow(self.image, preferences=preferences, border_radius=radius)
        self.pins.append(pin)
        pin.set_zoom(1)
        return pin

    def test_entrance_bounces_and_uses_exact_configured_alpha_when_settled(self):
        color = QColor("#784caf50")
        first = entrance_shadow_color(color, True, 0)
        peak = entrance_shadow_color(color, True, 11)
        rebound = entrance_shadow_color(color, True, 16)
        self.assertEqual(first, QColor(Qt.GlobalColor.white))
        self.assertLess(peak.red(), rebound.red())
        self.assertEqual(rebound.alpha(), 255)
        self.assertLess(entrance_shadow_color(color, False, 16).alpha(), 255)
        self.assertEqual(entrance_shadow_color(color, True, SHADOW_ENTRANCE_FRAMES), color)
        self.assertEqual(entrance_shadow_color(color, False, SHADOW_ENTRANCE_FRAMES).alpha(), 0)

    def test_lock_penetration_and_enabled_follow_existing_entrance(self):
        pin = self.make_pin()
        pin.show()
        self.assertEqual(pin._shadow_frame, 0)
        self.assertEqual(pin._shadow_timer.interval(), SHADOW_FRAME_INTERVAL_MS)
        with patch.object(pin, "isActiveWindow", return_value=True):
            for _ in range(15):
                pin._advance_shadow_entrance()
            pin.set_locked(True)
            self.assertEqual(pin._shadow_color(), QColor("#ffff9800"))
            pin.set_click_through(True)
            self.assertEqual(pin._shadow_color(), QColor("#784caf50"))
            self.assertEqual(pin._shadow_frame, 15)
            pin.set_preferences(replace(pin.preferences, pin_show_shadow=False))
            self.assertEqual(pin._shadow_frame, 15)
            for _ in range(SHADOW_ENTRANCE_FRAMES - 15):
                pin._advance_shadow_entrance()
            self.assertFalse(pin._shadow_timer.isActive())
            self.assertEqual(sum(pin._backdrop_pixmap().toImage().constBits()), 0)
            pin.set_preferences(replace(pin.preferences, pin_show_shadow=True))
            self.assertFalse(pin._shadow_timer.isActive())
            self.assertEqual(pin._shadow_color(), QColor("#784caf50"))
            pin.set_click_through(False)
            self.assertEqual(pin._shadow_color(), QColor("#ffff9800"))
            self.assertFalse(pin._shadow_timer.isActive())
        pin.hide()
        pin.show()
        self.assertEqual(pin._shadow_frame, SHADOW_ENTRANCE_FRAMES)
        self.assertFalse(pin._shadow_timer.isActive())

    def test_circle_and_capsule_have_clear_center_and_round_corners(self):
        circle = pin_outline(QRectF(0, 0, 40, 40), 40)
        capsule = pin_outline(QRectF(0, 0, 90, 40), 40)
        for path in (circle, capsule):
            self.assertFalse(path.contains(QPointF(1, 1)))
            self.assertTrue(path.contains(path.boundingRect().center()))
        for dpr in (1.0, 1.25, 2.0):
            with self.subTest(dpr=dpr):
                color = QColor("#ff2266aa")
                square = shadow_backdrop(90, 90, dpr, color).toImage()
                rounded = shadow_backdrop(90, 90, dpr, color, radius=30).toImage()
                edge = round(45 * dpr), round((SHADOW_MARGIN - 1) * dpr)
                corner = (round((SHADOW_MARGIN + 1) * dpr),) * 2
                center = (round(45 * dpr),) * 2
                self.assertGreater(rounded.pixelColor(*edge).alpha(), 0)
                self.assertEqual(rounded.pixelColor(*center).alpha(), 0)
                self.assertNotEqual(rounded.pixelColor(*corner), square.pixelColor(*corner))

    def test_rounded_pin_paints_rounded_display_and_exports_untouched_image(self):
        pin = self.make_pin(radius=30)
        pin.set_preferences(replace(pin.preferences, pin_show_shadow=False))
        pin.show()
        for _ in range(SHADOW_ENTRANCE_FRAMES):
            pin._advance_shadow_entrance()
        rendered = pin.grab().toImage()
        self.assertEqual(rendered.pixelColor(SHADOW_MARGIN + 1, SHADOW_MARGIN + 1).alpha(), 0)
        self.assertEqual(rendered.pixelColor(SHADOW_MARGIN + 40, SHADOW_MARGIN + 30), QColor("#123456"))
        self.assertEqual(pin.export_image(), self.image)
        pin.set_border_radius(0)
        rendered = pin.grab().toImage()
        self.assertEqual(rendered.pixelColor(SHADOW_MARGIN + 1, SHADOW_MARGIN + 1), QColor("#123456"))
