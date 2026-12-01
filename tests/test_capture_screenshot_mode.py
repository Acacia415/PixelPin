"""Tests for Screenshot/Screenshot mode (table item #22)."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import sys
import tempfile
import time
import types
import unittest
from unittest.mock import patch

import numpy as np

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, Signal
from PySide6.QtWidgets import QApplication, QMessageBox

from core.capture import _CaptureWorker
from core.geometry import PixelRect, ScreenMapping
from core.hdr_capture import DisplayHdrInfo
from core.screenshot_mode import (
    SCREENSHOT_MODE_CHOICES,
    ScreenshotMode,
    effective_capture_backend,
    should_use_dxgi_for_output,
)
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings, data_directory


class ScreenshotModeRuleTests(unittest.TestCase):
    def test_enum_choices_and_windows_build_matrix(self):
        self.assertEqual(
            SCREENSHOT_MODE_CHOICES,
            (("高兼容性", 0), ("高性能 (Beta)", 1), ("自动", 2)),
        )
        self.assertEqual(int(ScreenshotMode.HIGH_COMPATIBILITY), 0)
        self.assertEqual(int(ScreenshotMode.HIGH_PERFORMANCE), 1)
        self.assertEqual(int(ScreenshotMode.AUTO), 2)

        # Pre-19041 Windows always falls back to Qt/Win32 regardless of mode.
        for mode in (0, 1, 2):
            self.assertEqual(effective_capture_backend(mode, windows_build=18363), "qt")
            self.assertFalse(should_use_dxgi_for_output("auto", windows_build=18363, advanced_color=True))

        # Windows 10 2004..22H2 (19041 <= build < 20348):
        # Mode 0 -> qt; Mode 1 -> high_performance (uses DXGI even on SDR);
        # Mode 2 -> auto (SDR falls back to Qt, HDR uses DXGI).
        self.assertEqual(effective_capture_backend(0, windows_build=19045), "qt")
        self.assertEqual(effective_capture_backend(1, windows_build=19045), "high_performance")
        self.assertEqual(effective_capture_backend(2, windows_build=19045), "auto")
        self.assertFalse(should_use_dxgi_for_output("auto", windows_build=19045, advanced_color=False))
        self.assertTrue(should_use_dxgi_for_output("auto", windows_build=19045, advanced_color=True))
        self.assertTrue(
            should_use_dxgi_for_output("high_performance", windows_build=19045, advanced_color=False)
        )
        self.assertFalse(should_use_dxgi_for_output("qt", windows_build=26300, advanced_color=True))

        # Windows 11 / Server 2022+ (build >= 20348): Auto uses DXGI on SDR and HDR.
        self.assertEqual(effective_capture_backend(2, windows_build=22631), "auto")
        self.assertTrue(should_use_dxgi_for_output("auto", windows_build=22631, advanced_color=False))

        # Legacy explicit capture_backend overrides default mode=2 when non-auto.
        self.assertEqual(effective_capture_backend(2, "qt", windows_build=22631), "qt")
        self.assertEqual(effective_capture_backend(2, "dxcam", windows_build=22631), "dxcam")
        self.assertEqual(effective_capture_backend(0, "dxcam", windows_build=22631), "qt")


class ScreenshotModeSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="screenshot-mode-cfg-")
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

    def test_defaults_validation_persistence_transfer_and_combobox(self):
        defaults = Settings()
        self.assertEqual(defaults.capture_screenshot_mode, 2)
        raw_defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(raw_defaults["capture_screenshot_mode"], 2)

        for valid_mode in (0, 1, 2):
            replace(defaults, capture_screenshot_mode=valid_mode).validate()
        for bad_mode in (-1, 3, True, False, "2", None):
            with self.subTest(bad_mode=bad_mode), self.assertRaises(ValueError):
                replace(defaults, capture_screenshot_mode=bad_mode).validate()

        saved = Settings(capture_screenshot_mode=0, desktop_toolbar_mode=0)
        saved.save()
        self.assertEqual(Settings.load().capture_screenshot_mode, 0)

        profile = self.root / "screenshot-mode-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertEqual(imported.capture_screenshot_mode, 0)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

        dialog = SettingsDialog(Settings(capture_screenshot_mode=1, settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)

        combo = dialog.extra_controls["capture_screenshot_mode"]
        items = [(combo.itemText(i), combo.itemData(i)) for i in range(combo.count())]
        self.assertEqual(items, list(SCREENSHOT_MODE_CHOICES))
        self.assertEqual(combo.currentData(), 1)
        self.assertTrue(combo._settings_label.font().bold())

        combo.setCurrentIndex(combo.findData(2))
        self.assertEqual(emitted[-1].capture_screenshot_mode, 2)
        self.assertFalse(combo._settings_label.font().bold())

        combo.setCurrentIndex(combo.findData(0))
        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertEqual(dialog.candidate().capture_screenshot_mode, 2)


class _RecordingService(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.calls = []
        self.refreshes = []

    def refresh_mode(self, backend):
        self.refreshes.append(backend)

    def capture(self, backend):
        self.calls.append(backend)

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


class ScreenshotModeRuntimeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = data_directory().parent / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="screenshot-mode-rt-")
        assert Path(self.temp.name).resolve().is_relative_to(work_root.resolve())
        screen = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            "DISPLAY1",
            PixelRect(0, 0, screen.width(), screen.height()),
            PixelRect(screen.x(), screen.y(), screen.width(), screen.height()),
            1,
        )
        self.patches = [
            patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name}),
            patch("main.CaptureService", _RecordingService),
            patch("main.HotkeyManager", _StubHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
        ]
        for p in self.patches:
            p.start()
        self.controller = Controller(
            self.app,
            Settings(capture_directory=self.temp.name, element_detection=0),
        )

    def tearDown(self):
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

    def test_controller_refreshes_capture_service_and_dispatches_selected_mode(self):
        with patch("core.screenshot_mode.current_windows_build", return_value=26300):
            self.assertEqual(self.controller.service.refreshes, [])
            self.controller.apply_settings(replace(self.controller.settings, capture_screenshot_mode=0))
            self.assertEqual(self.controller.service.refreshes, ["qt"])

            self.controller.start_capture()
            deadline = time.monotonic() + 1.0
            while not self.controller.service.calls and time.monotonic() < deadline:
                self.app.processEvents()
                time.sleep(0.002)
            self.assertEqual(self.controller.service.calls, ["qt"])
            self.controller.busy = False

            self.controller.apply_settings(replace(self.controller.settings, capture_screenshot_mode=1))
            self.assertEqual(self.controller.service.refreshes, ["qt", "high_performance"])

            self.controller.start_capture()
            deadline = time.monotonic() + 1.0
            while len(self.controller.service.calls) < 2 and time.monotonic() < deadline:
                self.app.processEvents()
                time.sleep(0.002)
            self.assertEqual(self.controller.service.calls, ["qt", "high_performance"])
            self.controller.busy = False

    def test_capture_worker_respects_mode_gating_and_releases_dxgi_on_compatibility(self):
        created = []

        class _FakeCam:
            def __init__(self):
                self.released = False

            def grab(self, new_frame_only=False):
                return np.zeros((100, 160, 4), dtype=np.uint8)

            def release(self):
                self.released = True

        fake_output = types.SimpleNamespace(devicename="DISPLAY1")
        fake_dxcam = types.ModuleType("dxcam")
        setattr(fake_dxcam, "__factory", types.SimpleNamespace(outputs=[[fake_output]], devices=[object()]))
        fake_dxcam.create = lambda **_: (created.append(_FakeCam()) or created[-1])

        worker = _CaptureWorker()
        captured = []
        worker.ready.connect(captured.append)
        mapping = ScreenMapping("DISPLAY1", PixelRect(0, 0, 160, 100), PixelRect(0, 0, 160, 100), 1.0)

        with (
            patch.dict(sys.modules, {"dxcam": fake_dxcam}),
            patch("core.capture.query_display_hdr_info", return_value={"display1": DisplayHdrInfo("DISPLAY1", False)}),
            patch("core.screenshot_mode.current_windows_build", return_value=19045),
        ):
            # Auto on build 19045 without HDR skips DXGI so GUI thread falls back to Qt.
            worker.capture([mapping], "auto")
            self.assertEqual(len(created), 0)
            self.assertEqual(captured[-1][1], {})

            # High performance (mode 1) on build 19045 still uses DXGI.
            worker.capture([mapping], "high_performance")
            self.assertEqual(len(created), 1)
            self.assertIn("DISPLAY1", captured[-1][1])
            self.assertFalse(created[0].released)

            # High compatibility (mode 0 -> "qt") releases cached DXGI duplicator immediately.
            worker.capture([mapping], "qt")
            self.assertTrue(created[0].released)
            self.assertEqual(captured[-1][1], {})


if __name__ == "__main__":
    unittest.main()
