"""Tests for #160 selection switching animation 3px single-axis gate, preset/polygon paths & held-press filtering."""
from __future__ import annotations

import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, QRectF, Qt, Signal
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication, QDialog

from core.capture import ScreenFrame
from core.element_detector import Detection
from core.geometry import PixelRect, ScreenMapping
from core.selection import stays_in_hover_preselection
from ui.overlay import CaptureSession
from utils.settings import Settings


class _StubDetector(QObject):
    changed = Signal(object)

    def __init__(self) -> None:
        super().__init__()
        self.requests: list[tuple[int, int]] = []
        self.paused = False

    def request(self, point: tuple[int, int]) -> None:
        self.requests.append(point)

    def pause(self) -> None:
        self.paused = True

    def end_session(self) -> None:
        pass


class CaptureSwitchAnimationBoundsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self) -> None:
        base_tmp = Path(__file__).resolve().parents[1] / "work" / "temp"
        base_tmp.mkdir(parents=True, exist_ok=True)
        self._tmpdir = tempfile.TemporaryDirectory(dir=str(base_tmp), prefix="switch-anim-")
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self._tmpdir.name})
        self._env.start()
        self.now = 0.0
        self.sessions: list[CaptureSession] = []

    def tearDown(self) -> None:
        for s in self.sessions:
            if s.active:
                s.cancel()
            s.dispose()
        self.sessions.clear()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self._env.stop()
        self._tmpdir.cleanup()

    def _make_session(self, *, animate: bool = True, history_areas=()) -> tuple[CaptureSession, _StubDetector]:
        geo = self.app.primaryScreen().geometry()
        img = QImage(geo.size(), QImage.Format.Format_RGB32)
        img.fill(QColor("#223344"))
        frame = ScreenFrame(
            ScreenMapping(
                "fixture",
                PixelRect(0, 0, img.width(), img.height()),
                PixelRect(geo.x(), geo.y(), img.width(), img.height()),
                1.0,
            ),
            img,
            "synthetic",
        )
        det = _StubDetector()
        prefs = Settings(
            desktop_toolbar_mode=0,
            capture_switch_animation=animate,
            capture_show_info=False,
            capture_show_magnifier=False,
        )
        with (
            patch("ui.overlay.cursor_position", return_value=(100, 100)),
            patch("ui.overlay.qt_screen_for_mapping", return_value=self.app.primaryScreen()),
        ):
            session = CaptureSession(
                self.app,
                [frame],
                10_000_000,
                det,
                preferences=prefs,
                history_areas=history_areas,
            )
        session.hover_transition.clock = lambda: self.now
        session.set_toolbar_hidden("test", True)
        self.sessions.append(session)
        return session, det

    def _emit_detection(self, session: CaptureSession, rect: PixelRect, point=(100, 100)) -> None:
        session.detection_changed(Detection(point, 1, rect, 101, "window", "test"))
        session.hover_transition.timer.stop()

    def test_euclidean_3px_and_single_axis_zero_span_gate_matches_0x140152cf0(self) -> None:
        # Pure single-axis motion stays in preselection (dx == 0 or dy == 0)
        self.assertTrue(stays_in_hover_preselection((100, 100), (100, 100)))
        self.assertTrue(stays_in_hover_preselection((100, 100), (108, 100)))
        self.assertTrue(stays_in_hover_preselection((100, 100), (100, 92)))
        # Diagonal (2, 2) -> hypot = 2.828 < 3.0 -> stays in preselection
        self.assertTrue(stays_in_hover_preselection((100, 100), (102, 102)))
        # Diagonal (3, 1) -> hypot = 3.162 >= 3.0 and both axes non-zero -> enters manual drag!
        self.assertFalse(stays_in_hover_preselection((100, 100), (103, 101)))
        # Diagonal (3, 3) -> hypot = 4.242 >= 3.0 -> enters manual drag (unlike old Chebyshev <= 3)!
        self.assertFalse(stays_in_hover_preselection((100, 100), (103, 103)))

        # Verify in CaptureSession: single-axis slip (106, 100) confirms preselection on release
        s1, _ = self._make_session()
        cand = PixelRect(40, 50, 200, 150)
        self._emit_detection(s1, cand)
        s1.begin_drag((100, 100))
        s1.update_drag((106, 100))
        self.assertTrue(s1._hover_click_pending)
        s1.end_drag((106, 100))
        self.assertEqual(s1.selection, cand)

        # Diagonal (103, 103) switches immediately to status-2 manual drag (4x4 rect)
        s2, _ = self._make_session()
        self._emit_detection(s2, PixelRect(40, 50, 200, 150))
        self._emit_detection(s2, PixelRect(20, 20, 300, 240))
        self.assertTrue(s2.hover_transition.running)
        s2.begin_drag((100, 100))
        s2.update_drag((103, 103))
        self.assertFalse(s2._hover_click_pending)
        self.assertFalse(s2.hover_transition.running)
        s2.end_drag((103, 103))
        self.assertEqual(s2.selection, PixelRect(100, 100, 4, 4))

    def test_held_mouse_filters_late_async_detections_while_preserving_active_transition(self) -> None:
        session, _ = self._make_session()
        first = PixelRect(50, 60, 120, 100)
        second = PixelRect(10, 20, 280, 220)
        intruder = PixelRect(0, 0, 500, 400)
        self._emit_detection(session, first)
        self._emit_detection(session, second)

        session.begin_drag((100, 100))
        self.now = 0.060
        session.hover_transition.advance()
        mid_rect = session.hover_transition.pixel_rect()

        # Late async detection arriving while mouse button is held must be ignored
        session.detection_changed(Detection((100, 100), 1, intruder, 999, "desktop", "late"))
        self.assertEqual(session.hover_transition.target, QRectF(10, 20, 280, 220))
        session.end_drag((102, 102))  # hypot(2,2) < 3.0 -> confirms mid_rect
        self.assertEqual(session.selection, mid_rect)

    def test_polygon_preset_editor_and_history_area_bypass_interpolation_cleanly(self) -> None:
        hist = (PixelRect(30, 40, 180, 120),)
        session, _ = self._make_session(history_areas=hist)
        self._emit_detection(session, PixelRect(50, 60, 100, 80))
        self._emit_detection(session, PixelRect(10, 20, 300, 240))
        self.assertTrue(session.hover_transition.running)

        # Entering polygon mode immediately stops and clears preselection animation
        self.assertTrue(session.set_polygon_mode(True))
        self.assertFalse(session.hover_transition.running)
        self.assertIsNone(session.hover_transition.current)
        self.assertTrue(session.set_polygon_mode(False))

        # Stepping history area jumps directly to status-2 selection without interpolation
        self._emit_detection(session, PixelRect(50, 60, 100, 80))
        self._emit_detection(session, PixelRect(10, 20, 300, 240))
        self.assertTrue(session.step_history_area(-1))
        self.assertEqual(session.selection, hist[0])
        self.assertFalse(session.hover_transition.running)
        self.assertEqual(session.display_selection(), hist[0])

        # Applying preset/custom SelectionEditor clears any frozen float visual and applies exact rect
        session._frozen_selection_visual = (hist[0], QRectF(30.4, 40.4, 180.2, 120.2))
        preset_rect = PixelRect(60, 70, 240, 160)
        with patch("ui.overlay.SelectionEditor") as mock_editor_cls:
            inst = mock_editor_cls.return_value
            inst.requested_rect.return_value = preset_rect
            inst.locked_ratio_value.return_value = 1.5
            session.edit_measurements(session.windows[0])
            finished_cb = inst.finished.connect.call_args[0][0]
            finished_cb(QDialog.DialogCode.Accepted)
        self.assertEqual(session.selection, preset_rect)
        self.assertIsNone(session._frozen_selection_visual)
        self.assertEqual(session.display_selection(), preset_rect)
        self.assertEqual(session.locked_aspect_ratio, 1.5)


if __name__ == "__main__":
    unittest.main()
