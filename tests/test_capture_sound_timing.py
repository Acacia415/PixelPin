"""Tests for Screenshot/ScreenShotSoundTiming (table item #24) without audible playback."""
from __future__ import annotations

from dataclasses import replace
import io
import json
import os
from pathlib import Path
import tempfile
import time
import unittest
from unittest.mock import patch
import wave

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, Signal
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication, QMessageBox

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.save_service import SaveResult
from core.screenshot_sound import (
    ALL_SOUND_TIMING_MASK,
    SCREENSHOT_SOUND_TIMING_CHOICES,
    ScreenshotSoundTiming,
    build_shutter_wav_bytes,
    trigger_screenshot_sound,
)
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings, data_directory


class ShutterWavSynthesisTests(unittest.TestCase):
    def test_procedural_wav_header_duration_and_offscreen_silence_guard(self):
        self.assertEqual(
            SCREENSHOT_SOUND_TIMING_CHOICES,
            (
                ("开始截图时", 1),
                ("贴图时", 2),
                ("复制截图时", 16),
                ("保存成功时", 4),
                ("快速保存时", 8),
            ),
        )
        self.assertEqual(ALL_SOUND_TIMING_MASK, 31)

        wav_data = build_shutter_wav_bytes()
        self.assertTrue(wav_data.startswith(b"RIFF"))
        with wave.open(io.BytesIO(wav_data), "rb") as wf:
            self.assertEqual(wf.getnchannels(), 1)
            self.assertEqual(wf.getsampwidth(), 2)
            self.assertEqual(wf.getframerate(), 44100)
            self.assertGreater(wf.getnframes(), 3000)

        # Offscreen platform without explicit player stays completely silent.
        with patch("core.screenshot_sound.play_shutter_sound_bytes") as native_play:
            self.assertFalse(trigger_screenshot_sound(31, 1, platform_name="offscreen"))
            native_play.assert_not_called()


class SoundTimingSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="sound-timing-cfg-")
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

    def test_defaults_validation_transfer_and_multiselect_combo(self):
        defaults = Settings()
        self.assertEqual(defaults.capture_sound_timing, 0)
        raw_defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(raw_defaults["capture_sound_timing"], 0)

        for valid_mask in (0, 1, 2, 4, 8, 16, 21, 31):
            replace(defaults, capture_sound_timing=valid_mask).validate()
        for bad_mask in (-1, 32, True, "1", None):
            with self.subTest(bad_mask=bad_mask), self.assertRaises(ValueError):
                replace(defaults, capture_sound_timing=bad_mask).validate()

        saved = Settings(capture_sound_timing=19, desktop_toolbar_mode=0)
        saved.save()
        self.assertEqual(Settings.load().capture_sound_timing, 19)

        profile = self.root / "sound-timing-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertEqual(imported.capture_sound_timing, 19)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

        dialog = SettingsDialog(Settings(capture_sound_timing=18, settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)

        flags = dialog.extra_controls["capture_sound_timing"]
        self.assertEqual(flags.value(), 18)
        self.assertEqual(flags.combo.lineEdit().text(), "贴图时;复制截图时")
        self.assertTrue(flags._settings_label.font().bold())

        flags.toggle_row(0)  # +1 -> 19
        self.assertEqual(emitted[-1].capture_sound_timing, 19)

        flags.setValue(0)
        dialog.apply_changes()
        self.assertFalse(flags._settings_label.font().bold())

        flags.toggle_row(4)  # +8
        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertEqual(dialog.candidate().capture_sound_timing, 0)


class _SimulatedCapture(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def capture(self, backend):
        geometry = QApplication.primaryScreen().geometry()
        rect = PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height())
        image = QImage(geometry.size(), QImage.Format.Format_RGB32)
        image.fill(QColor("#2c6fbb"))
        self.ready.emit(
            [ScreenFrame(ScreenMapping("DISPLAY1", rect, rect, 1), image, "simulated")],
            {"milliseconds": 1, "issues": [], "backends": ["simulated"]},
        )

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


class SoundTimingControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = data_directory().parent / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="sound-timing-ctrl-")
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
            patch("main.CaptureService", _SimulatedCapture),
            patch("main.HotkeyManager", _StubHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
            patch("ui.overlay.cursor_position", return_value=(70, 70)),
        ]
        for p in self.patches:
            p.start()
        self.controller = Controller(
            self.app,
            Settings(capture_directory=self.temp.name, element_detection=0),
        )
        self.events = []
        self.controller._sound_player = self.events.append

    def tearDown(self):
        if self.controller.session:
            self.controller.session.cancel()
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

    def _wait_until(self, predicate):
        deadline = time.monotonic() + 2.0
        while not predicate() and time.monotonic() < deadline:
            self.app.processEvents()
            time.sleep(0.002)
        self.assertTrue(predicate())

    def _capture_rect(self):
        self.controller.start_capture()
        self._wait_until(lambda: self.controller.session is not None)
        session = self.controller.session
        session.timer.stop()
        session.begin_drag((30, 40))
        session.end_drag((120, 90))
        return session

    def test_all_five_timing_bits_fire_independently_and_auto_save_stays_silent(self):
        # Default 0: silent across start, copy, pin, save, quick_save.
        session = self._capture_rect()
        session.commit("copy")
        self.app.processEvents()
        self.assertEqual(self.events, [])

        # Enable all 5 bits (31) and verify each action emits its exact flag.
        self.controller.apply_settings(
            replace(self.controller.settings, capture_sound_timing=31, capture_pin_copy=True)
        )

        # Bit 1 (start) + Bit 16 (copy)
        session = self._capture_rect()
        self.app.processEvents()
        self.assertEqual(self.events, [int(ScreenshotSoundTiming.START_SCREENSHOT)])
        session.commit("copy")
        self.app.processEvents()
        self.assertEqual(
            self.events,
            [
                int(ScreenshotSoundTiming.START_SCREENSHOT),
                int(ScreenshotSoundTiming.COPY_SCREENSHOT),
            ],
        )

        # Bit 1 (start) + Bit 2 (pin; SaveAndCopy must NOT emit Bit 16!)
        self.events.clear()
        session = self._capture_rect()
        session.commit("pin")
        self.app.processEvents()
        self.assertEqual(
            self.events,
            [
                int(ScreenshotSoundTiming.START_SCREENSHOT),
                int(ScreenshotSoundTiming.PIN_SCREENSHOT),
            ],
        )

        # Bit 4 (manual save) vs Bit 8 (quick save) vs silent auto/clipboard save.
        self.events.clear()
        dummy_path = Path(self.temp.name) / "out.png"
        img = QImage(20, 20, QImage.Format.Format_RGB32)
        img.fill(QColor("green"))
        img.save(str(dummy_path))

        self.controller.save_completed(SaveResult("auto", dummy_path, self.controller.settings))
        self.controller.save_completed(SaveResult("clipboard", dummy_path, self.controller.settings))
        self.app.processEvents()
        self.assertEqual(self.events, [])

        self.controller.save_completed(SaveResult("manual", dummy_path, self.controller.settings))
        self.controller.save_completed(SaveResult("quick", dummy_path, self.controller.settings))
        self.app.processEvents()
        self.assertEqual(
            self.events,
            [
                int(ScreenshotSoundTiming.SAVED_SUCCESSFULLY),
                int(ScreenshotSoundTiming.QUICK_SAVE),
            ],
        )


if __name__ == "__main__":
    unittest.main()
