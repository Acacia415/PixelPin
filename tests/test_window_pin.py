"""Offline unit tests for Batch 53 Window Pin (`PinWindowWinRoi`) & #65 HideOriginalWindow."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPoint, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QPainter
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from core.system_integration import InMemorySystemIntegrationBackend
from core.window_pin import (
    InMemoryWindowPinBackend,
    SimulatedWindowEntry,
    SourceWindowState,
    compute_detected_window_roi,
    compute_hidden_offscreen_position,
)
from main import Controller
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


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


class WindowPinTests(unittest.TestCase):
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
                if hasattr(w, "close_for_shutdown"):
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

    def test_settings_defaults_validation_and_dialog_binding(self) -> None:
        s = Settings()
        self.assertFalse(s.pin_hide_original_window)
        s.validate()

        defaults_path = Path(__file__).resolve().parents[1] / "config" / "defaults.json"
        raw_defaults = json.loads(defaults_path.read_text(encoding="utf-8"))
        self.assertIs(raw_defaults["pin_hide_original_window"], False)

        for bad_bool in (0, 1, "true", None):
            with self.subTest(bad_bool=bad_bool), self.assertRaises(ValueError):
                replace(s, pin_hide_original_window=bad_bool).validate()

        profile_path = self.root / "win_pin_profile.json"
        custom = replace(s, pin_hide_original_window=True)
        export_settings(custom, profile_path)
        restored = import_settings(profile_path, Settings())
        self.assertTrue(restored.pin_hide_original_window)

        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.widgets.append(dlg)
        chk = dlg.extra_controls["pin_hide_original_window"]
        self.assertFalse(chk.isChecked())
        chk.setChecked(True)
        self.assertTrue(dlg.candidate().pin_hide_original_window)
        self.assertTrue(chk.font().bold())

    def test_roi_offset_and_multimonitor_outer_1px_parking_geometry(self) -> None:
        # Window has 7px invisible DWM shadow border on left/top/right/bottom
        win_rect = PixelRect(93, 93, 414, 314)
        vis_rect = PixelRect(100, 100, 400, 300)
        sel = PixelRect(80, 120, 200, 150)

        det = compute_detected_window_roi(
            sel,
            hwnd=0x10020,
            title="Editor",
            window_rect=win_rect,
            visible_rect=vis_rect,
        )
        self.assertIsNotNone(det)
        assert det is not None
        # Clipped to visible_rect: x=100..280 (w=180), y=120..270 (h=150)
        self.assertEqual(det.selected_screen_rect, PixelRect(100, 120, 180, 150))
        # Relative to window_rect (93, 93): x=7, y=27!
        self.assertEqual(det.source_roi_rect, PixelRect(7, 27, 180, 150))

        # Dual-monitor virtual desktop: left [-1920..0), right [0..1920) -> union (-1920, 0, 3840, 1080)
        virt = PixelRect(-1920, 0, 3840, 1080)
        left_mon = PixelRect(-1920, 0, 1920, 1080)
        right_mon = PixelRect(0, 0, 1920, 1080)
        w = PixelRect(100, 100, 500, 400)

        # Right monitor touches virtual right edge -> parks at right - 1 (1919, 0), never on left monitor!
        self.assertEqual(compute_hidden_offscreen_position(w, right_mon, virt), (1919, 0))
        # Left monitor touches virtual left edge -> parks at left - w + 1 (-1920 - 500 + 1 = -2419, 0)!
        self.assertEqual(compute_hidden_offscreen_position(w, left_mon, virt), (-2419, 0))

        # Vertical dual-monitor: top [0..1080), bottom [1080..2160), interior x -> bottom / top edges
        virt_v = PixelRect(-100, 0, 2200, 2160)
        bot_mon = PixelRect(0, 1080, 1920, 1080)
        top_mon = PixelRect(0, 0, 1920, 1080)
        self.assertEqual(compute_hidden_offscreen_position(w, bot_mon, virt_v), (0, 2159))
        self.assertEqual(compute_hidden_offscreen_position(w, top_mon, virt_v), (0, -399))

    def test_window_pin_hide_restore_states_and_convert_to_image_pin(self) -> None:
        geo = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            self.app.primaryScreen().name() or "synthetic",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        screen_img = QImage(geo.size(), QImage.Format.Format_ARGB32)
        screen_img.fill(0xFF203040)

        win_img = QImage(320, 240, QImage.Format.Format_ARGB32)
        win_img.fill(QColor("#16a34a"))

        sim_backend = InMemoryWindowPinBackend(
            windows=[
                SimulatedWindowEntry(
                    hwnd=0x55AA,
                    title="CAD 图纸预览",
                    window_rect=PixelRect(50, 60, 320, 240),
                    visible_rect=PixelRect(50, 60, 320, 240),
                    monitor_rect=PixelRect(0, 0, 1920, 1080),
                    image=win_img,
                )
            ],
            virtual_desktop=PixelRect(0, 0, 1920, 1080),
        )

        with (
            patch("main.HotkeyManager", _DummyHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
            patch("ui.overlay.cursor_position", return_value=(120, 120)),
        ):
            settings = Settings(
                capture_directory=str(self.root),
                element_detection=0,
                pin_hide_original_window=True,
            )
            ctrl = Controller(
                self.app,
                settings,
                archive_root=self.root,
                system_backend=InMemorySystemIntegrationBackend(),
                is_admin=False,
            )
            self.controllers.append(ctrl)
            ctrl.window_pin_backend = sim_backend

            # 1) Pressing 'W' in CaptureSession commits 'win_pin'
            session = CaptureSession(
                self.app,
                [ScreenFrame(mapping, screen_img, "synthetic")],
                10_000_000,
                preferences=settings,
            )
            session.selection = PixelRect(70, 80, 200, 150)
            committed: list[str] = []
            session.completed.connect(lambda _img, _r, act: committed.append(act))
            session.show()
            session.timer.stop()
            w_press = QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_W, Qt.KeyboardModifier.NoModifier, "w")
            self.app.sendEvent(session.windows[0], w_press)
            self.assertEqual(committed, ["win_pin"])
            if session.active:
                session.cancel()

            # 2) Open live Window Pin with HideOriginalWindow=True
            fallback = QImage(200, 150, QImage.Format.Format_ARGB32)
            fallback.fill(0xFF000000)
            w_pin = ctrl.pin_window_roi(fallback, PixelRect(70, 80, 200, 150))
            self.assertIsNotNone(w_pin.window_roi_session)
            self.assertTrue(sim_backend.windows[0x55AA].hidden_active)
            self.assertEqual(sim_backend.windows[0x55AA].parked_pos, (1919, 0))
            self.assertEqual(len(sim_backend.thumbnails), 1)

            # Context menu exposes "转换为图片贴图"
            menu = w_pin.build_context_menu(QPoint(100, 100))
            labels = [a.text() for a in menu.actions()]
            menu.deleteLater()
            self.assertIn("转换为图片贴图", labels)

            # Simulate source window minimized -> state updates & paints cleanly
            sim_backend.windows[0x55AA].state = SourceWindowState.MINIMIZED
            assert w_pin.window_roi_session is not None
            self.assertEqual(w_pin.window_roi_session.poll_status(), SourceWindowState.MINIMIZED)
            canvas_test = QImage(w_pin.size(), QImage.Format.Format_ARGB32)
            w_pin.render(canvas_test)

            # Restore source window to active, scale & change opacity, then Convert to Image Pin!
            sim_backend.windows[0x55AA].state = SourceWindowState.ACTIVE
            w_pin.window_roi_session.poll_status()
            w_pin.set_zoom(1.5)
            w_pin.set_opacity(0.8)

            img_pin = w_pin.convert_to_image_pin()
            self.assertIsNotNone(img_pin)
            assert img_pin is not None
            self.assertIsNone(img_pin.window_roi_session)
            self.assertAlmostEqual(img_pin.zoom, 1.5, places=2)
            self.assertAlmostEqual(img_pin.opacity, 0.8, places=2)

            # Closing the converted window pin restored the hidden original window and unregistered DWM thumbnail!
            self.assertFalse(sim_backend.windows[0x55AA].hidden_active)
            self.assertIsNone(sim_backend.windows[0x55AA].parked_pos)
            self.assertEqual(len(sim_backend.thumbnails), 0)
            self.assertEqual(sim_backend.restore_calls, [0x55AA])


if __name__ == "__main__":
    unittest.main()
