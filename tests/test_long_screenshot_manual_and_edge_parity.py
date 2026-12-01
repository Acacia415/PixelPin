from __future__ import annotations

import threading
import time
from unittest import TestCase

import numpy as np
import shiboken6
from PySide6.QtCore import QEvent
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect
from core.long_screenshot import (
    LongScreenshotStitcher, LongShotInitAction, NoopScrollInjector, ScrollDirection, StitchStatus,
    qimage_to_rgba_array, rgba_array_to_qimage,
)
from ui.long_screenshot_window import LongScreenshotControlBar
from utils.settings import Settings


def sample_documents():
    rng = np.random.default_rng(709)
    return rng.integers(25, 245, size=(525, 180, 4), dtype=np.uint8), rng


def panel_frame(document, offset, *, horizontal=False, with_edges=False):
    middle = document[offset:offset + 164].copy()
    middle[:, :, 3] = 255
    if with_edges:
        fixed = np.empty((164, 18, 4), dtype=np.uint8)
        for row in range(164):
            fixed[row] = [91 + row % 50, 20, 17, 255]
        scrollbar = np.full((164, 9, 4), 239, np.uint8)
        scrollbar[:, :, 3] = 255
        scrollbar[(offset // 4):(offset // 4) + 38, 2:7, :3] = 105
        middle = np.concatenate((fixed, middle, scrollbar), axis=1)
    return rgba_array_to_qimage(np.swapaxes(middle, 0, 1) if horizontal else middle)


class LongScreenshotParityTests(TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.document, self.rng = sample_documents()
        self.widgets = []

    def tearDown(self):
        for widget in self.widgets:
            if shiboken6.isValid(widget):
                widget.close_session()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def test_vertical_fixed_edges_and_scrollbar_removal(self):
        stitcher = LongScreenshotStitcher()
        for offset in (0, 48, 96):
            result = stitcher.try_add_image(panel_frame(self.document, offset, with_edges=True))
            self.assertNotEqual(result.status, StitchStatus.MATCH_FAILED)
        self.assertEqual(stitcher.cross_trim, (18, 9))
        self.assertEqual(stitcher.stitched_dimensions(), (180, 260))
        output = qimage_to_rgba_array(stitcher.export_image())
        np.testing.assert_array_equal(output[:, :, :3], self.document[:260, :, :3])
        self.assertTrue(stitcher.undo_last_frame())
        self.assertEqual(stitcher.cross_trim, (0, 0))

    def test_horizontal_fixed_edges_and_scrollbar_removal(self):
        stitcher = LongScreenshotStitcher(direction=ScrollDirection.HORIZONTAL)
        for offset in (0, 48, 96):
            step = stitcher.try_add_image(panel_frame(self.document, offset, horizontal=True, with_edges=True))
            self.assertNotEqual(step.status, StitchStatus.MATCH_FAILED)
        self.assertEqual(stitcher.stitched_dimensions(), (260, 180))
        output = qimage_to_rgba_array(stitcher.export_image())
        np.testing.assert_array_equal(output[:, :, :3], self.document[:260, :, :3].swapaxes(0, 1))

    def test_undo_merges_exact_pixels_and_restores_crop_and_viewport(self):
        stitcher = LongScreenshotStitcher(auto_crop_on_reverse=True)
        first = panel_frame(self.document, 48)
        stitcher.try_add_image(first)
        stitcher.set_crop_offsets(7, 5)
        initial = qimage_to_rgba_array(stitcher.export_image())
        self.assertFalse(stitcher.can_undo)
        self.assertEqual(stitcher.try_add_image(panel_frame(self.document, 96)).status,
                         StitchStatus.FORWARD_EXPANDED)
        forward = qimage_to_rgba_array(stitcher.export_image())
        self.assertEqual(stitcher.try_add_image(first).status, StitchStatus.UNCHANGED_OR_IN_RANGE)
        self.assertTrue(stitcher.undo_last_frame())
        np.testing.assert_array_equal(qimage_to_rgba_array(stitcher.export_image()), forward)
        self.assertEqual(stitcher.viewport_offset, 48)
        self.assertTrue(stitcher.undo_last_frame())
        np.testing.assert_array_equal(qimage_to_rgba_array(stitcher.export_image()), initial)
        self.assertEqual(stitcher.try_add_image(panel_frame(self.document, 0)).status,
                         StitchStatus.REWIND_EXPANDED)
        self.assertTrue(stitcher.undo_last_frame())
        np.testing.assert_array_equal(qimage_to_rgba_array(stitcher.export_image()), initial)
        self.assertEqual((stitcher.crop_start_px, stitcher.crop_end_px), (7, 5))

    def make_bar(self, grab, *, asynchronous=False):
        first = panel_frame(self.document, 0)
        bar = LongScreenshotControlBar(
            PixelRect(5, 6, first.width(), first.height()),
            Settings(long_shot_init_action=int(LongShotInitAction.DO_NOT_START_AUTO)),
            grab, initial_frame=first, scroll_injector=NoopScrollInjector(),
            use_async_worker=asynchronous,
        )
        self.widgets.append(bar)
        return bar

    def test_manual_button_recovery_preserves_canvas_and_stops_auto_scroll(self):
        moved = panel_frame(self.document, 48)
        failed = panel_frame(self.document, 300)
        sequence = iter((moved, failed, moved))
        bar = self.make_bar(lambda _rect: next(sequence))
        self.assertEqual(bar.capture_manual_frame(), StitchStatus.FORWARD_EXPANDED)
        self.assertTrue(bar.undo_frame_btn.isEnabled())
        self.assertEqual(bar.capture_manual_frame(), StitchStatus.MATCH_FAILED)
        self.assertFalse(bar.recovery_hint.isHidden())
        stitched = bar.stitcher.total_length
        bar._auto_scroll = True
        bar._maybe_inject_auto_scroll(cursor_in_selection=True)
        self.assertEqual(bar.scroll_injector.calls, [])
        self.assertEqual(bar.stitcher.total_length, stitched)
        self.assertEqual(bar.capture_manual_frame(), StitchStatus.UNCHANGED_OR_IN_RANGE)
        self.assertTrue(bar.recovery_hint.isHidden())
        self.assertFalse(bar.preview_widget.match_failed)
        bar.undo_last_frame()
        self.assertEqual(bar.stitcher.total_length, 164)

    def test_manual_capture_and_undo_use_worker_even_while_timer_stopped(self):
        first = threading.get_ident()
        calls = []
        grabbed = panel_frame(self.document, 48)
        bar = self.make_bar(lambda rect: calls.append((rect, threading.get_ident())) or grabbed,
                            asynchronous=True)
        bar.capture_manual_frame()
        self.wait_idle(bar)
        self.assertEqual(len(calls), 1)
        self.assertNotEqual(calls[0][1], first)
        self.assertEqual(calls[0][0], bar.selection)
        self.assertFalse(bar.is_capturing)
        self.assertEqual(bar.stitcher.total_length, 212)
        bar.undo_last_frame()
        self.wait_idle(bar)
        self.assertEqual(bar.stitcher.total_length, 164)
        self.assertFalse(bar.undo_frame_btn.isEnabled())

    def wait_idle(self, bar):
        deadline = time.monotonic() + 2
        while bar._worker_busy and time.monotonic() < deadline:
            self.app.processEvents()
            time.sleep(.006)
        self.assertFalse(bar._worker_busy)
