"""Tests for Pin/ActionOnRepeatPin (table item #52) repeat-pin detection & 4 actions."""

from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, QPoint, Signal
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect, ScreenMapping
from core.pin_repeat import (
    REPEAT_PIN_ACTION_CHOICES,
    REPEAT_SHAKE_DURATION_MS,
    REPEAT_SHAKE_KEYFRAMES,
    REPEAT_SHAKE_LOOPS,
    RepeatPinAction,
    compute_pin_image_digest,
)
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings, data_directory


class PinRepeatDigestAndKeyframesTests(unittest.TestCase):
    def test_digest_format_invariance_and_shake_constants(self):
        self.assertEqual(REPEAT_SHAKE_DURATION_MS, 200)
        self.assertEqual(REPEAT_SHAKE_LOOPS, 2)
        self.assertEqual(len(REPEAT_SHAKE_KEYFRAMES), 12)
        self.assertEqual(
            REPEAT_PIN_ACTION_CHOICES,
            (
                ("无动作", 0),
                ("抖动贴图窗口", 1),
                ("恢复上一个关闭的贴图", 2),
                ("重复贴图", 3),
            ),
        )

        img_argb = QImage(40, 30, QImage.Format.Format_ARGB32)
        img_argb.fill(QColor("#1e88e5"))
        img_rgb = img_argb.convertToFormat(QImage.Format.Format_RGB32)
        img_diff = QImage(40, 30, QImage.Format.Format_ARGB32)
        img_diff.fill(QColor("#e53935"))

        self.assertEqual(compute_pin_image_digest(img_argb), compute_pin_image_digest(img_rgb))
        self.assertNotEqual(compute_pin_image_digest(img_argb), compute_pin_image_digest(img_diff))
        self.assertEqual(compute_pin_image_digest(QImage()), b"")


class PinRepeatSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-repeat-cfg-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self.env.start()
        self.dialogs = []

    def tearDown(self):
        for d in self.dialogs:
            d.close()
            d.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_defaults_validation_transfer_and_combo(self):
        defaults = Settings()
        self.assertEqual(defaults.pin_repeat_action, 1)
        raw = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(raw["pin_repeat_action"], 1)

        for invalid in (-1, 4, True, "1"):
            with self.assertRaises(ValueError):
                replace(defaults, pin_repeat_action=invalid).validate()

        exported = self.root / "repeat_pin.json"
        export_settings(replace(defaults, pin_repeat_action=2), exported)
        imported = import_settings(exported, defaults)
        self.assertEqual(imported.pin_repeat_action, 2)

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        combo = dialog.extra_controls["pin_repeat_action"]
        self.assertEqual(combo.currentData(), 1)
        self.assertFalse(combo._settings_label.font().bold())

        combo.setCurrentIndex(combo.findData(2))
        self.app.processEvents()
        self.assertEqual(dialog.candidate().pin_repeat_action, 2)
        self.assertTrue(combo._settings_label.font().bold())


class _StubCaptureService(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def capture(self, backend):
        pass

    def shutdown(self):
        pass


class _StubHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def configure(self, capture, pin, translate="", disabled=False):
        return {}

    def shutdown(self):
        pass


class PinRepeatControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = data_directory().parent / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-repeat-ctrl-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        geo = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            "DISPLAY1",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        self.patches = [
            patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)}),
            patch("main.CaptureService", _StubCaptureService),
            patch("main.HotkeyManager", _StubHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
        ]
        for p in self.patches:
            p.start()
        self.controller = Controller(
            self.app,
            Settings(
                capture_directory=str(self.root),
                element_detection=0,
                pin_confirmation_flags=0,
            ),
        )

    def tearDown(self):
        for pin in list(self.controller.pins):
            pin.destroy_pin(source="direct")
        self.controller.shutdown()
        try:
            self.app.aboutToQuit.disconnect(self.controller.shutdown)
        except (RuntimeError, TypeError):
            pass
        self.controller.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        for p in reversed(self.patches):
            p.stop()
        self.temp.cleanup()

    def test_four_repeat_actions_and_screenshot_roi_exemption(self):
        img_a = QImage(120, 80, QImage.Format.Format_ARGB32)
        img_a.fill(QColor("#3949ab"))
        img_b = QImage(100, 70, QImage.Format.Format_ARGB32)
        img_b.fill(QColor("#00897b"))

        # Prepare a closed pin in history for testing mode 2 (Restore last closed)
        pin_b = self.controller.pin_image(img_b)
        pin_b.request_close()
        self.assertEqual(len(self.controller.closed_pins), 1)

        # First clipboard pin creates pin_a normally
        self.app.clipboard().setImage(img_a)
        pin_a = self.controller.pin_clipboard()
        self.assertIsNotNone(pin_a)
        self.assertEqual(len(self.controller.pins), 1)
        start_pos = QPoint(pin_a.pos())

        # Mode 1 (Default: Shake pin window) -> shakes existing pin_a, does NOT open duplicate
        res_shake = self.controller.pin_clipboard()
        self.assertIs(res_shake, pin_a)
        self.assertEqual(len(self.controller.pins), 1)
        self.assertEqual(pin_a.attention_shake_count, 1)
        # Stop animation cleanly and verify endValue preserves start_pos
        if pin_a._attention_shake_anim is not None:
            self.assertEqual(pin_a._attention_shake_anim.endValue(), start_pos)
            pin_a._attention_shake_anim.stop()
            pin_a._attention_shake_anim = None
            pin_a.move(start_pos)

        # Mode 0 (No Action) -> returns None, no shake, no new pin
        self.controller.apply_settings(
            replace(self.controller.settings, pin_repeat_action=int(RepeatPinAction.NO_ACTION))
        )
        self.assertIsNone(self.controller.pin_clipboard())
        self.assertEqual(len(self.controller.pins), 1)
        self.assertEqual(pin_a.attention_shake_count, 1)

        # Mode 2 (Restore last close pin window) -> restores closed pin_b!
        self.controller.apply_settings(
            replace(self.controller.settings, pin_repeat_action=int(RepeatPinAction.RESTORE_LAST_CLOSED))
        )
        restored = self.controller.pin_clipboard()
        self.assertIsNotNone(restored)
        self.assertEqual(len(self.controller.pins), 2)
        self.assertEqual(len(self.controller.closed_pins), 0)
        self.assertEqual((restored.image.width(), restored.image.height()), (100, 70))

        # Mode 3 (Repeat pin) -> creates another copy of img_a on screen
        self.controller.apply_settings(
            replace(self.controller.settings, pin_repeat_action=int(RepeatPinAction.REPEAT_PIN))
        )
        repeated = self.controller.pin_clipboard()
        self.assertIsNotNone(repeated)
        self.assertIsNot(repeated, pin_a)
        self.assertEqual(len(self.controller.pins), 3)

        # Screenshot ROI pin (origin_rect != None) ALWAYS creates a new pin even under Mode 0
        self.controller.apply_settings(
            replace(self.controller.settings, pin_repeat_action=int(RepeatPinAction.NO_ACTION))
        )
        self.controller.selection_completed(img_a, PixelRect(50, 50, 120, 80), "pin")
        self.assertEqual(len(self.controller.pins), 4)


if __name__ == "__main__":
    unittest.main()
