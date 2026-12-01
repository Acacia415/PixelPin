"""Tests for Pin/MouseWheelScaleMode (#49) and Pin/MidButtonScaleMode (#50)."""

from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPoint, QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QImage, QMouseEvent, QWheelEvent
from PySide6.QtWidgets import QApplication

from core.pin_geometry import PIN_SCALE_MODE_CHOICES, PinScaleMode, resolve_pin_scale_anchor
from core.settings_transfer import export_settings, import_settings
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class PinScaleModeAnchorTests(unittest.TestCase):
    def test_choices_and_seven_anchor_resolutions(self):
        self.assertEqual(len(PIN_SCALE_MODE_CHOICES), 7)
        self.assertEqual([v for _, v in PIN_SCALE_MODE_CHOICES], [0, 1, 2, 3, 4, 5, 6])

        rect = QRectF(15.0, 15.0, 200.0, 100.0)
        self.assertIsNone(resolve_pin_scale_anchor(PinScaleMode.DISABLE, rect, QPointF(50, 40)))
        self.assertEqual(
            resolve_pin_scale_anchor(PinScaleMode.BASE_ON_MOUSE, rect, QPointF(75.0, 45.0)),
            QPointF(75.0, 45.0),
        )
        # Out-of-bounds mouse position clamps into content_rect
        self.assertEqual(
            resolve_pin_scale_anchor(PinScaleMode.BASE_ON_MOUSE, rect, QPointF(-10.0, 500.0)),
            QPointF(15.0, 115.0),
        )
        self.assertEqual(resolve_pin_scale_anchor(PinScaleMode.BASE_ON_CENTER, rect), QPointF(115.0, 65.0))
        self.assertEqual(resolve_pin_scale_anchor(PinScaleMode.BASE_ON_TOP_LEFT, rect), QPointF(15.0, 15.0))
        self.assertEqual(resolve_pin_scale_anchor(PinScaleMode.BASE_ON_TOP_RIGHT, rect), QPointF(215.0, 15.0))
        self.assertEqual(resolve_pin_scale_anchor(PinScaleMode.BASE_ON_BOTTOM_LEFT, rect), QPointF(15.0, 115.0))
        self.assertEqual(resolve_pin_scale_anchor(PinScaleMode.BASE_ON_BOTTOM_RIGHT, rect), QPointF(215.0, 115.0))


class PinScaleModeSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-scale-cfg-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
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

    def test_defaults_validation_transfer_and_combos(self):
        defaults = Settings()
        self.assertEqual(defaults.pin_wheel_scale_mode, 3)
        self.assertEqual(defaults.pin_mid_button_scale_mode, 1)
        raw = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(raw["pin_wheel_scale_mode"], 3)
        self.assertEqual(raw["pin_mid_button_scale_mode"], 1)

        for field in ("pin_wheel_scale_mode", "pin_mid_button_scale_mode"):
            for invalid in (-1, 7, True, "1"):
                with self.assertRaises(ValueError):
                    replace(defaults, **{field: invalid}).validate()

        exported = self.root / "scale_modes.json"
        export_settings(
            replace(defaults, pin_wheel_scale_mode=1, pin_mid_button_scale_mode=2),
            exported,
        )
        imported = import_settings(exported, defaults)
        self.assertEqual(imported.pin_wheel_scale_mode, 1)
        self.assertEqual(imported.pin_mid_button_scale_mode, 2)

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        wheel_combo = dialog.extra_controls["pin_wheel_scale_mode"]
        mid_combo = dialog.extra_controls["pin_mid_button_scale_mode"]
        self.assertEqual(wheel_combo.currentData(), 3)
        self.assertEqual(mid_combo.currentData(), 1)
        self.assertFalse(wheel_combo._settings_label.font().bold())
        self.assertFalse(mid_combo._settings_label.font().bold())

        wheel_combo.setCurrentIndex(wheel_combo.findData(1))
        mid_combo.setCurrentIndex(mid_combo.findData(6))
        self.app.processEvents()
        cand = dialog.candidate()
        self.assertEqual(cand.pin_wheel_scale_mode, 1)
        self.assertEqual(cand.pin_mid_button_scale_mode, 6)
        self.assertTrue(wheel_combo._settings_label.font().bold())
        self.assertTrue(mid_combo._settings_label.font().bold())


class PinWindowScaleInteractionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-scale-win-")
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()
        self.pins: list[PinWindow] = []

    def tearDown(self):
        for pin in list(self.pins):
            pin.close()
            pin.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def _make_pin(self, **overrides) -> PinWindow:
        img = QImage(200, 120, QImage.Format.Format_ARGB32)
        img.fill(QColor("#2e7d32"))
        pin = PinWindow(img, preferences=Settings(**overrides))
        pin.move(200, 180)
        pin.show()
        self.pins.append(pin)
        return pin

    def _send_wheel(self, pin: PinWindow, local_pt: QPointF, steps: int = 2, modifiers=Qt.KeyboardModifier.NoModifier):
        global_pt = QPointF(pin.pos()) + local_pt
        ev = QWheelEvent(
            local_pt,
            global_pt,
            QPoint(),
            QPoint(0, steps * 120),
            Qt.MouseButton.NoButton,
            modifiers,
            Qt.ScrollPhase.NoScrollPhase,
            False,
        )
        self.app.sendEvent(pin, ev)

    def _send_mid_click(self, pin: PinWindow, local_pt: QPointF):
        global_pt = QPointF(pin.pos()) + local_pt
        ev = QMouseEvent(
            QEvent.Type.MouseButtonPress,
            local_pt,
            global_pt,
            Qt.MouseButton.MiddleButton,
            Qt.MouseButton.MiddleButton,
            Qt.KeyboardModifier.NoModifier,
        )
        self.app.sendEvent(pin, ev)

    def test_wheel_disable_still_allows_ctrl_opacity_and_anchors_hold_fixed_corners(self):
        # 1) Disable (0): plain wheel does not zoom, Ctrl+wheel still adjusts opacity
        pin_off = self._make_pin(pin_wheel_scale_mode=0, pin_wheel_step=25)
        self._send_wheel(pin_off, QPointF(60, 60), steps=2)
        self.assertAlmostEqual(pin_off.zoom, 1.0)
        self._send_wheel(pin_off, QPointF(60, 60), steps=-2, modifiers=Qt.KeyboardModifier.ControlModifier)
        self.assertAlmostEqual(pin_off.opacity, 0.9)

        # 2) BaseOnBottomRight (6): bottom-right global point stays fixed
        pin_br = self._make_pin(pin_wheel_scale_mode=int(PinScaleMode.BASE_ON_BOTTOM_RIGHT), pin_wheel_step=50)
        br_before = pin_br.content_global_rect().bottomRight()
        self._send_wheel(pin_br, QPointF(30, 30), steps=1)
        self.assertAlmostEqual(pin_br.zoom, 1.5)
        br_after = pin_br.content_global_rect().bottomRight()
        self.assertLessEqual((br_after - br_before).manhattanLength(), 1)

        # 3) BaseOnMouse (1): global position under cursor stays fixed
        pin_mouse = self._make_pin(pin_wheel_scale_mode=int(PinScaleMode.BASE_ON_MOUSE), pin_wheel_step=100)
        cursor_local = QPointF(pin_mouse.MARGIN + 50, pin_mouse.MARGIN + 30)  # rx=0.25, ry=0.25
        cursor_global = QPointF(pin_mouse.pos()) + cursor_local
        self._send_wheel(pin_mouse, cursor_local, steps=1)  # zoom 1.0 -> 2.0
        self.assertAlmostEqual(pin_mouse.zoom, 2.0)
        new_rect = pin_mouse.content_global_rect()
        mapped_global = QPointF(
            new_rect.left() + 0.25 * new_rect.width(),
            new_rect.top() + 0.25 * new_rect.height(),
        )
        self.assertLessEqual((mapped_global - cursor_global).manhattanLength(), 1.5)

    def test_middle_button_disable_and_toggle_between_100_percent_and_previous_state(self):
        # 1) Disable (0): middle click does nothing
        pin_disabled = self._make_pin(pin_mid_button_scale_mode=0)
        pin_disabled.set_zoom(1.6)
        pin_disabled.set_opacity(0.7)
        self._send_mid_click(pin_disabled, QPointF(60, 50))
        self.assertAlmostEqual(pin_disabled.zoom, 1.6)
        self.assertAlmostEqual(pin_disabled.opacity, 0.7)

        # 2) Center anchor (2): first middle click resets to (1.0, 1.0), second restores (1.8, 0.65)
        pin_toggle = self._make_pin(pin_mid_button_scale_mode=int(PinScaleMode.BASE_ON_CENTER))
        pin_toggle.set_zoom(1.8)
        pin_toggle.set_opacity(0.65)
        center_before = pin_toggle.content_global_rect().center()

        self._send_mid_click(pin_toggle, QPointF(30, 30))
        self.assertAlmostEqual(pin_toggle.zoom, 1.0)
        self.assertAlmostEqual(pin_toggle.opacity, 1.0)
        self.assertLessEqual((pin_toggle.content_global_rect().center() - center_before).manhattanLength(), 1)

        # Second middle click toggles back to saved (1.8, 0.65) around center
        self._send_mid_click(pin_toggle, QPointF(30, 30))
        self.assertAlmostEqual(pin_toggle.zoom, 1.8)
        self.assertAlmostEqual(pin_toggle.opacity, 0.65)
        self.assertLessEqual((pin_toggle.content_global_rect().center() - center_before).manhattanLength(), 1)


if __name__ == "__main__":
    unittest.main()
