"""Offline unit tests for Phase 5 Screen Recording (MP4/GIF/WebP, key/mouse, camera PiP) & #71 QuickRecording."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

import cv2
from PIL import Image
from PySide6.QtCore import QEvent, QRectF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QPainter
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.screen_recorder import (
    RECORD_TOOLBAR_DISPLAY_CHOICES,
    CameraPipCorner,
    CameraPipSize,
    InputPollSnapshot,
    KeyBubbleHistory,
    NoopInputEventProvider,
    NullCameraProvider,
    RecordToolbarDisplayMode,
    ScreenRecordingEngine,
    SyntheticCameraProvider,
    resolve_quick_recording_output_path,
)
from core.settings_transfer import export_settings, import_settings
from core.system_integration import InMemorySystemIntegrationBackend
from main import Controller
from ui.overlay import CaptureSession
from ui.screen_record_window import ScreenRecordWindow
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


def _make_synthetic_frame(width: int, height: int, step: int) -> QImage:
    img = QImage(width, height, QImage.Format.Format_RGBA8888)
    img.fill(QColor(30, 42, 62))
    p = QPainter(img)
    p.setRenderHint(QPainter.RenderHint.Antialiasing)
    p.setBrush(QColor((50 + step * 35) % 255, (120 + step * 25) % 255, 220))
    p.setPen(Qt.PenStyle.NoPen)
    p.drawRoundedRect(QRectF(12 + (step * 8) % max(16, width - 48), 16, 36, 28), 5.0, 5.0)
    p.end()
    return img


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


class ScreenRecordingTests(unittest.TestCase):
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
                else:
                    w.close()
                w.deleteLater()
            except RuntimeError:
                pass
        for ctrl in reversed(self.controllers):
            try:
                ctrl.shutdown()
                self.app.aboutToQuit.disconnect(ctrl.shutdown)
            except (RuntimeError, TypeError):
                pass
            ctrl.deleteLater()
        self.app.processEvents()
        self._env_patch.stop()
        self._tmpdir.cleanup()

    def test_settings_defaults_validation_and_profile_roundtrip(self) -> None:
        s = Settings()
        self.assertFalse(s.save_quick_recording_enabled)
        self.assertEqual(s.save_quick_recording_template, "")
        self.assertEqual(s.save_quick_recording_conflict, 1)
        self.assertEqual(s.record_fps, 24)
        self.assertEqual(s.record_format, "mp4")
        self.assertTrue(s.record_show_key_mouse)
        self.assertTrue(s.record_smooth_mouse_track)
        self.assertFalse(s.record_simplify_mouse_animation)
        self.assertEqual(s.record_keyboard_max_history, 3)
        self.assertEqual(s.record_keyboard_keep_time, 2)
        self.assertEqual(s.record_keyboard_max_continue_char, 15)
        self.assertTrue(s.record_exit_after_encode)
        self.assertEqual(s.record_toolbar_display_mode, int(RecordToolbarDisplayMode.ALWAYS_SHOW))
        s.validate()

        self.assertEqual(
            tuple(v for _lbl, v in RECORD_TOOLBAR_DISPLAY_CHOICES),
            (0, 1, 2),
        )

        defaults_path = Path(__file__).resolve().parents[1] / "config" / "defaults.json"
        raw_defaults = json.loads(defaults_path.read_text(encoding="utf-8"))
        self.assertIs(raw_defaults["save_quick_recording_enabled"], False)
        self.assertEqual(raw_defaults["save_quick_recording_conflict"], 1)
        self.assertEqual(raw_defaults["record_fps"], 24)
        self.assertEqual(raw_defaults["record_format"], "mp4")

        for bad_fps in (0, 10, 45, 120, True, "24"):
            with self.subTest(bad_fps=bad_fps), self.assertRaises(ValueError):
                replace(s, record_fps=bad_fps).validate()

        for bad_fmt in ("", "avi", "mkv", "MP4"):
            with self.subTest(bad_fmt=bad_fmt), self.assertRaises(ValueError):
                replace(s, record_format=bad_fmt).validate()

        for bad_conflict in (-1, 2, True):
            with self.subTest(bad_conflict=bad_conflict), self.assertRaises(ValueError):
                replace(s, save_quick_recording_conflict=bad_conflict).validate()

        for field_name, bad_val in (
            ("record_keyboard_max_history", 0),
            ("record_keyboard_max_history", 11),
            ("record_keyboard_keep_time", 0),
            ("record_keyboard_keep_time", 11),
            ("record_keyboard_max_continue_char", 0),
            ("record_keyboard_max_continue_char", 51),
            ("record_toolbar_display_mode", 3),
        ):
            with self.subTest(field=field_name, val=bad_val), self.assertRaises(ValueError):
                replace(s, **{field_name: bad_val}).validate()

        # Non-D drive template rejected
        with self.assertRaises(ValueError):
            replace(s, save_quick_recording_template="C:/Videos/rec.mp4").validate()

        profile_path = self.root / "recording_profile.json"
        custom = replace(
            s,
            save_quick_recording_enabled=True,
            save_quick_recording_template=str(self.root / "rec_$yyyy-MM-dd$.gif"),
            save_quick_recording_conflict=0,
            record_fps=30,
            record_format="gif",
            record_keyboard_max_history=5,
            record_keyboard_keep_time=4,
            record_keyboard_max_continue_char=20,
            record_exit_after_encode=False,
            record_toolbar_display_mode=int(RecordToolbarDisplayMode.ALWAYS_HIDE_IN_CAPTURE),
        )
        export_settings(custom, profile_path)
        restored = import_settings(profile_path, Settings())
        self.assertTrue(restored.save_quick_recording_enabled)
        self.assertEqual(restored.record_fps, 30)
        self.assertEqual(restored.record_format, "gif")
        self.assertEqual(restored.record_keyboard_max_history, 5)
        self.assertFalse(restored.record_exit_after_encode)

    def test_keystroke_bubble_merge_history_limit_and_expiration(self) -> None:
        hist = KeyBubbleHistory(max_history_count=2, keep_time_s=2, max_continue_char=4)
        for idx, ch in enumerate(("h", "e", "l", "l", "o")):
            hist.push_key(ch, is_plain_char=True, now_s=0.1 * idx)
        # First 4 chars merged into 'hell', 5th char starts 'o'
        active = hist.active_bubbles(0.5)
        self.assertEqual([txt for txt, _op in active], ["hell", "o"])

        # Shortcut pushes a new bubble and evicts oldest ('hell') due to max_history_count=2
        hist.push_key("Ctrl+S", is_plain_char=False, now_s=0.6)
        active2 = hist.active_bubbles(0.7)
        self.assertEqual([txt for txt, _op in active2], ["o", "Ctrl+S"])

        # After keep_time_s (2s) expires, bubbles are pruned
        self.assertEqual(hist.active_bubbles(3.0), ())

    def test_mouse_ripple_camera_pip_and_mp4_gif_webp_real_encoding(self) -> None:
        # Odd dimensions (161 x 121) verify automatic even-padding for MP4 encoders
        sel = PixelRect(10, 10, 161, 121)
        cam = SyntheticCameraProvider()
        self.assertTrue(cam.start())
        cam_img = cam.grab_frame()

        eng = ScreenRecordingEngine(
            sel,
            fps=24,
            fmt="mp4",
            show_key_mouse=True,
            camera_enabled=True,
            camera_size_level=int(CameraPipSize.SMALL),
            camera_corner=int(CameraPipCorner.BOTTOM_RIGHT),
        )
        eng.start(now_mono=100.0)
        buttons_cycle = [frozenset({"left"}), frozenset(), frozenset({"right"}), frozenset({"middle"}), frozenset(), frozenset()]
        for i in range(6):
            raw = _make_synthetic_frame(161, 121, i)
            snap = InputPollSnapshot(
                cursor_physical=(35 + i * 10, 45 + i * 6),
                pressed_buttons=buttons_cycle[i],
                key_events=(("a", True),) if i == 1 else (("Ctrl+C", False),) if i == 3 else (),
            )
            self.assertTrue(eng.record_step(raw, snap, cam_img, timestamp_s=i * 0.05))
        eng.stop()
        cam.stop()
        self.assertEqual(eng.frame_count, 6)

        # 1) MP4 export & readback verification
        mp4_path = eng.export_to_file(self.root / "clip.mp4", fmt="mp4")
        self.assertTrue(mp4_path.is_file())
        self.assertGreater(mp4_path.stat().st_size, 256)
        cap = cv2.VideoCapture(str(mp4_path))
        try:
            self.assertTrue(cap.isOpened())
            self.assertEqual(int(cap.get(cv2.CAP_PROP_FRAME_COUNT)), 6)
            ok, decoded = cap.read()
            self.assertTrue(ok)
            self.assertEqual(decoded.shape[:2], (122, 162))
        finally:
            cap.release()

        # 2) Animated GIF export & readback verification
        gif_path = eng.export_to_file(self.root / "clip.gif", fmt="gif")
        self.assertTrue(gif_path.is_file())
        with Image.open(gif_path) as im_gif:
            self.assertTrue(getattr(im_gif, "is_animated", False))
            self.assertEqual(im_gif.n_frames, 6)
            self.assertEqual(im_gif.size, (161, 121))

        # 3) Animated WebP export & readback verification
        webp_path = eng.export_to_file(self.root / "clip.webp", fmt="webp")
        self.assertTrue(webp_path.is_file())
        with Image.open(webp_path) as im_webp:
            self.assertTrue(getattr(im_webp, "is_animated", False))
            self.assertEqual(im_webp.n_frames, 6)
            self.assertEqual(im_webp.size, (161, 121))

    def test_quick_recording_conflict_modes_and_save_panel_controls(self) -> None:
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.widgets.append(dlg)
        self.assertEqual(len(dlg.save_sections), 3)
        self.assertIsNotNone(dlg.quick_recording_section)
        qr_enable = dlg.extra_controls["save_quick_recording_enabled"]
        self.assertFalse(qr_enable.isChecked())
        self.assertFalse(dlg.quick_recording_group.isEnabled())

        qr_enable.setChecked(True)
        self.assertTrue(dlg.quick_recording_group.isEnabled())
        qr_sec = dlg.quick_recording_section
        assert qr_sec is not None
        picker_items = [qr_sec.template.selector.itemText(i) for i in range(qr_sec.template.selector.count())]
        self.assertEqual(picker_items, [".mp4", ".gif", ".webp"])
        qr_sec.choose_suffix(".webp")
        self.assertTrue(qr_sec.preview.text().endswith(".webp"))

        # Conflict 1 (numeric suffix _1) vs Conflict 0 (overwrite)
        fixed_tpl = str(self.root / "quick_demo.mp4")
        s_suffix = Settings(
            capture_directory=str(self.root),
            save_quick_recording_enabled=True,
            save_quick_recording_template=fixed_tpl,
            save_quick_recording_conflict=1,
        )
        p1 = resolve_quick_recording_output_path(s_suffix, self.root, reserve=True)
        p1.write_bytes(b"first")
        p2 = resolve_quick_recording_output_path(s_suffix, self.root, reserve=True)
        self.assertEqual(p1.name, "quick_demo.mp4")
        self.assertEqual(p2.name, "quick_demo_1.mp4")

        s_overwrite = replace(s_suffix, save_quick_recording_conflict=0)
        p_over = resolve_quick_recording_output_path(s_overwrite, self.root, reserve=True)
        self.assertEqual(p_over.name, "quick_demo.mp4")

    def test_screen_record_window_lifecycle_pause_rerecord_and_controller_integration(self) -> None:
        geo = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            self.app.primaryScreen().name() or "synthetic",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        screen_img = QImage(geo.size(), QImage.Format.Format_ARGB32)
        screen_img.fill(0xFF203040)

        step_counter = [0]

        def _grab(rect: PixelRect) -> QImage:
            step_counter[0] += 1
            return _make_synthetic_frame(rect.width, rect.height, step_counter[0])

        # 1) NullCameraProvider emits friendly error and unchecks camera button without crashing
        win = ScreenRecordWindow(
            PixelRect(20, 20, 160, 120),
            Settings(capture_directory=str(self.root), record_exit_after_encode=False),
            _grab,
            input_provider=NoopInputEventProvider(),
            camera_provider=NullCameraProvider(),
        )
        self.widgets.append(win)
        errors: list[str] = []
        win.error.connect(errors.append)
        win.camera_btn.setChecked(True)
        self.assertFalse(win.camera_btn.isChecked())
        self.assertEqual(len(errors), 1)

        # Pause skips frame capture; resume continues; rerecord resets frame count
        win.start_recording()
        win._timer.stop()
        win.capture_tick(timestamp_s=0.05)
        count_before_pause = win.engine.frame_count
        win.toggle_pause_resume()
        self.assertTrue(win.engine.is_paused)
        self.assertFalse(win.capture_tick(timestamp_s=0.10))
        self.assertEqual(win.engine.frame_count, count_before_pause)
        win.toggle_pause_resume()
        self.assertTrue(win.capture_tick(timestamp_s=0.15))
        self.assertEqual(win.engine.frame_count, count_before_pause + 1)

        win.rerecord()
        win._timer.stop()
        self.assertEqual(win.engine.frame_count, 1)
        win.stop_recording()
        manual_out = win.export_manual(self.root / "manual_clip.gif")
        self.assertIsNotNone(manual_out)
        assert manual_out is not None
        self.assertTrue(manual_out.is_file())
        win.close_session()

        # 2) CaptureSession 'V' shortcut + Controller quick recording export + save_after_actions clipboard URL
        with (
            patch("main.HotkeyManager", _DummyHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
            patch("ui.overlay.cursor_position", return_value=(80, 80)),
        ):
            out_dir = self.root / "captures"
            out_dir.mkdir(parents=True, exist_ok=True)
            settings = Settings(
                capture_directory=str(out_dir),
                element_detection=0,
                save_quick_recording_enabled=True,
                save_quick_recording_template=str(out_dir / "auto_rec.webp"),
                record_format="webp",
                record_exit_after_encode=True,
                save_after_actions=2,  # Copy local file path to clipboard
            )
            ctrl = Controller(
                self.app,
                settings,
                archive_root=self.root,
                system_backend=InMemorySystemIntegrationBackend(),
                is_admin=False,
            )
            self.controllers.append(ctrl)
            ctrl._record_frame_grabber = _grab

            session = CaptureSession(
                self.app,
                [ScreenFrame(mapping, screen_img, "synthetic")],
                10_000_000,
                preferences=settings,
            )
            session.selection = PixelRect(30, 30, 160, 120)
            committed: list[str] = []
            session.completed.connect(lambda _img, _r, act: committed.append(act))
            session.show()
            session.timer.stop()
            v_press = QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_V, Qt.KeyboardModifier.NoModifier, "v")
            self.app.sendEvent(session.windows[0], v_press)
            self.assertEqual(committed, ["record"])
            if session.active:
                session.cancel()

            ctrl.desktop_action("gif")
            # Simulate selection completed -> start_screen_record_session
            rec_win = ctrl.start_screen_record_session(PixelRect(30, 30, 160, 120))
            self.assertIsNotNone(ctrl.record_session)
            rec_win.start_recording()
            rec_win._timer.stop()
            rec_win.capture_tick(timestamp_s=0.04)
            saved_quick = rec_win.stop_recording()
            self.assertIsNotNone(saved_quick)
            assert saved_quick is not None
            self.assertTrue(saved_quick.is_file())
            self.assertIsNone(ctrl.record_session)
            self.assertEqual(self.app.clipboard().text(), str(saved_quick))


if __name__ == "__main__":
    unittest.main()
