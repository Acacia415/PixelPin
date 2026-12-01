"""Tests for Auto Mosaic tool & Auto Mosaic/autoProcessPrivacyMosaic (#101)."""
from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent, QPainter
from PySide6.QtWidgets import QApplication, QMessageBox

from core.annotations import (
    AutoMosaicAnnotation,
    erase_items_at,
    load_mark_state,
    render_annotations_on_image,
    save_mark_state,
)
from core.auto_mosaic import (
    DEFAULT_AUTO_MOSAIC_BLUR,
    DEFAULT_AUTO_MOSAIC_PIXELATE,
    MAX_AUTO_MOSAIC_BLUR,
    MAX_AUTO_MOSAIC_PIXELATE,
    MIN_AUTO_MOSAIC_BLUR,
    MIN_AUTO_MOSAIC_PIXELATE,
    AutoMosaicState,
    PrivacyObjectType,
    build_auto_mosaic_candidates,
    find_privacy_spans,
    hit_test_auto_mosaic_candidate,
    initial_masked_rects,
    load_auto_mosaic_state,
    paint_auto_mosaic_guides,
    save_auto_mosaic_state,
    toggle_auto_mosaic_candidate,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.ocr import OcrLine, OcrResult
from core.qrcode_detector import DetectedQRCode
from core.settings_transfer import export_settings, import_settings
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


def _make_checkerboard_image(width: int, height: int) -> QImage:
    img = QImage(width, height, QImage.Format.Format_RGB32)
    for y in range(height):
        for x in range(width):
            col = QColor("#000000") if ((x + y) % 2 == 0) else QColor("#ffffff")
            img.setPixelColor(x, y, col)
    return img


class AutoMosaicCoreTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(
            dir=Path(__file__).resolve().parents[1] / "work",
            prefix="am-core-",
        )
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()

    def tearDown(self):
        self.env.stop()
        self.temp.cleanup()

    def test_state_defaults_slider_clamping_and_persistence(self):
        st = load_auto_mosaic_state()
        self.assertEqual(st.mode, "pixelate")
        self.assertEqual(st.pixelate_strength, DEFAULT_AUTO_MOSAIC_PIXELATE)
        self.assertEqual(st.blur_strength, DEFAULT_AUTO_MOSAIC_BLUR)
        self.assertTrue(st.sync_enabled)

        clamped = save_auto_mosaic_state(
            AutoMosaicState(
                mode="invalid",
                pixelate_strength=1,
                blur_strength=99,
                sync_enabled=False,
            )
        )
        self.assertEqual(clamped.mode, "pixelate")
        self.assertEqual(clamped.pixelate_strength, MIN_AUTO_MOSAIC_PIXELATE)
        self.assertEqual(clamped.blur_strength, MAX_AUTO_MOSAIC_BLUR)
        self.assertFalse(clamped.sync_enabled)
        self.assertEqual(load_auto_mosaic_state(), clamped)

        hi_px = clamped.with_active_strength(999)
        self.assertEqual(hi_px.pixelate_strength, MAX_AUTO_MOSAIC_PIXELATE)
        blur_low = replace(hi_px, mode="blur").with_active_strength(0)
        self.assertEqual(blur_low.blur_strength, MIN_AUTO_MOSAIC_BLUR)

    def test_privacy_classification_initial_masks_and_sync_toggle(self):
        sample = (
            "联系手机 13800138000 邮箱 alice@example.com "
            "身份证 11010119900307451X IP 192.168.1.100 车牌 粤B12345"
        )
        spans = find_privacy_spans(sample)
        found_types = {t for _s, _e, t in spans}
        self.assertIn(int(PrivacyObjectType.PHONE), found_types)
        self.assertIn(int(PrivacyObjectType.EMAIL), found_types)
        self.assertIn(int(PrivacyObjectType.ID_CARD), found_types)
        self.assertIn(int(PrivacyObjectType.FINANCIAL_OR_NET), found_types)

        ocr = OcrResult(
            lines=(
                OcrLine("普通公告标题", PixelRect(10, 10, 120, 22)),
                OcrLine("电话：13800138000", PixelRect(10, 40, 160, 22)),
                OcrLine("重复词块", PixelRect(10, 70, 80, 20)),
                OcrLine("重复词块", PixelRect(10, 100, 80, 20)),
            )
        )
        qr = DetectedQRCode(text="https://example.org", bbox=(220, 30, 50, 50), center=(245, 55))
        sel = PixelRect(0, 0, 300, 160)
        cands = build_auto_mosaic_candidates(ocr, qrcodes=(qr,), selection=sel)

        # Both phone substring & QR code are privacy items; plain text lines are not
        auto_on = initial_masked_rects(cands, auto_process_privacy=True)
        auto_off = initial_masked_rects(cands, auto_process_privacy=False)
        self.assertEqual(auto_off, ())
        self.assertEqual(len(auto_on), 2)
        self.assertIn(PixelRect(220, 30, 50, 50), auto_on)
        self.assertNotIn(PixelRect(10, 10, 120, 22), auto_on)

        # Synchronous operation toggles both "重复词块" occurrences together
        idx_dup1 = hit_test_auto_mosaic_candidate(cands, (25, 78))
        self.assertIsNotNone(idx_dup1)
        synced = toggle_auto_mosaic_candidate(cands, (), idx_dup1, sync_enabled=True)
        self.assertIn(PixelRect(10, 70, 80, 20), synced)
        self.assertIn(PixelRect(10, 100, 80, 20), synced)

        # With sync_enabled=False, clicking only toggles the clicked block
        unsynced = toggle_auto_mosaic_candidate(cands, synced, idx_dup1, sync_enabled=False)
        self.assertNotIn(PixelRect(10, 70, 80, 20), unsynced)
        self.assertIn(PixelRect(10, 100, 80, 20), unsynced)

    def test_render_auto_mosaic_and_sub_rect_eraser(self):
        base = _make_checkerboard_image(120, 80)
        sel = PixelRect(0, 0, 120, 80)
        r1 = PixelRect(10, 10, 40, 24)
        r2 = PixelRect(60, 40, 40, 24)
        item = AutoMosaicAnnotation(mode="pixelate", strength=10, rects=(r1, r2))
        rendered = render_annotations_on_image(base, sel, (item,))

        # Inside r1, checkerboard high-frequency black/white averages to mid-gray; outside stays pure black/white
        inside_lum = rendered.pixelColor(20, 20).red()
        self.assertTrue(40 <= inside_lum <= 215)
        self.assertIn(rendered.pixelColor(5, 5).red(), (0, 255))

        # Eraser at r1 removes only r1 while keeping r2 intact
        after_erase = erase_items_at((item,), (20, 20), radius=6.0)
        self.assertEqual(len(after_erase), 1)
        self.assertEqual(after_erase[0].rects, (r2,))
        after_erase_all = erase_items_at(after_erase, (75, 50), radius=6.0)
        self.assertEqual(after_erase_all, ())


class AutoMosaicSettingsAndOverlayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(
            dir=Path(__file__).resolve().parents[1] / "work",
            prefix="am-ui-",
        )
        self.root = Path(self.temp.name)
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()
        geometry = self.app.primaryScreen().geometry()
        self.width = max(600, geometry.width())
        self.height = max(500, geometry.height())
        self.mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, self.width, self.height),
            PixelRect(geometry.x(), geometry.y(), self.width, self.height),
            1,
        )
        self.image = _make_checkerboard_image(self.width, self.height)
        self.sessions = []
        self.dialogs = []
        self.pins = []

    def tearDown(self):
        for pin in self.pins:
            pin.close()
        for session in self.sessions:
            if session.active:
                session.cancel()
        for dialog in self.dialogs:
            dialog.close()
            dialog.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_settings_validation_transfer_and_panel_checkbox(self):
        defaults = Settings()
        self.assertTrue(defaults.auto_process_privacy_mosaic)
        raw_defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertTrue(raw_defaults["auto_process_privacy_mosaic"])

        for bad in (0, "false", None):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                replace(defaults, auto_process_privacy_mosaic=bad).validate()

        saved = Settings(auto_process_privacy_mosaic=False, desktop_toolbar_mode=0)
        saved.save()
        self.assertFalse(Settings.load().auto_process_privacy_mosaic)

        profile = self.root / "am-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertFalse(imported.auto_process_privacy_mosaic)

        dialog = SettingsDialog(Settings(auto_process_privacy_mosaic=True, settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)
        chk = dialog.extra_controls["auto_process_privacy_mosaic"]
        self.assertTrue(chk.isChecked())
        chk.setChecked(False)
        self.assertFalse(emitted[-1].auto_process_privacy_mosaic)

        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertTrue(dialog.candidate().auto_process_privacy_mosaic)

    def _mock_ocr_result(self, _img: QImage) -> OcrResult:
        return OcrResult(
            lines=(
                OcrLine("项目周报标题", PixelRect(20, 20, 120, 24)),
                OcrLine("alice@example.com", PixelRect(20, 60, 150, 24)),
                OcrLine("姓名张三", PixelRect(20, 100, 80, 22)),
                OcrLine("姓名张三", PixelRect(120, 100, 80, 22)),
            )
        )

    def test_overlay_shift_s_auto_privacy_on_vs_off_click_toggle_and_clean_export(self):
        save_mark_state(last_screenshot_tool="geometry")
        prefs_on = Settings(
            element_detection=0,
            auto_process_privacy_mosaic=True,
            mark_remember_last_tool_screenshot=True,
        )
        with patch("ui.overlay.cursor_position", return_value=(200, 200)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image.copy(), "synthetic")],
                10_000_000,
                preferences=prefs_on,
            )
            session.auto_mosaic_ocr_detector = self._mock_ocr_result
            session.show()
        session.timer.stop()
        self.sessions.append(session)
        win = session.windows[0]

        session.begin_drag((100, 100), manual=True)
        session.end_drag((360, 260))

        # Press Shift+S -> enters Auto Mosaic & automatically masks email (20,60 -> world 120,160)
        self.app.sendEvent(win, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_S, Qt.KeyboardModifier.ShiftModifier))
        self.app.processEvents()
        self.assertTrue(session.is_auto_mosaic_active())
        self.assertEqual(load_mark_state()["last_screenshot_tool"], "geometry")
        masked = session.current_auto_mosaic_masked_rects()
        self.assertIn(PixelRect(120, 160, 150, 24), masked)
        self.assertNotIn(PixelRect(120, 120, 120, 24), masked)

        # SubBar controls reflect AutoMosaic mode & slider ranges (2..28 vs 3..50)
        sub = win.toolbar.subbar
        self.assertFalse(sub.combo_auto_mosaic_mode.isHidden())
        self.assertEqual(sub.slider_auto_mosaic_strength.minimum(), MIN_AUTO_MOSAIC_PIXELATE)
        self.assertEqual(sub.slider_auto_mosaic_strength.maximum(), MAX_AUTO_MOSAIC_PIXELATE)
        sub.combo_auto_mosaic_mode.setCurrentIndex(1)  # Blur
        self.assertEqual(sub.slider_auto_mosaic_strength.minimum(), MIN_AUTO_MOSAIC_BLUR)
        self.assertEqual(sub.slider_auto_mosaic_strength.maximum(), MAX_AUTO_MOSAIC_BLUR)

        # Clicking duplicate "姓名张三" at (140, 210) synchronously masks both blocks; undo reverts
        self.assertTrue(session.begin_annotation((140, 210), owner=win))
        masked_after_click = session.current_auto_mosaic_masked_rects()
        self.assertIn(PixelRect(120, 200, 80, 22), masked_after_click)
        self.assertIn(PixelRect(220, 200, 80, 22), masked_after_click)

        # Exported composition blurs masked email, while unmasked plain header remains crisp black/white without orange/blue guide borders
        composed = render_annotations_on_image(
            session._clean_selection_image(),
            session.selection,
            session.annotations.items,
        )
        self.assertTrue(40 <= composed.pixelColor(40, 70).red() <= 215)
        self.assertIn(composed.pixelColor(20, 20).red(), (0, 255))
        self.assertEqual(composed.pixelColor(20, 20).red(), composed.pixelColor(20, 20).blue())

        # Undo restores previous snapshot prior to clicking "姓名张三"
        self.assertTrue(session.undo_annotation())
        self.assertNotIn(PixelRect(120, 200, 80, 22), session.current_auto_mosaic_masked_rects())

        # Also verify guide painting runs cleanly with hover tooltip
        guide_canvas = QImage(400, 300, QImage.Format.Format_ARGB32)
        guide_canvas.fill(Qt.GlobalColor.transparent)
        gp = QPainter(guide_canvas)
        paint_auto_mosaic_guides(
            gp,
            session.ensure_auto_mosaic_ready(),
            session.current_auto_mosaic_masked_rects(),
            hovered_index=0,
        )
        gp.end()

        # Now test auto_process_privacy_mosaic=False: Shift+S detects candidates without auto-masking
        prefs_off = Settings(element_detection=0, auto_process_privacy_mosaic=False)
        with patch("ui.overlay.cursor_position", return_value=(200, 200)):
            session_off = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image.copy(), "synthetic")],
                10_000_000,
                preferences=prefs_off,
            )
            session_off.auto_mosaic_ocr_detector = self._mock_ocr_result
            session_off.show()
        session_off.timer.stop()
        self.sessions.append(session_off)
        session_off.begin_drag((100, 100), manual=True)
        session_off.end_drag((360, 260))
        self.assertTrue(session_off.trigger_auto_mosaic_shortcut())
        self.assertEqual(session_off.current_auto_mosaic_masked_rects(), ())
        # Manual click still masks the email candidate
        self.assertTrue(session_off.begin_annotation((150, 170), owner=session_off.windows[0]))
        self.assertIn(PixelRect(120, 160, 150, 24), session_off.current_auto_mosaic_masked_rects())

    def test_pin_window_shift_s_auto_mosaic_and_click_toggle(self):
        save_auto_mosaic_state(AutoMosaicState(mode="pixelate", pixelate_strength=12, sync_enabled=True))
        pin_img = _make_checkerboard_image(240, 160)
        pin = PinWindow(
            pin_img,
            PixelRect(50, 50, 240, 160),
            preferences=Settings(auto_process_privacy_mosaic=True, pin_default_text_selectable=False),
        )
        pin.auto_mosaic_ocr_detector = self._mock_ocr_result
        pin.show()
        self.pins.append(pin)
        pin.set_markup_bar_visible(True)

        self.app.sendEvent(pin, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_S, Qt.KeyboardModifier.ShiftModifier))
        self.app.processEvents()
        self.assertTrue(pin.is_pin_auto_mosaic_active())
        self.assertIn(PixelRect(20, 60, 150, 24), pin.current_pin_auto_mosaic_rects())

        # Left-click on email block inside PinWindow removes its mask
        content = pin.content_rect()
        click_pos = QPointF(content.x() + 50, content.y() + 70)
        press = QMouseEvent(
            QEvent.Type.MouseButtonPress,
            click_pos,
            pin.mapToGlobal(click_pos.toPoint()),
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        self.app.sendEvent(pin, press)
        self.assertEqual(pin.current_pin_auto_mosaic_rects(), ())

        # Click plain header to mask it and verify exported image
        hdr_pos = QPointF(content.x() + 40, content.y() + 30)
        press2 = QMouseEvent(
            QEvent.Type.MouseButtonPress,
            hdr_pos,
            pin.mapToGlobal(hdr_pos.toPoint()),
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        self.app.sendEvent(pin, press2)
        self.assertIn(PixelRect(20, 20, 120, 24), pin.current_pin_auto_mosaic_rects())
        exported = pin.export_image()
        self.assertTrue(40 <= exported.pixelColor(40, 30).red() <= 215)


if __name__ == "__main__":
    unittest.main()
