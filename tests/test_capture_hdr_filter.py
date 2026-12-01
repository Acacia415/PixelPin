"""Tests for Screenshot/HDRScreenshotFilter (table item #23)."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

import numpy as np

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, Signal
from PySide6.QtGui import QImage
from PySide6.QtWidgets import QApplication, QMessageBox

from core.capture import _CaptureWorker
from core.geometry import PixelRect, ScreenMapping
from core.hdr_capture import (
    CONVERT_LINEAR_TO_SRGB,
    CONVERT_NONE,
    CONVERT_TONEMAP_ACES_FILM,
    CONVERT_TONEMAP_SIMPLE,
    HDR_FILTER_CHOICES,
    DisplayHdrInfo,
    tone_map_float16_rgba_to_qimage,
)
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings, data_directory


class HdrFilterToneMapTests(unittest.TestCase):
    def test_standard_vs_video_aces_filmic_curve_and_convert_types(self):
        self.assertEqual(HDR_FILTER_CHOICES, (("标准", 2), ("视频", 3)))

        std_info = DisplayHdrInfo(
            device_name=r"\\.\DISPLAY1",
            advanced_color=True,
            hdr_enabled=True,
            sdr_white_nits=240.0,
            paper_white_nits=80.0,
            max_luminance_nits=1000.0,
            hdr_filter=CONVERT_TONEMAP_SIMPLE,
        )
        vid_info = std_info.with_filter(CONVERT_TONEMAP_ACES_FILM)
        self.assertEqual(std_info.convert_type, CONVERT_TONEMAP_SIMPLE)
        self.assertEqual(vid_info.convert_type, CONVERT_TONEMAP_ACES_FILM)
        self.assertAlmostEqual(vid_info.white_adjust, 3.0)

        acm_info = DisplayHdrInfo(
            device_name=r"\\.\DISPLAY1",
            advanced_color=True,
            hdr_enabled=False,
            hdr_filter=CONVERT_TONEMAP_ACES_FILM,
        )
        self.assertEqual(acm_info.convert_type, CONVERT_LINEAR_TO_SRGB)
        sdr_info = DisplayHdrInfo(device_name=r"\\.\DISPLAY2", hdr_filter=CONVERT_TONEMAP_ACES_FILM)
        self.assertEqual(sdr_info.convert_type, CONVERT_NONE)

        # Pixel 0: scRGB 3.0 -> x = 1.0 after white_adjust=3.0
        # Pixel 1: scRGB 9.0 -> x = 3.0 (bright HDR highlight)
        rgba16 = np.array(
            [[[3.0, 3.0, 3.0, 1.0], [9.0, 9.0, 9.0, 1.0]]],
            dtype=np.float16,
        )
        std_img = tone_map_float16_rgba_to_qimage(rgba16, std_info)
        vid_img = tone_map_float16_rgba_to_qimage(rgba16, vid_info)

        # Standard maps SDR reference white (x=1.0) to full 255.
        self.assertEqual(std_img.pixelColor(0, 0).red(), 255)
        self.assertEqual(std_img.pixelColor(1, 0).red(), 255)

        # Video (ACES Filmic): ACES(1.0) = 2.54 / 3.16 ~= 0.8038 -> sRGB ~231,
        # ACES(3.0) = 22.68 / 23.78 ~= 0.9537 -> sRGB ~250 (smooth highlight rolloff!).
        vid_ref = vid_img.pixelColor(0, 0).red()
        vid_hi = vid_img.pixelColor(1, 0).red()
        self.assertAlmostEqual(vid_ref, 231, delta=2)
        self.assertAlmostEqual(vid_hi, 250, delta=2)
        self.assertLess(vid_ref, vid_hi)


class HdrFilterSettingsAndPanelTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="hdr-filter-cfg-")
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

    def test_validation_transfer_and_hdr_monitor_visibility_gate(self):
        defaults = Settings()
        self.assertEqual(defaults.capture_hdr_filter, 2)
        raw_defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(raw_defaults["capture_hdr_filter"], 2)

        for valid_val in (2, 3):
            replace(defaults, capture_hdr_filter=valid_val).validate()
        for bad_val in (0, 1, 4, -1, True, "2", None):
            with self.subTest(bad_val=bad_val), self.assertRaises(ValueError):
                replace(defaults, capture_hdr_filter=bad_val).validate()

        saved = Settings(capture_hdr_filter=3, desktop_toolbar_mode=0)
        saved.save()
        self.assertEqual(Settings.load().capture_hdr_filter, 3)

        profile = self.root / "hdr-filter-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertEqual(imported.capture_hdr_filter, 3)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

        # Without HDR monitor: row is hidden, but stored value 3 is preserved in candidate().
        dlg_no_hdr = SettingsDialog(Settings(capture_hdr_filter=3), has_hdr_display=False)
        self.dialogs.append(dlg_no_hdr)
        combo_hidden = dlg_no_hdr.extra_controls["capture_hdr_filter"]
        self.assertTrue(combo_hidden._settings_row.isHidden())
        self.assertEqual(dlg_no_hdr.candidate().capture_hdr_filter, 3)

        # With HDR monitor: row is shown, bold when non-default, emits changes, restores default 2.
        dlg_hdr = SettingsDialog(
            Settings(capture_hdr_filter=3, settings_nondefault_plain=False),
            has_hdr_display=True,
        )
        self.dialogs.append(dlg_hdr)
        emitted = []
        dlg_hdr.settings_changed.connect(emitted.append)
        combo = dlg_hdr.extra_controls["capture_hdr_filter"]
        self.assertFalse(combo._settings_row.isHidden())
        items = [(combo.itemText(i), combo.itemData(i)) for i in range(combo.count())]
        self.assertEqual(items, list(HDR_FILTER_CHOICES))
        self.assertEqual(combo.currentData(), 3)
        self.assertTrue(combo._settings_label.font().bold())

        combo.setCurrentIndex(combo.findData(2))
        self.assertEqual(emitted[-1].capture_hdr_filter, 2)
        self.assertFalse(combo._settings_label.font().bold())

        combo.setCurrentIndex(combo.findData(3))
        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dlg_hdr.restore_defaults()
        self.assertEqual(dlg_hdr.candidate().capture_hdr_filter, 2)


class _RecordingHdrService(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.hdr_filters = []
        self.refreshes = []

    def set_hdr_filter(self, hdr_filter, *, prewarm_on_change=True):
        self.hdr_filters.append((hdr_filter, prewarm_on_change))

    def refresh_mode(self, backend):
        self.refreshes.append(backend)

    def capture(self, backend):
        pass

    def shutdown(self):
        pass


class _StubHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.status = {}

    def configure(self, capture, pin, translate="", disabled=False):
        return self.status

    def shutdown(self):
        pass


class HdrFilterRuntimeSyncTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def test_controller_and_worker_propagate_hdr_filter_to_float16_duplicator(self):
        work_root = data_directory().parent / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=work_root, prefix="hdr-filter-rt-") as tmp:
            screen = self.app.primaryScreen().geometry()
            mapping = ScreenMapping(
                "DISPLAY1",
                PixelRect(0, 0, screen.width(), screen.height()),
                PixelRect(screen.x(), screen.y(), screen.width(), screen.height()),
                1,
            )
            with (
                patch.dict(os.environ, {"PIXELPIN_DATA_DIR": tmp}),
                patch("main.CaptureService", _RecordingHdrService),
                patch("main.HotkeyManager", _StubHotkeys),
                patch("main.screen_mappings", return_value=[mapping]),
            ):
                ctrl = Controller(
                    self.app,
                    Settings(capture_directory=tmp, element_detection=0, capture_hdr_filter=3),
                )
                try:
                    self.assertEqual(ctrl.service.hdr_filters, [(3, False)])
                    ctrl.apply_settings(replace(ctrl.settings, capture_hdr_filter=2))
                    self.assertEqual(ctrl.service.hdr_filters, [(3, False), (2, True)])
                finally:
                    ctrl.shutdown()
                    try:
                        self.app.aboutToQuit.disconnect(ctrl.shutdown)
                    except (RuntimeError, TypeError):
                        pass
                    ctrl.deleteLater()
                    self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

        seen_filters = []

        class _FakeFloat16Dup:
            def __init__(self, dev, out):
                pass

            def grab(self, hdr_info):
                seen_filters.append(hdr_info.hdr_filter)
                img = QImage(160, 100, QImage.Format.Format_RGB32)
                img.fill(0xFF112233)
                return img

            def release(self):
                pass

        fake_output = types.SimpleNamespace(devicename="DISPLAY1", output=object())
        fake_dxcam = types.ModuleType("dxcam")
        setattr(fake_dxcam, "__factory", types.SimpleNamespace(outputs=[[fake_output]], devices=[object()]))

        worker = _CaptureWorker()
        worker.set_hdr_filter(3)
        mapping = ScreenMapping("DISPLAY1", PixelRect(0, 0, 160, 100), PixelRect(0, 0, 160, 100), 1.0)
        hdr_map = {
            "display1": DisplayHdrInfo("DISPLAY1", advanced_color=True, hdr_enabled=True, sdr_white_nits=240.0)
        }
        with (
            patch.dict(sys.modules, {"dxcam": fake_dxcam}),
            patch("core.capture.query_display_hdr_info", return_value=hdr_map),
            patch("core.capture.Float16Duplicator", _FakeFloat16Dup),
            patch("core.screenshot_mode.current_windows_build", return_value=26300),
        ):
            worker.capture([mapping], "auto")
            self.assertEqual(seen_filters, [3])
            worker.set_hdr_filter(2)
            worker.capture([mapping], "auto")
            self.assertEqual(seen_filters, [3, 2])


if __name__ == "__main__":
    unittest.main()
