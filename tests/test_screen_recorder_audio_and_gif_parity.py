from __future__ import annotations

import struct
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase

import numpy as np
from PIL import Image
import shiboken6
from PySide6.QtCore import QEvent
from PySide6.QtGui import QColor, QImage, QPainter
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect
from core.screen_recorder import (
    AUDIO_SAMPLE_RATE, AudioPacket, ScreenRecordingEngine, compute_camera_pip_rect,
    encode_frames_to_file, mix_audio_packets, render_recording_overlays,
)
from ui.screen_record_window import ScreenRecordWindow
from utils.settings import Settings


def image(color, width=64, height=64):
    result = QImage(width, height, QImage.Format.Format_RGBA8888)
    result.fill(QColor(color))
    return result


def pcm(frames, value):
    return np.full((frames, 2), value, dtype="<i2").tobytes()


class _AudioSource:
    def __init__(self, packets=(), *, available=True):
        self.packets = tuple(packets)
        self.available = available
        self.closed = False

    def start(self):
        if not self.available:
            raise OSError("无测试设备")

    def read(self):
        packets, self.packets = self.packets, ()
        return packets

    def close(self):
        self.closed = True


class RecordingParityTests(TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        work_temp = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_temp.mkdir(parents=True, exist_ok=True)
        self.temp = TemporaryDirectory(dir=work_temp, prefix="rec-parity-")
        self.root = Path(self.temp.name)
        self.windows = []
        self.time = 100.0
        self.selection = PixelRect(0, 0, 64, 64)

    def tearDown(self):
        for window in self.windows:
            if shiboken6.isValid(window):
                window.close_session()
                for child in (window.camera_overlay, window.border_overlay, window):
                    if shiboken6.isValid(child):
                        child.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.temp.cleanup()

    def clock(self):
        return self.time

    def test_pause_uses_active_intervals_for_both_sources(self):
        start = self.time
        length = AUDIO_SAMPLE_RATE // 1000
        system = (
            AudioPacket(start, pcm(length, 12000)),
            AudioPacket(start + .001, pcm(length * 2, -17000)),
            AudioPacket(start + .003, pcm(length, 30000)),
        )
        microphone = (AudioPacket(start, pcm(length * 4, 7000)),)
        mixture = mix_audio_packets((system, microphone), ((start, start + .001), (start + .003, start + .004)))
        samples = np.frombuffer(mixture, dtype="<i2").reshape(-1, 2)
        self.assertEqual(len(samples), length * 2)
        self.assertTrue(np.all(samples[:length] == 19000))
        self.assertTrue(np.all(samples[length:] == 32767))

    def test_time_freezes_when_paused_and_when_stopped(self):
        engine = ScreenRecordingEngine(self.selection, clock=self.clock)
        engine.start()
        engine.record_step(image("red"))
        self.time += .25
        engine.pause()
        self.time += 20
        self.assertAlmostEqual(engine.elapsed_seconds, .25)
        self.assertFalse(engine.record_step(image("green")))
        engine.resume()
        engine.record_step(image("blue"))
        self.time += .1
        engine.stop()
        self.time += 60
        self.assertAlmostEqual(engine.elapsed_seconds, .35)
        self.assertEqual(engine.frame_durations_ms(), [250, 100])

    def test_countdown_can_cancel_and_delays_first_capture(self):
        grabbed = []
        window = ScreenRecordWindow(self.selection, Settings(),
                                    lambda rect: grabbed.append(rect) or image("blue"),
                                    clock=self.clock)
        self.windows.append(window)
        window.countdown_seconds = 3
        window.start_recording()
        self.assertEqual(window.border_overlay.countdown, 3)
        self.assertEqual(grabbed, [])
        self.time += 1
        window._tick_countdown()
        self.assertEqual(window.border_overlay.countdown, 2)
        window.toggle_record_stop()
        self.assertEqual(window.border_overlay.countdown, 0)
        self.assertFalse(window.engine.is_recording)
        window.start_recording()
        self.time += 3
        window._tick_countdown()
        window._timer.stop()
        self.assertEqual(grabbed, [self.selection])
        self.assertTrue(window.engine.is_recording)
        self.assertIn("约 ", window.size_label.text())
        window.stop_recording()

    def test_camera_mirror_changes_exported_composition(self):
        base = image("black", 128, 128)
        camera = image("red")
        painter = QPainter(camera)
        painter.fillRect(32, 0, 32, 64, QColor("blue"))
        painter.end()
        kwargs = dict(now_s=0, camera_frame=camera, camera_border="none", show_key_mouse=False)
        regular = render_recording_overlays(base, **kwargs)
        mirrored = render_recording_overlays(base, camera_mirrored=True, **kwargs)
        pip = compute_camera_pip_rect(128, 128)
        x, y = round(pip.center().x()) - 9, round(pip.center().y())
        self.assertEqual(regular.pixelColor(x, y), QColor("red"))
        self.assertEqual(mirrored.pixelColor(x, y), QColor("blue"))

    def test_gif_global_palette_stabilizes_colors_across_frames(self):
        source = []
        for color in ("red", "green", "blue"):
            frame = image(color)
            painter = QPainter(frame)
            painter.fillRect(15, 13, 20, 32, QColor("#c79a12"))
            painter.end()
            source.append(frame)
        target = encode_frames_to_file(source, [50, 60, 70], self.root / "palette.gif")
        with Image.open(target) as encoded:
            self.assertEqual(encoded.n_frames, 3)
            first = encoded.convert("RGB").getpixel((20, 30))
            for index, delay in enumerate((50, 60, 70)):
                encoded.seek(index)
                self.assertEqual(encoded.convert("RGB").getpixel((20, 30)), first)
                self.assertEqual(encoded.info["duration"], delay)
        self.assertEqual(_gif_local_color_tables(target.read_bytes()), 0)

    def test_engine_muxes_synthetic_pcm_and_releases_source(self):
        source = _AudioSource((AudioPacket(self.time, pcm(12000, 13000)),))
        engine = ScreenRecordingEngine(self.selection, clock=self.clock, audio_sources=(source,))
        engine.start()
        try:
            for color in ("red", "blue", "green", "orange"):
                engine.record_step(image(color))
                self.time += .05
        finally:
            engine.stop()
        self.assertTrue(source.closed)
        self.assertGreater(len(engine.audio_pcm()), 0)
        target = engine.export_to_file(self.root / "sound.mp4")
        data = target.read_bytes()
        self.assertIn(b"soun", data)
        self.assertIn(b"mp4a", data)
        self.assertIn(b"vide", data)
        self.assertEqual(engine.last_export_warning, "")

    def test_unavailable_sources_do_not_prevent_recording(self):
        failures = []
        source = _AudioSource(available=False)
        engine = ScreenRecordingEngine(self.selection, clock=self.clock, audio_sources=(source,),
                                       audio_warning=failures.append)
        engine.start()
        try:
            engine.record_step(image("red"))
            self.time += .1
        finally:
            engine.stop()
        self.app.processEvents()
        self.assertTrue(source.closed)
        self.assertTrue(failures)
        self.assertEqual(engine.audio_pcm(), b"")
        self.assertTrue(engine.export_to_file(self.root / "silent.mp4").is_file())

    def test_audio_options_follow_export_format(self):
        window = ScreenRecordWindow(self.selection, Settings(), lambda _rect: image("blue"),
                                    audio_source_factory=lambda _endpoint: _AudioSource())
        self.windows.append(window)
        self.assertTrue(window.microphone_btn.isEnabled())
        window.format_combo.setCurrentIndex(window.format_combo.findData("gif"))
        self.assertFalse(window.microphone_btn.isEnabled())
        self.assertFalse(window.system_audio_btn.isEnabled())


def _gif_local_color_tables(data):
    flags = data[10]
    position = 13 + (3 * (2 << (flags & 7)) if flags & 128 else 0)
    local_tables = 0
    while data[position] != 0x3B:
        code = data[position]
        position += 1
        if code == 0x21:
            position += 1
        elif code == 0x2C:
            _, _, _, _, flags = struct.unpack_from("<HHHHB", data, position)
            position += 9
            if flags & 128:
                local_tables += 1
                position += 3 * (2 << (flags & 7))
            position += 1  # LZW minimum code size.
        else:
            raise AssertionError(f"Unexpected GIF block at {position - 1}: {code}")
        while data[position]:
            position += 1 + data[position]
        position += 1
    return local_tables
