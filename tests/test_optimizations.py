"""Unit tests for Phase 1–2 rendering, memory, and capture-startup optimizations."""
import os
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
import numpy as np
from PySide6.QtCore import QEvent, QObject, QPointF, Qt, Signal
from PySide6.QtGui import QColor, QImage, QPainter
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame, _CaptureWorker
from core.geometry import PixelRect, ScreenMapping
from main import Controller
from ui.magnifier import MagnifierWidget
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.theme import apply_theme
from utils.settings import Settings


class _NullHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.status = {}

    def configure(self, c, p, translate="", disabled=False):
        labels = {"capture": c, "pin": p}
        if translate:
            labels["translate"] = translate
        self.status = {action: {"key": key, "registered": not disabled, "disabled": disabled}
                       for action, key in labels.items()}
        return self.status

    def shutdown(self):
        pass


class _NullDetector(QObject):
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


class _RecordingCaptureService(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.calls = []

    def capture(self, backend):
        self.calls.append(backend)

    def shutdown(self):
        pass


class OptimizationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_temp = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "work", "temp")
        os.makedirs(work_temp, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_temp, prefix="opt-")
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()
        self.objects = []

    def tearDown(self):
        for obj in reversed(self.objects):
            if isinstance(obj, CaptureSession):
                if obj.active:
                    obj.cancel()
            elif isinstance(obj, Controller):
                obj.shutdown()
            else:
                obj.close()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.env.stop()
        self.temp.cleanup()

    def test_magnifier_fast_crop_matches_per_pixel_and_handles_edges(self):
        geo = self.app.primaryScreen().geometry()
        img = QImage(geo.width(), geo.height(), QImage.Format.Format_RGB32)
        img.fill(QColor("#112233"))
        p = QPainter(img)
        p.fillRect(95, 95, 12, 8, QColor("#ef4444"))
        p.end()
        mapping = ScreenMapping(
            "DISPLAY1",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        with patch("ui.overlay.cursor_position", return_value=(100, 98)):
            session = CaptureSession(self.app, [ScreenFrame(mapping, img, "synthetic")], 10_000_000)
        self.objects.append(session)

        interior_patch = MagnifierWidget._sample_patch(session, 100, 98)
        self.assertEqual((interior_patch.width(), interior_patch.height()), (15, 7))
        self.assertEqual(interior_patch.pixelColor(7, 3), QColor("#ef4444"))
        self.assertEqual(interior_patch.pixelColor(0, 0), QColor("#112233"))

        edge_patch = MagnifierWidget._sample_patch(session, 0, 0)
        self.assertEqual(edge_patch.pixelColor(0, 0), QColor("#1e1e1e"))
        self.assertEqual(edge_patch.pixelColor(7, 3), QColor("#112233"))

    def test_pin_backdrop_pixmap_caches_and_invalidates_on_state_or_size_change(self):
        img = QImage(220, 140, QImage.Format.Format_RGB32)
        img.fill(QColor("#2563eb"))
        pin = PinWindow(img)
        self.objects.append(pin)

        first_key = pin._backdrop_pixmap().cacheKey()
        second_key = pin._backdrop_pixmap().cacheKey()
        self.assertEqual(first_key, second_key)

        # An inactive locked pin keeps its inactive shadow. Only an active
        # locked window changes to the configured lock color (REA 0c0fd0).
        with patch.object(pin,'isActiveWindow',return_value=False):
            inactive_key=pin._backdrop_pixmap().cacheKey()
            pin.set_locked(True)
            self.assertEqual(inactive_key,pin._backdrop_pixmap().cacheKey())
        with patch.object(pin,'isActiveWindow',return_value=True):
            locked_key = pin._backdrop_pixmap().cacheKey()
            self.assertNotEqual(inactive_key, locked_key)

        pin.set_locked(False)
        pin.set_zoom(1.5, QPointF(pin.MARGIN, pin.MARGIN))
        resized_key = pin._backdrop_pixmap().cacheKey()
        self.assertNotEqual(locked_key, resized_key)

    def test_capture_has_no_delay_from_a_removed_workbench(self):
        geo = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            "DISPLAY1",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        settings = Settings(capture_directory=self.temp.name)
        settings.validate()
        with (
            patch("main.CaptureService", _RecordingCaptureService),
            patch("main.HotkeyManager", _NullHotkeys),
            patch("main.ElementDetector", _NullDetector),
            patch("main.screen_mappings", return_value=[mapping]),
            patch("main.QSystemTrayIcon.isSystemTrayAvailable", return_value=True),
            patch("main.QSystemTrayIcon.show"),
        ):
            controller = Controller(self.app, settings)
        self.objects.append(controller)

        delays = []
        with patch("main.QTimer.singleShot", side_effect=lambda ms, fn: delays.append(ms)):
            controller.start_capture()
            controller.busy = False
            controller.open_settings()
            controller.start_capture()
        self.assertEqual(delays, [0, 0])

    def test_capture_worker_reuses_and_releases_dxcam_camera_instance(self):
        created = []

        class _FakeCamera:
            def __init__(self):
                self.released = False

            def grab(self, new_frame_only=False):
                return np.zeros((100, 160, 4), dtype=np.uint8)

            def release(self):
                self.released = True

        fake_output = types.SimpleNamespace(devicename="DISPLAY1")
        fake_dxcam = types.ModuleType("dxcam")
        setattr(fake_dxcam, "__factory", types.SimpleNamespace(outputs=[[fake_output]]))

        def _create(**kwargs):
            cam = _FakeCamera()
            created.append(cam)
            return cam

        fake_dxcam.create = _create

        worker = _CaptureWorker()
        mapping = ScreenMapping("DISPLAY1", PixelRect(0, 0, 160, 100), PixelRect(0, 0, 160, 100), 1.0)
        with patch.dict(sys.modules, {"dxcam": fake_dxcam}):
            worker.capture([mapping], "dxcam")
            worker.capture([mapping], "dxcam")
            self.assertEqual(len(created), 1)
            self.assertFalse(created[0].released)
            worker.release_all()
            self.assertTrue(created[0].released)


if __name__ == "__main__":
    unittest.main()
