"""Offline unit tests for Phase 4 scrolling long screenshot & migration item #28."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

import numpy as np
from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.long_screenshot import (
    LONG_SHOT_INIT_ACTION_CHOICES,
    SUPER_LONG_THRESHOLD_PX,
    LongScreenshotStitcher,
    LongShotInitAction,
    NoopScrollInjector,
    ScrollDirection,
    StitchStatus,
    compute_auto_scroll_step,
    qimage_to_rgba_array,
    rgba_array_to_qimage,
)
from core.settings_transfer import export_settings, import_settings
from core.system_integration import InMemorySystemIntegrationBackend
from main import Controller
from ui.long_screenshot_window import LongScreenshotControlBar
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


def _build_patterned_scroll_document(
    length: int = 640,
    cross: int = 240,
    *,
    vertical: bool = True,
) -> np.ndarray:
    """Create a rich, deterministic RGBA document with unique row/col bands."""
    h, w = (length, cross) if vertical else (cross, length)
    ys = np.arange(h, dtype=np.int32)[:, None]
    xs = np.arange(w, dtype=np.int32)[None, :]
    coord = ys if vertical else xs
    ortho = xs if vertical else ys

    band = coord // 16
    checker = (((coord // 6) + (ortho // 8)) % 2) * 38
    r = ((band * 53 + ortho * 2 + checker) % 220 + 20).astype(np.uint8)
    g = ((band * 97 + ortho * 3 + 35 - checker // 2) % 220 + 20).astype(np.uint8)
    b = ((band * 149 + ortho + checker) % 220 + 20).astype(np.uint8)
    a = np.full((h, w), 255, dtype=np.uint8)
    return np.stack([r, g, b, a], axis=-1)


def _extract_viewport_frame(
    doc: np.ndarray,
    offset: int,
    viewport_len: int,
    *,
    vertical: bool = True,
    sticky_start: int = 24,
    sticky_end: int = 24,
) -> QImage:
    """Slice a viewport at `offset` and overlay fixed header/footer + scrollbar."""
    if vertical:
        view = doc[offset : offset + viewport_len, :, :].copy()
        if sticky_start > 0:
            view[:sticky_start, :, :3] = (36, 48, 72)
            view[sticky_start - 2 : sticky_start, :, :3] = (220, 225, 235)
        if sticky_end > 0:
            view[-sticky_end:, :, :3] = (44, 52, 60)
            view[-sticky_end : -sticky_end + 2, :, :3] = (210, 215, 225)
        # Static right scrollbar track
        view[:, -6:, :3] = (230, 232, 236)
    else:
        view = doc[:, offset : offset + viewport_len, :].copy()
        if sticky_start > 0:
            view[:, :sticky_start, :3] = (36, 48, 72)
        if sticky_end > 0:
            view[:, -sticky_end:, :3] = (44, 52, 60)
        view[-6:, :, :3] = (230, 232, 236)
    return rgba_array_to_qimage(view)


class _DummyHotkeys:
    def __init__(self, *_a, **_kw):
        from PySide6.QtCore import QObject, Signal

        class _SigHost(QObject):
            activated = Signal(str)

        self._host = _SigHost()
        self.activated = self._host.activated

    def prepare_game_mode_flag(self, _enabled: bool) -> None:
        pass

    def is_fullscreen_game_active(self) -> bool:
        return False

    def configure(self, cap, pin, tr, disabled):
        return {
            "capture": {"key": cap, "registered": not disabled, "disabled": disabled},
            "pin": {"key": pin, "registered": not disabled, "disabled": disabled},
            "translate": {"key": tr, "registered": bool(tr) and not disabled, "disabled": disabled or not tr},
        }

    def shutdown(self) -> None:
        pass


class LongScreenshotTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self) -> None:
        base_tmp = Path(__file__).resolve().parents[1] / "work" / "temp"
        base_tmp.mkdir(parents=True, exist_ok=True)
        self._tmpdir = tempfile.TemporaryDirectory(dir=str(base_tmp))
        self.root = Path(self._tmpdir.name)
        self._env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env_patch.start()
        self.widgets: list = []
        self.controllers: list[Controller] = []

    def tearDown(self) -> None:
        for w in reversed(self.widgets):
            try:
                if hasattr(w, "close_session"):
                    w.close_session()
                elif hasattr(w, "close_for_shutdown"):
                    w.close_for_shutdown()
                elif hasattr(w, "reject"):
                    w.reject()
                    w.close()
                else:
                    w.close()
                w.deleteLater()
            except RuntimeError:
                pass
        for ctrl in reversed(self.controllers):
            pins = list(getattr(ctrl, "pins", ()))
            try:
                ctrl.shutdown()
                self.app.aboutToQuit.disconnect(ctrl.shutdown)
            except (RuntimeError, TypeError):
                pass
            for p in pins:
                try:
                    p.deleteLater()
                except RuntimeError:
                    pass
            ctrl.deleteLater()
        self.widgets.clear()
        self.controllers.clear()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self._env_patch.stop()
        self._tmpdir.cleanup()

    def test_settings_defaults_validation_and_profile_roundtrip(self) -> None:
        s = Settings()
        self.assertEqual(s.long_shot_init_action, int(LongShotInitAction.VERTICAL))
        self.assertFalse(s.long_shot_auto_crop)
        self.assertTrue(s.long_shot_respond_shortcuts)
        s.validate()

        # Combobox order strictly matches 0x140035f60 lines 1332-1349: 0, 3, 1, 2
        self.assertEqual(
            tuple(v for _lbl, v in LONG_SHOT_INIT_ACTION_CHOICES),
            (0, 3, 1, 2),
        )

        defaults_path = Path(__file__).resolve().parents[1] / "config" / "defaults.json"
        raw_defaults = json.loads(defaults_path.read_text(encoding="utf-8"))
        self.assertEqual(raw_defaults["long_shot_init_action"], 1)
        self.assertIs(raw_defaults["long_shot_auto_crop"], False)
        self.assertIs(raw_defaults["long_shot_respond_shortcuts"], True)

        for bad_init in (-1, 4, 99, True, "1"):
            with self.subTest(bad_init=bad_init), self.assertRaises(ValueError):
                replace(s, long_shot_init_action=bad_init).validate()

        for bad_bool in (0, 1, "false", None):
            with self.subTest(bad_bool=bad_bool), self.assertRaises(ValueError):
                replace(s, long_shot_auto_crop=bad_bool).validate()
            with self.subTest(bad_bool=bad_bool), self.assertRaises(ValueError):
                replace(s, long_shot_respond_shortcuts=bad_bool).validate()

        profile_path = self.root / "long_shot_profile.json"
        custom = replace(
            s,
            long_shot_init_action=int(LongShotInitAction.SHOW_START_STOP),
            long_shot_auto_crop=True,
            long_shot_respond_shortcuts=False,
        )
        export_settings(custom, profile_path)
        restored = import_settings(profile_path, Settings())
        self.assertEqual(restored.long_shot_init_action, int(LongShotInitAction.SHOW_START_STOP))
        self.assertTrue(restored.long_shot_auto_crop)
        self.assertFalse(restored.long_shot_respond_shortcuts)

    def test_vertical_stitching_strips_fixed_header_and_footer_seamlessly(self) -> None:
        doc = _build_patterned_scroll_document(length=600, cross=240, vertical=True)
        viewport_h = 200
        stitcher = LongScreenshotStitcher(direction=ScrollDirection.VERTICAL)

        offsets = [0, 0, 40, 85, 130, 180, 230, 280, 330, 380, 400]
        statuses: list[StitchStatus] = []
        for off in offsets:
            frame = _extract_viewport_frame(
                doc,
                off,
                viewport_h,
                vertical=True,
                sticky_start=26,
                sticky_end=26,
            )
            res = stitcher.try_add_image(frame)
            statuses.append(res.status)

        self.assertEqual(statuses[0], StitchStatus.UNCHANGED_OR_IN_RANGE)
        self.assertEqual(statuses[1], StitchStatus.UNCHANGED_OR_IN_RANGE)
        self.assertIn(StitchStatus.FORWARD_EXPANDED, statuses[2:])
        self.assertAlmostEqual(stitcher.total_length, 600, delta=3)

        stitched = stitcher.export_image()
        self.assertEqual(stitched.width(), 240)
        self.assertAlmostEqual(stitched.height(), 600, delta=3)

        # Verify interior rows (away from first header and final footer) match document content
        # without any sticky header (36, 48, 72) or sticky footer (44, 52, 60) ghosts!
        arr = qimage_to_rgba_array(stitched)
        interior = arr[60 : arr.shape[0] - 60, 20:180, :3]
        ref_interior = doc[60 : arr.shape[0] - 60, 20:180, :3]
        if interior.shape == ref_interior.shape:
            mae = float(np.mean(np.abs(interior.astype(np.int16) - ref_interior.astype(np.int16))))
            self.assertLess(mae, 4.0)

    def test_horizontal_stitching_and_direction_reset(self) -> None:
        doc = _build_patterned_scroll_document(length=560, cross=180, vertical=False)
        viewport_w = 200
        stitcher = LongScreenshotStitcher(direction=ScrollDirection.HORIZONTAL)

        for off in (0, 45, 95, 145, 195, 245, 300, 360):
            frame = _extract_viewport_frame(
                doc,
                off,
                viewport_w,
                vertical=False,
                sticky_start=20,
                sticky_end=20,
            )
            stitcher.try_add_image(frame)

        out = stitcher.export_image()
        self.assertEqual(out.height(), 180)
        self.assertAlmostEqual(out.width(), 560, delta=3)

        stitcher.reset(direction=ScrollDirection.VERTICAL)
        self.assertFalse(stitcher.has_image)
        self.assertEqual(stitcher.total_length, 0)

    def test_reverse_scroll_updates_green_viewport_cursor_and_auto_crop(self) -> None:
        doc = _build_patterned_scroll_document(length=520, cross=220, vertical=True)
        vh = 180

        # 1) Without AutoCrop: scrolling back moves green frame cursor without shrinking canvas
        s_keep = LongScreenshotStitcher(direction=ScrollDirection.VERTICAL, auto_crop_on_reverse=False)
        for off in (0, 50, 100, 150, 200):
            s_keep.try_add_image(_extract_viewport_frame(doc, off, vh, sticky_start=20, sticky_end=20))
        peak_len = s_keep.total_length
        self.assertAlmostEqual(peak_len, 380, delta=2)

        rewind_res = s_keep.try_add_image(
            _extract_viewport_frame(doc, 140, vh, sticky_start=20, sticky_end=20)
        )
        self.assertEqual(rewind_res.status, StitchStatus.UNCHANGED_OR_IN_RANGE)
        self.assertEqual(s_keep.total_length, peak_len)
        v_start, v_end = s_keep.viewport_fraction()
        self.assertGreater(v_start, 0.25)
        self.assertLess(v_end, 0.90)

        # 2) With AutoCrop=True: scrolling back after forward expansion trims overscrolled tail
        s_crop = LongScreenshotStitcher(direction=ScrollDirection.VERTICAL, auto_crop_on_reverse=True)
        for off in (0, 50, 100, 150, 200):
            s_crop.try_add_image(_extract_viewport_frame(doc, off, vh, sticky_start=20, sticky_end=20))
        self.assertAlmostEqual(s_crop.total_length, 380, delta=2)

        s_crop.try_add_image(_extract_viewport_frame(doc, 140, vh, sticky_start=20, sticky_end=20))
        self.assertAlmostEqual(s_crop.total_length, 320, delta=3)

    def test_mismatch_red_frame_max_length_and_adaptive_scroll_step(self) -> None:
        # 5-tier adaptive wheel delta (0x14008c4e0 lines 368-382)
        self.assertEqual(compute_auto_scroll_step(200), 25)
        self.assertEqual(compute_auto_scroll_step(400), 35)
        self.assertEqual(compute_auto_scroll_step(600), 45)
        self.assertEqual(compute_auto_scroll_step(800), 55)
        self.assertEqual(compute_auto_scroll_step(1000), 65)

        doc = _build_patterned_scroll_document(length=500, cross=200, vertical=True)
        s_limited = LongScreenshotStitcher(direction=ScrollDirection.VERTICAL, max_length=250)
        s_limited.try_add_image(_extract_viewport_frame(doc, 0, 180, sticky_start=16, sticky_end=16))
        s_limited.try_add_image(_extract_viewport_frame(doc, 50, 180, sticky_start=16, sticky_end=16))
        max_res = s_limited.try_add_image(
            _extract_viewport_frame(doc, 100, 180, sticky_start=16, sticky_end=16)
        )
        self.assertEqual(max_res.status, StitchStatus.MAX_LENGTH_REACHED)
        self.assertLessEqual(s_limited.total_length, 250)

        # Unrelated noise frame triggers MATCH_FAILED and preview red warning frame
        rng = np.random.default_rng(42)
        noise_arr = rng.integers(0, 255, size=(180, 200, 4), dtype=np.uint8)
        noise_arr[:, :, 3] = 255
        noise_img = rgba_array_to_qimage(noise_arr)

        frames = [_extract_viewport_frame(doc, 0, 180, sticky_start=16, sticky_end=16), noise_img]
        idx_ref = [0]

        def _grab(_rect: PixelRect) -> QImage:
            i = min(idx_ref[0], len(frames) - 1)
            idx_ref[0] += 1
            return frames[i]

        injector = NoopScrollInjector()
        bar = LongScreenshotControlBar(
            PixelRect(20, 20, 200, 420),
            Settings(long_shot_init_action=int(LongShotInitAction.VERTICAL)),
            _grab,
            initial_frame=frames[0],
            scroll_injector=injector,
        )
        self.widgets.append(bar)
        bar.stop_capture_loop()
        bar.set_auto_scroll(True)
        idx_ref[0] = 1
        with patch("ui.long_screenshot_window.is_shift_key_down", return_value=False):
            status = bar.capture_tick(cursor_in_selection=True)
        self.assertEqual(status, StitchStatus.MATCH_FAILED)
        self.assertTrue(bar.preview_widget.match_failed)
        self.assertEqual(injector.calls, [(True, 35)])  # height 420 -> tier 35

        # Super-long (> 29000px) disables Pin button while keeping Save/Copy enabled
        with patch.object(bar.stitcher, "stitched_dimensions", return_value=(200, SUPER_LONG_THRESHOLD_PX + 10)):
            bar._super_long_mode = True
            bar._refresh_ui_after_stitch(match_failed=False)
            self.assertFalse(bar.pin_btn.isEnabled())
            self.assertTrue(bar.save_btn.isEnabled())
            self.assertTrue(bar.copy_btn.isEnabled())

    def test_control_bar_init_actions_crop_sliders_and_respond_shortcuts(self) -> None:
        doc = _build_patterned_scroll_document(length=420, cross=200, vertical=True)
        f0 = _extract_viewport_frame(doc, 0, 180, sticky_start=16, sticky_end=16)
        f1 = _extract_viewport_frame(doc, 60, 180, sticky_start=16, sticky_end=16)

        # Init action 0 & 3: StartStopButton visible, does NOT start capturing automatically
        for manual_mode in (LongShotInitAction.DO_NOT_START_AUTO, LongShotInitAction.SHOW_START_STOP):
            bar_m = LongScreenshotControlBar(
                PixelRect(10, 10, 200, 180),
                Settings(long_shot_init_action=int(manual_mode)),
                lambda _r: f1,
                initial_frame=f0,
            )
            self.widgets.append(bar_m)
            for button in (*bar_m._terminal_buttons, bar_m.close_btn, bar_m.start_stop_btn):
                self.assertEqual(button.text(), "")
                self.assertTrue(button.accessibleName())
                self.assertFalse(button.icon().isNull())
            self.assertFalse(bar_m.start_stop_btn.isHidden())
            self.assertFalse(bar_m.is_capturing)
            bar_m.toggle_start_stop()
            self.assertTrue(bar_m.is_capturing)
            self.assertEqual(bar_m.start_stop_btn.accessibleName(), "停止")
            bar_m.toggle_start_stop()
            self.assertFalse(bar_m.is_capturing)

        # Init action 2 (HORIZONTAL): StartStopButton hidden, starts capturing immediately in horizontal mode
        bar_h = LongScreenshotControlBar(
            PixelRect(10, 10, 200, 180),
            Settings(
                long_shot_init_action=int(LongShotInitAction.HORIZONTAL),
                long_shot_respond_shortcuts=False,
            ),
            lambda _r: f0,
            initial_frame=f0,
        )
        self.widgets.append(bar_h)
        self.assertTrue(bar_h.start_stop_btn.isHidden())
        self.assertTrue(bar_h.is_capturing)
        self.assertEqual(bar_h.stitcher.direction, ScrollDirection.HORIZONTAL)
        bar_h.stop_capture_loop()

        # RespondToShortcuts=False ignores Enter, allows Escape
        completed_actions: list[str] = []
        bar_h.completed.connect(lambda _img, act: completed_actions.append(act))
        enter_ev = QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Return, Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(bar_h, enter_ev)
        self.assertEqual(completed_actions, [])

        # Crop sliders trim start and end accurately
        bar_v = LongScreenshotControlBar(
            PixelRect(10, 10, 200, 180),
            Settings(long_shot_init_action=int(LongShotInitAction.DO_NOT_START_AUTO)),
            lambda _r: f1,
            initial_frame=f0,
        )
        self.widgets.append(bar_v)
        bar_v._ingest_frame(f1)
        full_h = bar_v.stitcher.total_length
        bar_v._toggle_crop_panel()
        self.assertTrue(bar_v.crop_panel.isVisible())
        bar_v.crop_panel.start_slider.setValue(20)
        bar_v.crop_panel.end_slider.setValue(30)
        exported = bar_v.export_final_image()
        self.assertEqual(exported.height(), full_h - 50)

    def test_settings_dialog_and_controller_end_to_end_integration(self) -> None:
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.widgets.append(dlg)
        init_combo = dlg.extra_controls["long_shot_init_action"]
        auto_crop_chk = dlg.extra_controls["long_shot_auto_crop"]
        shortcuts_chk = dlg.extra_controls["long_shot_respond_shortcuts"]

        init_combo.setCurrentIndex(init_combo.findData(int(LongShotInitAction.SHOW_START_STOP)))
        auto_crop_chk.setChecked(True)
        shortcuts_chk.setChecked(False)
        cand = dlg.candidate()
        self.assertEqual(cand.long_shot_init_action, int(LongShotInitAction.SHOW_START_STOP))
        self.assertTrue(cand.long_shot_auto_crop)
        self.assertFalse(cand.long_shot_respond_shortcuts)
        self.assertTrue(init_combo._settings_label.font().bold())

        doc = _build_patterned_scroll_document(length=400, cross=200, vertical=True)
        frame_0 = _extract_viewport_frame(doc, 0, 160, sticky_start=16, sticky_end=16)
        frame_1 = _extract_viewport_frame(doc, 50, 160, sticky_start=16, sticky_end=16)

        geo = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            self.app.primaryScreen().name() or "synthetic",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        screen_img = QImage(geo.size(), QImage.Format.Format_ARGB32)
        screen_img.fill(0xFF203040)

        with (
            patch("main.HotkeyManager", _DummyHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
            patch("ui.overlay.cursor_position", return_value=(100, 100)),
        ):
            auto_dir = self.root / "captures"
            auto_dir.mkdir(parents=True, exist_ok=True)
            settings = Settings(
                capture_directory=str(auto_dir),
                element_detection=0,
                long_shot_init_action=int(LongShotInitAction.DO_NOT_START_AUTO),
                save_auto_enabled=True,
                save_auto_types=32,  # Only bit 32 (Long Screenshot) enabled!
            )
            ctrl = Controller(
                self.app,
                settings,
                archive_root=self.root,
                system_backend=InMemorySystemIntegrationBackend(),
                is_admin=False,
            )
            self.controllers.append(ctrl)
            ctrl._long_shot_frame_grabber = lambda _r: frame_1

            # 1) Pressing 'L' in CaptureSession commits 'long_shot'
            session = CaptureSession(
                self.app,
                [ScreenFrame(mapping, screen_img, "synthetic")],
                10_000_000,
                preferences=settings,
            )
            session.selection = PixelRect(40, 40, 200, 160)
            committed: list[str] = []
            session.completed.connect(lambda _img, _r, act: committed.append(act))
            session.show()
            session.timer.stop()
            l_press = QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_L, Qt.KeyboardModifier.NoModifier, "l")
            self.app.sendEvent(session.windows[0], l_press)
            self.assertEqual(committed, ["long_shot"])
            if session.active:
                session.cancel()
            session.dispose()

            # 2) Controller enters LongScreenshotControlBar, syncs AutoCrop, and finishes with 'edit' + bit-32 auto-save
            ctrl.selection_completed(frame_0, PixelRect(40, 40, 200, 160), "long_shot")
            self.assertIsNotNone(ctrl.long_shot_session)
            ls_bar = ctrl.long_shot_session
            assert ls_bar is not None
            ls_bar._ingest_frame(frame_1)
            ls_bar.crop_panel.auto_crop_check.setChecked(True)
            self.assertTrue(ctrl.settings.long_shot_auto_crop)

            with patch.object(ctrl, "queue_save") as mock_queue_save:
                ls_bar.finish_with_action("edit")
                self.assertIsNone(ctrl.long_shot_session)
                self.assertEqual(len(ctrl.pins), 1)
                self.assertTrue(ctrl.pins[0]._markup_bar_open)
                mock_queue_save.assert_called_once()
                self.assertEqual(mock_queue_save.call_args[0][1], "auto")


if __name__ == "__main__":
    unittest.main()
