"""Tests for Long Screenshot smoothness fixes: async stitch worker, idle zero-repaint, region grab & hook suspension."""
from __future__ import annotations

import os
from pathlib import Path
import tempfile
import threading
import time
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, Qt
from PySide6.QtGui import QImage
from PySide6.QtWidgets import QApplication
from shiboken6 import isValid

from core.geometry import PixelRect
from core.global_mouse import GlobalMouseManager
from core.long_screenshot import (
    LongScreenshotStitcher,
    LongShotInitAction,
    NoopScrollInjector,
    ScrollDirection,
    grab_selection_region_win32,
)
from core.mouse_actions import MOD_WIN
from core.system_integration import InMemorySystemIntegrationBackend
from main import Controller
try:
    from tests.test_long_screenshot import (
        _DummyHotkeys,
        _build_patterned_scroll_document,
        _extract_viewport_frame,
    )
except ImportError:
    from test_long_screenshot import (
        _DummyHotkeys,
        _build_patterned_scroll_document,
        _extract_viewport_frame,
    )
from ui.long_screenshot_window import LongScreenshotControlBar
from utils.settings import Settings


class LongScreenshotSmoothnessTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self) -> None:
        base_tmp = Path(__file__).resolve().parents[1] / "work" / "temp"
        base_tmp.mkdir(parents=True, exist_ok=True)
        self._tmpdir = tempfile.TemporaryDirectory(dir=str(base_tmp), prefix="smooth-")
        self.root = Path(self._tmpdir.name)
        self._env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env_patch.start()
        self.widgets: list = []
        self.controllers: list[Controller] = []

    def tearDown(self) -> None:
        for w in reversed(self.widgets):
            if not isValid(w):
                continue
            if hasattr(w, "close_session"):
                w.close_session()
            else:
                w.close()
            w.deleteLater()
        for ctrl in reversed(self.controllers):
            try:
                ctrl.shutdown()
                self.app.aboutToQuit.disconnect(ctrl.shutdown)
            except (RuntimeError, TypeError):
                pass
            ctrl.deleteLater()
        self.widgets.clear()
        self.controllers.clear()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self._env_patch.stop()
        self._tmpdir.cleanup()

    def test_idle_frames_do_not_reexport_canvas_or_repaint_preview_and_thumbnail_scales_down(self) -> None:
        doc = _build_patterned_scroll_document(length=1200, cross=640, vertical=True)
        f0 = _extract_viewport_frame(doc, 0, 260, sticky_start=20, sticky_end=20)
        f1 = _extract_viewport_frame(doc, 90, 260, sticky_start=20, sticky_end=20)

        stitcher = LongScreenshotStitcher(direction=ScrollDirection.VERTICAL)
        rev0 = stitcher.canvas_revision
        stitcher.try_add_image(f0)
        rev1 = stitcher.canvas_revision
        self.assertGreater(rev1, rev0)

        # Identical frame keeps canvas_revision unchanged
        stitcher.try_add_image(f0)
        self.assertEqual(stitcher.canvas_revision, rev1)

        # Forward scroll increments canvas_revision and downsamples preview thumbnail <= 164x304
        stitcher.try_add_image(f1)
        self.assertGreater(stitcher.canvas_revision, rev1)
        thumb = stitcher.export_preview_thumbnail(max_width=164, max_height=304)
        self.assertFalse(thumb.isNull())
        self.assertLessEqual(thumb.width(), 164)
        self.assertLessEqual(thumb.height(), 304)

        # Control bar skips preview repaints across consecutive stationary ticks
        bar = LongScreenshotControlBar(
            PixelRect(20, 20, 640, 260),
            Settings(long_shot_init_action=int(LongShotInitAction.DO_NOT_START_AUTO)),
            lambda _r: f1,
            initial_frame=f0,
            scroll_injector=NoopScrollInjector(),
            use_async_worker=False,
        )
        self.widgets.append(bar)
        bar.start_capture_loop()
        bar._timer.stop()

        bar.capture_tick(cursor_in_selection=False)
        updates_after_move = bar.preview_widget.update_count
        for _ in range(5):
            bar.capture_tick(cursor_in_selection=False)
        self.assertEqual(bar.preview_widget.update_count, updates_after_move)

    def test_async_worker_processes_off_main_thread_and_drops_backpressure_frames(self) -> None:
        doc = _build_patterned_scroll_document(length=600, cross=220, vertical=True)
        frames = [
            _extract_viewport_frame(doc, off, 180, sticky_start=16, sticky_end=16)
            for off in (0, 55, 110)
        ]
        main_tid = threading.get_ident()
        worker_tids: list[int] = []
        idx = [1]

        def _slow_grab(_rect: PixelRect) -> QImage:
            worker_tids.append(threading.get_ident())
            time.sleep(0.025)
            cur = min(idx[0], len(frames) - 1)
            idx[0] += 1
            return frames[cur]

        bar = LongScreenshotControlBar(
            PixelRect(10, 10, 220, 180),
            Settings(long_shot_init_action=int(LongShotInitAction.DO_NOT_START_AUTO)),
            _slow_grab,
            initial_frame=frames[0],
            scroll_injector=NoopScrollInjector(),
            use_async_worker=True,
        )
        self.widgets.append(bar)
        bar._capturing = True

        # Trigger two rapid ticks back-to-back; second should drop while worker_busy is True
        bar._on_timer_tick()
        self.assertTrue(bar._worker_busy)
        bar._on_timer_tick()

        deadline = time.monotonic() + 2.0
        while bar._worker_busy and time.monotonic() < deadline:
            self.app.processEvents()
            time.sleep(0.005)
        self.app.processEvents()
        self.assertFalse(bar._worker_busy)
        self.assertEqual(len(worker_tids), 1)
        self.assertNotEqual(worker_tids[0], main_tid)

        bar._on_timer_tick()
        deadline = time.monotonic() + 2.0
        while bar._worker_busy and time.monotonic() < deadline:
            self.app.processEvents()
            time.sleep(0.005)
        self.app.processEvents()

        exported = bar.export_final_image()
        self.assertGreater(exported.height(), 250)
        bar.close_session()
        self.assertIsNone(bar._worker_thread)

    def test_global_mouse_suspension_during_long_shot_and_region_grab_bounds_check(self) -> None:
        mgr = GlobalMouseManager(
            enable_native_hook=False,
            foreground_process_provider=lambda: r"C:\Windows\explorer.exe",
        )
        mgr.configure(Settings())
        events = []
        mgr.triggered.connect(lambda t, p, b: events.append((t, p, b)))

        mgr.set_session_suspended(True)
        self.assertTrue(mgr.is_session_suspended)
        self.assertFalse(mgr.handle_mouse_press(Qt.MouseButton.LeftButton, MOD_WIN, (50, 50)))
        self.assertEqual(events, [])

        mgr.set_session_suspended(False)
        self.assertTrue(mgr.handle_mouse_press(Qt.MouseButton.LeftButton, MOD_WIN, (50, 50)))
        self.assertTrue(mgr.handle_mouse_move((70, 50)))
        self.assertEqual(len(events), 1)

        # Invalid or oversized region returns null QImage cleanly without raising
        from types import SimpleNamespace

        self.assertTrue(
            grab_selection_region_win32(SimpleNamespace(x=0, y=0, width=0, height=10)).isNull()  # type: ignore[arg-type]
        )
        self.assertTrue(grab_selection_region_win32(PixelRect(0, 0, 500, 500), max_pixels=100).isNull())

        # Controller suspends global_mouse while LongScreenshotControlBar is active and restores on cancel
        with patch("main.HotkeyManager", _DummyHotkeys):
            ctrl = Controller(
                self.app,
                Settings(
                    element_detection=0,
                    long_shot_init_action=int(LongShotInitAction.DO_NOT_START_AUTO),
                ),
                archive_root=self.root,
                system_backend=InMemorySystemIntegrationBackend(),
                is_admin=False,
            )
            self.controllers.append(ctrl)
            f0 = QImage(200, 150, QImage.Format.Format_RGB32)
            f0.fill(0xFFFFFFFF)
            ctrl._long_shot_frame_grabber = lambda _r: f0
            self.assertFalse(ctrl.global_mouse.is_session_suspended)
            bar = ctrl.start_long_screenshot_session(f0, PixelRect(10, 10, 200, 150))
            self.assertTrue(ctrl.global_mouse.is_session_suspended)
            bar.cancel()
            self.assertFalse(ctrl.global_mouse.is_session_suspended)


if __name__ == "__main__":
    unittest.main()
