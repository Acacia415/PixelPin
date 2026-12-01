"""Offline tests for `Screenshot/qrCodeDetect` (#17) & `Screenshot/MaxHistoryScreenshotCount` (#18)."""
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
import numpy as np
from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent, QPainter
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.qrcode_detector import QRCodeDetectMode, detect_qrcodes_in_image
from core.screenshot_history import ScreenshotHistoryStore
from core.settings_transfer import export_settings, import_settings
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


def _render_qr_qimage(payload: str, size: int = 150) -> QImage:
    encoder = cv2.QRCodeEncoder.create()
    mat = encoder.encode(payload)
    scaled = cv2.resize(mat, (size, size), interpolation=cv2.INTER_NEAREST)
    rgba = cv2.cvtColor(scaled, cv2.COLOR_GRAY2BGRA)
    h, w = rgba.shape[:2]
    qimg = QImage(rgba.data, w, h, w * 4, QImage.Format.Format_ARGB32)
    return qimg.copy()


class CaptureQRCodeAndHistoryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="qr-hist-")
        self.root = Path(self._tmp.name).resolve()
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env.start()
        self.sessions: list[CaptureSession] = []
        self.dialogs: list[SettingsDialog] = []

    def tearDown(self):
        for s in self.sessions:
            s.dispose()
        for dlg in self.dialogs:
            dlg.close_for_shutdown()
            dlg.deleteLater()
        self.app.processEvents()
        self._env.stop()
        self._tmp.cleanup()

    def _build_screen_frame(
        self,
        *,
        bg_color: str = "#f8fafc",
        qr_payload: str | None = None,
        qr_pos: tuple[int, int] = (100, 90),
    ) -> ScreenFrame:
        geometry = self.app.primaryScreen().geometry()
        image = QImage(geometry.size(), QImage.Format.Format_ARGB32)
        image.fill(QColor(bg_color))
        if qr_payload is not None:
            qr_img = _render_qr_qimage(qr_payload, size=150)
            painter = QPainter(image)
            painter.drawImage(qr_pos[0], qr_pos[1], qr_img)
            painter.end()
        mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, image.width(), image.height()),
            PixelRect(geometry.x(), geometry.y(), image.width(), image.height()),
            1.0,
        )
        return ScreenFrame(mapping, image, "synthetic")

    def _make_session(
        self,
        preferences: Settings | None = None,
        *,
        frame: ScreenFrame | None = None,
        selection: PixelRect | None = PixelRect(60, 60, 320, 240),
        screenshot_history: ScreenshotHistoryStore | None = None,
    ):
        prefs = preferences or Settings()
        active_frame = frame or self._build_screen_frame()
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            session = CaptureSession(
                self.app,
                [active_frame],
                10_000_000,
                detector=None,
                preferences=prefs,
                screenshot_history=screenshot_history,
            )
            self.sessions.append(session)
            session.selection = selection
            session.show()
            session.timer.stop()
            session.show_selection_tools()
            self.app.processEvents()
        return session, session.windows[0]

    def _send_mouse(
        self,
        window,
        event_type: QEvent.Type,
        point: tuple[int, int],
        button: Qt.MouseButton = Qt.MouseButton.LeftButton,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        buttons = button if event_type != QEvent.Type.MouseButtonRelease else Qt.MouseButton.NoButton
        if event_type == QEvent.Type.MouseMove and button == Qt.MouseButton.NoButton:
            buttons = Qt.MouseButton.NoButton
        local = QPointF(float(point[0]), float(point[1]))
        ev = QMouseEvent(event_type, local, window.mapToGlobal(local), button, buttons, modifiers)
        with patch("ui.overlay.cursor_position", return_value=(int(point[0]), int(point[1]))):
            self.app.sendEvent(window, ev)

    def _send_key(
        self,
        window,
        key: Qt.Key,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        ev = QKeyEvent(QEvent.Type.KeyPress, key, modifiers)
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            self.app.sendEvent(window, ev)

    def test_defaults_validation_and_transfer_roundtrip(self):
        defaults_json = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(defaults_json["capture_qrcode_detect"], 2)
        self.assertEqual(defaults_json["capture_history_screenshots_limit"], 100)

        s = Settings()
        self.assertEqual(s.capture_qrcode_detect, int(QRCodeDetectMode.AUTO))
        self.assertEqual(s.capture_history_screenshots_limit, 100)
        s.validate()

        for invalid in (
            {"capture_qrcode_detect": -1},
            {"capture_qrcode_detect": 4},
            {"capture_qrcode_detect": True},
            {"capture_history_screenshots_limit": -1},
            {"capture_history_screenshots_limit": 100000},
            {"capture_history_screenshots_limit": False},
        ):
            with self.assertRaises(ValueError):
                replace(s, **invalid).validate()

        exported = self.root / "profile.json"
        custom = replace(
            s,
            capture_qrcode_detect=int(QRCodeDetectMode.DIRECT_CONTENT),
            capture_history_screenshots_limit=25,
        )
        export_settings(custom, exported)
        restored = import_settings(exported, s)
        self.assertEqual(restored.capture_qrcode_detect, 3)
        self.assertEqual(restored.capture_history_screenshots_limit, 25)

    def test_detect_qrcodes_in_image_maps_origin_offsets(self):
        blank = QImage(200, 200, QImage.Format.Format_ARGB32)
        blank.fill(QColor("#ffffff"))
        self.assertEqual(detect_qrcodes_in_image(blank), ())

        canvas = QImage(260, 240, QImage.Format.Format_ARGB32)
        canvas.fill(QColor("#ffffff"))
        qr_img = _render_qr_qimage("https://pixpin.cn/docs", size=150)
        painter = QPainter(canvas)
        painter.drawImage(40, 30, qr_img)
        painter.end()

        found = detect_qrcodes_in_image(canvas, origin_x=50, origin_y=70)
        self.assertEqual(len(found), 1)
        self.assertEqual(found[0].text, "https://pixpin.cn/docs")
        bx, by, bw, bh = found[0].bbox
        self.assertGreaterEqual(bx, 80)
        self.assertGreaterEqual(by, 90)
        self.assertGreater(bw, 100)
        self.assertGreater(bh, 100)

    def test_qrcode_detect_modes_zero_one_two_three_and_copy(self):
        payload = "https://pixpin.cn/qr-mode-test"
        qr_frame = self._build_screen_frame(qr_payload=payload, qr_pos=(100, 90))

        # Mode 0: Completely Disable
        s0, w0 = self._make_session(
            Settings(capture_qrcode_detect=int(QRCodeDetectMode.DISABLE)),
            frame=qr_frame,
        )
        self.assertEqual(s0.detected_qrcodes, ())
        self.assertEqual(s0.qrcode_toolbar_state(), (False, False))
        self.assertTrue(w0.toolbar.qrcode_button.isHidden())

        # Mode 1: Manually Enable (initially off, button visible; toggle detects & shows badge)
        s1, w1 = self._make_session(
            Settings(capture_qrcode_detect=int(QRCodeDetectMode.MANUAL)),
            frame=qr_frame,
        )
        self.assertFalse(s1.qrcode_layer_enabled)
        self.assertEqual(s1.detected_qrcodes, ())
        self.assertEqual(s1.qrcode_toolbar_state(), (True, False))
        self.assertFalse(w1.toolbar.qrcode_button.isHidden())
        self.assertFalse(w1.toolbar.qrcode_button.active)

        w1.toolbar.qrcode_button.click()
        self.assertTrue(s1.qrcode_layer_enabled)
        self.assertEqual(len(s1.detected_qrcodes), 1)
        self.assertTrue(w1.toolbar.qrcode_button.active)

        # Hover over QR center expands card; click copies text
        qr_center = s1.detected_qrcodes[0].center
        copied_texts: list[str] = []
        s1.qrcode_copied.connect(copied_texts.append)
        self._send_mouse(w1, QEvent.Type.MouseMove, qr_center, Qt.MouseButton.NoButton)
        self.assertEqual(s1._hovered_qrcode_index, 0)
        geos1 = w1._qrcode_overlay_geometries()
        self.assertEqual(len(geos1), 1)
        self.assertFalse(geos1[0][3].isEmpty())  # marker shown
        self.assertFalse(geos1[0][4].isEmpty())  # hovered card shown
        self._send_mouse(w1, QEvent.Type.MouseButtonPress, qr_center, Qt.MouseButton.LeftButton)
        self.assertEqual(copied_texts, [payload])
        self.assertEqual(self.app.clipboard().text(), payload)

        # Mode 2: Auto Enable (shows button & badge when QR present; hides button on blank image)
        s2_blank, w2_blank = self._make_session(Settings(capture_qrcode_detect=int(QRCodeDetectMode.AUTO)))
        self.assertEqual(s2_blank.qrcode_toolbar_state(), (False, True))
        self.assertTrue(w2_blank.toolbar.qrcode_button.isHidden())

        s2, w2 = self._make_session(
            Settings(capture_qrcode_detect=int(QRCodeDetectMode.AUTO)),
            frame=qr_frame,
        )
        self.assertTrue(s2.qrcode_layer_enabled)
        self.assertEqual(len(s2.detected_qrcodes), 1)
        self.assertFalse(w2.toolbar.qrcode_button.isHidden())
        self.assertTrue(w2.toolbar.qrcode_button.active)

        # Mode 3: Directly Show Content (card shown immediately without hover, no badge marker)
        s3, w3 = self._make_session(
            Settings(capture_qrcode_detect=int(QRCodeDetectMode.DIRECT_CONTENT)),
            frame=qr_frame,
        )
        self.assertIsNone(s3._hovered_qrcode_index)
        geos3 = w3._qrcode_overlay_geometries()
        self.assertEqual(len(geos3), 1)
        marker3, card3 = geos3[0][3], geos3[0][4]
        self.assertTrue(marker3.isEmpty())
        self.assertFalse(card3.isEmpty())
        w3.repaint()
        card_center = (round(card3.center().x()), round(card3.center().y()))
        copied_direct: list[str] = []
        s3.qrcode_copied.connect(copied_direct.append)
        self._send_mouse(w3, QEvent.Type.MouseButtonPress, card_center, Qt.MouseButton.LeftButton)
        self.assertEqual(copied_direct, [payload])

    def test_screenshot_history_store_fifo_eviction_and_trim(self):
        store = ScreenshotHistoryStore(self.root / "shot_hist")
        desktop = PixelRect(0, 0, 800, 600)

        def _solid(color: str) -> QImage:
            img = QImage(200, 150, QImage.Format.Format_ARGB32)
            img.fill(QColor(color))
            return img

        self.assertFalse(
            store.record(_solid("#ff0000"), PixelRect(0, 0, 200, 150), PixelRect(10, 10, 50, 40), desktop, limit=0)
        )
        self.assertEqual(store.count, 0)

        store.record(_solid("#ef4444"), PixelRect(0, 0, 200, 150), PixelRect(10, 10, 60, 50), desktop, limit=2)
        store.record(_solid("#22c55e"), PixelRect(0, 0, 200, 150), PixelRect(20, 20, 70, 55), desktop, limit=2)
        store.record(_solid("#3b82f6"), PixelRect(0, 0, 200, 150), PixelRect(30, 30, 80, 60), desktop, limit=2)

        self.assertEqual(store.count, 2)
        png_files = list((self.root / "shot_hist").glob("*.png"))
        self.assertEqual(len(png_files), 2)

        oldest = store.load_at(0, desktop, limit=2)
        newest = store.load_at(-1, desktop, limit=2)
        self.assertIsNotNone(oldest)
        self.assertIsNotNone(newest)
        self.assertEqual(oldest.selection, PixelRect(20, 20, 70, 55))
        self.assertEqual(oldest.frame_image.pixelColor(5, 5).name(), "#22c55e")
        self.assertEqual(newest.selection, PixelRect(30, 30, 80, 60))
        self.assertEqual(newest.frame_image.pixelColor(5, 5).name(), "#3b82f6")
        self.assertIsNone(store.load_at(0, desktop, limit=0))

        # Reload from disk & trim
        reloaded = ScreenshotHistoryStore(self.root / "shot_hist")
        self.assertEqual(reloaded.count, 2)
        reloaded.trim(1)
        self.assertEqual(reloaded.count, 1)
        self.assertEqual(len(list((self.root / "shot_hist").glob("*.png"))), 1)
        reloaded.trim(0)
        self.assertEqual(reloaded.count, 0)
        self.assertEqual(len(list((self.root / "shot_hist").glob("*.png"))), 0)

    def test_page_up_page_down_navigates_historical_screenshots_in_overlay(self):
        store = ScreenshotHistoryStore(self.root / "overlay_hist")
        live_frame = self._build_screen_frame(bg_color="#112233")
        hist_frame_1 = self._build_screen_frame(bg_color="#aa2233")
        hist_frame_2 = self._build_screen_frame(bg_color="#22aa55")
        bounds = live_frame.mapping.physical

        store.record(hist_frame_1.image, bounds, PixelRect(50, 60, 180, 120), bounds, limit=5)
        store.record(hist_frame_2.image, bounds, PixelRect(80, 90, 220, 150), bounds, limit=5)

        session, window = self._make_session(
            Settings(capture_history_screenshots_limit=5),
            frame=live_frame,
            selection=None,
            screenshot_history=store,
        )
        self.assertEqual(session.history_screenshot_cursor, 0)

        # PageUp -> most recent historical screenshot (#2)
        self._send_key(window, Qt.Key.Key_PageUp)
        self.assertEqual(session.history_screenshot_cursor, -1)
        self.assertEqual(session.selection, PixelRect(80, 90, 220, 150))
        self.assertEqual(session.frames[0].image.pixelColor(10, 10).name(), "#22aa55")

        # PageUp again -> older historical screenshot (#1)
        self._send_key(window, Qt.Key.Key_PageUp)
        self.assertEqual(session.history_screenshot_cursor, -2)
        self.assertEqual(session.selection, PixelRect(50, 60, 180, 120))
        self.assertEqual(session.frames[0].image.pixelColor(10, 10).name(), "#aa2233")

        # PageDown -> back to #2, then PageDown -> live frame
        self._send_key(window, Qt.Key.Key_PageDown)
        self.assertEqual(session.history_screenshot_cursor, -1)
        self._send_key(window, Qt.Key.Key_PageDown)
        self.assertEqual(session.history_screenshot_cursor, 0)
        self.assertEqual(session.frames[0].image.pixelColor(10, 10).name(), "#112233")

    def test_settings_dialog_exposes_qrcode_detect_and_history_screenshots_controls(self):
        dlg = SettingsDialog(Settings())
        self.dialogs.append(dlg)
        qr_combo = dlg.extra_controls["capture_qrcode_detect"]
        hist_spin = dlg.extra_controls["capture_history_screenshots_limit"]
        self.assertEqual(qr_combo.currentData(), 2)
        self.assertEqual(hist_spin.value(), 100)

        emitted: list[Settings] = []
        dlg.settings_changed.connect(emitted.append)
        qr_combo.setCurrentIndex(qr_combo.findData(3))
        hist_spin.setValue(42)
        self.assertTrue(emitted)
        self.assertEqual(emitted[-1].capture_qrcode_detect, 3)
        self.assertEqual(emitted[-1].capture_history_screenshots_limit, 42)

    def test_controller_records_and_trims_screenshot_history(self):
        from main import Controller

        with (
            patch("main.HotkeyManager.configure", return_value={}),
            patch("main.screen_mappings", return_value=[]),
            patch("main.QSystemTrayIcon.isSystemTrayAvailable", return_value=True),
            patch("main.QSystemTrayIcon.show"),
        ):
            ctrl = Controller(self.app, Settings(capture_history_screenshots_limit=3))
            try:
                frame1 = self._build_screen_frame(bg_color="#ef4444")
                frame2 = self._build_screen_frame(bg_color="#3b82f6")
                for idx, frm in enumerate((frame1, frame2), start=1):
                    ctrl._last_capture_mappings = [frm.mapping]
                    ctrl._last_capture_frames = [frm]
                    crop = frm.image.copy(20 * idx, 30, 100, 80)
                    ctrl.selection_completed(crop, PixelRect(20 * idx, 30, 100, 80), "pin")
                    for p in list(ctrl.pins):
                        p.close()
                self.assertEqual(ctrl.screenshot_history.count, 2)
                ctrl.apply_settings(replace(ctrl.settings, capture_history_screenshots_limit=1))
                self.assertEqual(ctrl.screenshot_history.count, 1)
                ctrl.apply_settings(replace(ctrl.settings, capture_history_screenshots_limit=0))
                self.assertEqual(ctrl.screenshot_history.count, 0)
            finally:
                ctrl.shutdown()


if __name__ == "__main__":
    unittest.main()
