"""Tests for Screenshot/ZoomOutOnCopy (table item #29) HDPI copy downscaling."""

from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, Signal
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication

from core.copy_zoom import (
    VALID_ZOOM_OUT_ON_COPY,
    ZOOM_OUT_ON_COPY_CHOICES,
    resolve_selection_dpr,
    scale_copied_image_for_hdpi,
    selection_center_point,
)
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings, data_directory


class CopyZoomPolicyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def test_choices_order_and_center_dpr_resolution_across_mixed_monitors(self):
        self.assertEqual(VALID_ZOOM_OUT_ON_COPY, (0, 100, 150, 200, 250, 300))
        self.assertEqual(
            ZOOM_OUT_ON_COPY_CHOICES,
            (
                ("不缩小", 0),
                ("缩小到 100%", 100),
                ("缩小到 150%", 150),
                ("缩小到 200%", 200),
                ("缩小到 250%", 250),
                ("缩小到 300%", 300),
            ),
        )
        # Positive and negative coordinates truncate toward zero like C++ QRect.
        self.assertEqual(selection_center_point(PixelRect(0, 0, 100, 50)), (49, 24))
        self.assertEqual(selection_center_point(PixelRect(-100, -50, 100, 50)), (-50, -25))

        left_screen = ScreenMapping(
            "DISPLAY1",
            PixelRect(-1920, 0, 1920, 1080),
            PixelRect(-1920, 0, 1920, 1080),
            1.0,
        )
        right_hdpi = ScreenMapping(
            "DISPLAY2",
            PixelRect(0, 0, 3840, 2160),
            PixelRect(0, 0, 1920, 1080),
            2.0,
        )
        mappings = [left_screen, right_hdpi]

        # Center on left 100% display -> 1.0; center on right 200% display -> 2.0
        self.assertEqual(resolve_selection_dpr(PixelRect(-500, 100, 300, 200), mappings), 1.0)
        self.assertEqual(resolve_selection_dpr(PixelRect(100, 100, 400, 300), mappings), 2.0)
        # Cross-screen selection mostly on right display -> center (149, 149) -> 2.0
        self.assertEqual(resolve_selection_dpr(PixelRect(-200, 50, 700, 200), mappings), 2.0)

    def test_downscale_math_and_never_upscale_guard(self):
        src = QImage(200, 120, QImage.Format.Format_ARGB32)
        src.fill(QColor("#1e88e5"))

        # Disabled (0) -> unchanged
        same = scale_copied_image_for_hdpi(src, 0, 2.0)
        self.assertEqual((same.width(), same.height()), (200, 120))

        # Never upscale or resample when dpr <= target / 100.0
        for dpr, target in ((1.0, 100), (1.0, 150), (1.5, 150), (1.5, 200), (2.0, 200), (2.0, 250)):
            kept = scale_copied_image_for_hdpi(src, target, dpr)
            self.assertIs(kept, src)

        # 200% display reduced to 100% -> 0.5x; reduced to 150% -> 0.75x
        r100 = scale_copied_image_for_hdpi(src, 100, 2.0)
        self.assertEqual((r100.width(), r100.height()), (100, 60))
        r150 = scale_copied_image_for_hdpi(src, 150, 2.0)
        self.assertEqual((r150.width(), r150.height()), (150, 90))

        # 300% display reduced to 200% -> 2/3x
        src300 = QImage(300, 150, QImage.Format.Format_ARGB32)
        src300.fill(QColor("#43a047"))
        r200 = scale_copied_image_for_hdpi(src300, 200, 3.0)
        self.assertEqual((r200.width(), r200.height()), (200, 100))

        # Tiny 1x1 selection at 300% -> 100% clamps to at least 1x1 non-null QImage
        tiny = QImage(1, 1, QImage.Format.Format_ARGB32)
        tiny.fill(QColor("#e53935"))
        scaled_tiny = scale_copied_image_for_hdpi(tiny, 100, 3.0)
        self.assertFalse(scaled_tiny.isNull())
        self.assertEqual((scaled_tiny.width(), scaled_tiny.height()), (1, 1))


class ZoomOutOnCopySettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="zoom-copy-cfg-")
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

    def test_defaults_validation_transfer_and_settings_combo_bold_state(self):
        defaults = Settings()
        self.assertEqual(defaults.capture_zoom_out_on_copy, 0)
        raw_defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(raw_defaults["capture_zoom_out_on_copy"], 0)

        for valid in VALID_ZOOM_OUT_ON_COPY:
            replace(defaults, capture_zoom_out_on_copy=valid).validate()

        for invalid in (-1, 50, 125, 400, True, "100"):
            with self.assertRaises(ValueError):
                replace(defaults, capture_zoom_out_on_copy=invalid).validate()

        exported = self.root / "exported.json"
        export_settings(replace(defaults, capture_zoom_out_on_copy=150), exported)
        imported = import_settings(exported, defaults)
        self.assertEqual(imported.capture_zoom_out_on_copy, 150)

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        combo = dialog.extra_controls["capture_zoom_out_on_copy"]
        self.assertEqual(combo.count(), 6)
        self.assertEqual(combo.currentData(), 0)
        self.assertFalse(combo._settings_label.font().bold())

        idx_150 = combo.findData(150)
        self.assertGreaterEqual(idx_150, 0)
        combo.setCurrentIndex(idx_150)
        self.app.processEvents()
        self.assertEqual(dialog.candidate().capture_zoom_out_on_copy, 150)
        self.assertTrue(combo._settings_label.font().bold())

        combo.setCurrentIndex(combo.findData(0))
        self.app.processEvents()
        self.assertEqual(dialog.candidate().capture_zoom_out_on_copy, 0)
        self.assertFalse(combo._settings_label.font().bold())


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


class ZoomOutOnCopyControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = data_directory().parent / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="zoom-copy-ctrl-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        self.hdpi_mapping = ScreenMapping(
            "DISPLAY1",
            PixelRect(0, 0, 3840, 2160),
            PixelRect(0, 0, 1920, 1080),
            2.0,
        )
        self.low_mapping = ScreenMapping(
            "DISPLAY2",
            PixelRect(3840, 0, 2400, 1350),
            PixelRect(3840, 0, 1920, 1080),
            1.25,
        )
        self.patches = [
            patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)}),
            patch("main.CaptureService", _StubCaptureService),
            patch("main.HotkeyManager", _StubHotkeys),
            patch("main.screen_mappings", return_value=[self.hdpi_mapping, self.low_mapping]),
        ]
        for p in self.patches:
            p.start()
        self.controller = Controller(
            self.app,
            Settings(
                capture_directory=str(self.root),
                element_detection=0,
                capture_zoom_out_on_copy=100,
                capture_pin_copy=True,
            ),
        )

    def tearDown(self):
        for pin in list(self.controller.pins):
            pin.destroy_pin()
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

    def test_copy_action_reduces_hdpi_image_while_pin_copy_keeps_original_resolution(self):
        self.controller._last_capture_mappings = [self.hdpi_mapping, self.low_mapping]
        raw = QImage(200, 120, QImage.Format.Format_ARGB32)
        raw.fill(QColor("#3949ab"))

        # 1) Copy on 200% display with ZoomOutOnCopy=100 -> clipboard receives 100x60
        queued_auto = []
        with patch.object(self.controller, "queue_save", side_effect=lambda img, kind, **kw: queued_auto.append((img.width(), img.height(), kind, kw.get("variables", {})))):
            self.controller.apply_settings(
                replace(self.controller.settings, save_auto_enabled=True, save_auto_types=1)
            )
            self.controller.selection_completed(raw, PixelRect(100, 100, 200, 120), "copy")
            self.app.processEvents()

        copied = self.app.clipboard().image()
        self.assertEqual((copied.width(), copied.height()), (100, 60))
        self.assertEqual(len(queued_auto), 1)
        self.assertEqual(queued_auto[0][:3], (100, 60, "auto"))
        self.assertEqual(queued_auto[0][3]["width"], "100")
        self.assertEqual(queued_auto[0][3]["height"], "60")

        # 2) Copy on 125% display with ZoomOutOnCopy=150 -> never upscaled (remains 200x120)
        self.controller.apply_settings(
            replace(self.controller.settings, capture_zoom_out_on_copy=150, save_auto_enabled=False)
        )
        self.controller.selection_completed(raw, PixelRect(4000, 100, 200, 120), "copy")
        self.app.processEvents()
        copied_low = self.app.clipboard().image()
        self.assertEqual((copied_low.width(), copied_low.height()), (200, 120))

        # 3) Pin (with CopyWhenPin=True) on 200% display with ZoomOutOnCopy=100 -> both pin and clipboard stay 200x120
        self.controller.apply_settings(
            replace(self.controller.settings, capture_zoom_out_on_copy=100, capture_pin_copy=True)
        )
        self.controller.selection_completed(raw, PixelRect(100, 100, 200, 120), "pin")
        self.app.processEvents()
        self.assertEqual(len(self.controller.pins), 1)
        pin_img = self.controller.pins[0].image
        self.assertEqual((pin_img.width(), pin_img.height()), (200, 120))
        copied_from_pin = self.app.clipboard().image()
        self.assertEqual((copied_from_pin.width(), copied_from_pin.height()), (200, 120))


if __name__ == "__main__":
    unittest.main()
