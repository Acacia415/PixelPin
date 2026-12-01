"""Tests for Watermark tool & Watermark/autoAddWatermarkInScreenShot (#102)."""
from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QDate, QDateTime, QEvent, QPoint, QPointF, QTime, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent
from PySide6.QtWidgets import QApplication, QDialog, QMessageBox

from core.annotations import (
    GeometryAnnotation,
    WatermarkAnnotation,
    erase_items_at,
    load_mark_state,
    render_annotations_on_image,
    save_mark_state,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from core.watermark import (
    DEFAULT_WATERMARK_ANGLE,
    DEFAULT_WATERMARK_COLOR,
    DEFAULT_WATERMARK_FONT_SIZE,
    DEFAULT_WATERMARK_GAP,
    DEFAULT_WATERMARK_OPACITY,
    DEFAULT_WATERMARK_POSITION,
    WatermarkState,
    auto_watermark_outline_color,
    build_watermark_tile,
    format_watermark_text,
    load_watermark_state,
    save_watermark_state,
    watermark_single_position_origin,
)
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from ui.watermark_dialog import WatermarkInputDialog
from utils.settings import Settings


class WatermarkCoreTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(
            dir=Path(__file__).resolve().parents[1] / "work",
            prefix="wm-core-",
        )
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()

    def tearDown(self):
        self.env.stop()
        self.temp.cleanup()

    def test_defaults_clamping_persistence_and_dollar_time_formatting(self):
        st = load_watermark_state()
        self.assertEqual(st.text, "")
        self.assertEqual(st.color, DEFAULT_WATERMARK_COLOR)
        self.assertEqual(st.font_size, DEFAULT_WATERMARK_FONT_SIZE)
        self.assertEqual(st.opacity, DEFAULT_WATERMARK_OPACITY)
        self.assertEqual(st.angle, DEFAULT_WATERMARK_ANGLE)
        self.assertEqual(st.gap, DEFAULT_WATERMARK_GAP)
        self.assertEqual(st.position, DEFAULT_WATERMARK_POSITION)
        self.assertFalse(st.outline)

        saved = save_watermark_state(
            WatermarkState(
                text="Confidential $$100 $yyyy-MM-dd$",
                color="#0055ff",
                font_size=200,
                opacity=2,
                angle=-45.0,
                gap=150,
                position=99,
                outline=True,
            )
        )
        self.assertEqual(saved.font_size, 80)
        self.assertEqual(saved.opacity, 10)
        self.assertEqual(saved.angle, 315.0)
        self.assertEqual(saved.gap, 100)
        self.assertEqual(saved.position, 0)
        self.assertEqual(load_watermark_state(), saved)

        fixed_dt = QDateTime(QDate(2026, 11, 28), QTime(14, 30, 5))
        ts_ms = int(fixed_dt.toMSecsSinceEpoch())
        self.assertEqual(
            format_watermark_text("Internal $$99 $yyyy-MM-dd hh:mm:ss$", ts_ms),
            "Internal $99 2026-11-28 14:30:05",
        )
        # Unclosed dollar sign returns raw string unchanged per REA 0x1401bbaa0
        self.assertEqual(
            format_watermark_text("Price $100 unclosed", ts_ms),
            "Price $100 unclosed",
        )

    def test_tile_rendering_positions_outline_and_top_z_order(self):
        app = QApplication.instance() or QApplication([])
        _ = app
        # Auto contrast outline color
        self.assertEqual(auto_watermark_outline_color(QColor(255, 255, 255, 128)), QColor(0, 0, 0, 128))
        self.assertEqual(auto_watermark_outline_color(QColor(20, 20, 20, 128)), QColor(255, 255, 255, 128))

        tile = build_watermark_tile(text="PIXPIN", color="#ff0000", font_size=24, opacity=80, outline=True)
        self.assertIsNotNone(tile)
        self.assertGreater(tile.width(), 20)
        self.assertGreater(tile.height(), 10)

        # Verify 8-position coordinates
        from PySide6.QtCore import QRectF

        box = QRectF(10.0, 20.0, 200.0, 100.0)
        self.assertEqual(watermark_single_position_origin(box, 40, 20, 1), QPointF(170.0, 100.0))
        self.assertEqual(watermark_single_position_origin(box, 40, 20, 4), QPointF(10.0, 20.0))
        self.assertEqual(watermark_single_position_origin(box, 40, 20, 7), QPointF(90.0, 60.0))

        # Watermark renders ABOVE solid GeometryAnnotation even when placed earlier in items, and resists brush eraser
        base = QImage(240, 160, QImage.Format.Format_RGB32)
        base.fill(QColor("#ffffff"))
        sel = PixelRect(0, 0, 240, 160)
        wm = WatermarkAnnotation(
            text="TOPWM",
            color="#00ff00",
            font_size=28,
            opacity=100,
            position=4,  # TopLeft
            outline=False,
        )
        solid_bg = GeometryAnnotation(
            shape="rect",
            rect=sel,
            color="#000000",
            stroke_width=2,
            filled=True,
        )
        items = (wm, solid_bg)
        # Brush eraser does not accidentally wipe full-canvas watermark
        self.assertEqual(erase_items_at(items, (20, 20), radius=15.0), (wm,))

        rendered = render_annotations_on_image(base, sel, items)
        # Top-left region has green watermark pixels above the solid black rect, while bottom-right stays pure black
        has_green_top_left = any(
            rendered.pixelColor(x, y).green() > 80
            for y in range(2, 60)
            for x in range(2, 120)
        )
        self.assertTrue(has_green_top_left)
        self.assertEqual(rendered.pixelColor(220, 140), QColor("#000000"))


class WatermarkSettingsAndOverlayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(
            dir=Path(__file__).resolve().parents[1] / "work",
            prefix="wm-ui-",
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
        self.image = QImage(self.width, self.height, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#ffffff"))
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

    def test_settings_validation_transfer_and_dialog_template_button(self):
        defaults = Settings()
        self.assertFalse(defaults.watermark_auto_add_screenshot)
        raw_defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertFalse(raw_defaults["watermark_auto_add_screenshot"])

        for bad in (1, "true", None):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                replace(defaults, watermark_auto_add_screenshot=bad).validate()

        saved = Settings(watermark_auto_add_screenshot=True, desktop_toolbar_mode=0)
        saved.save()
        self.assertTrue(Settings.load().watermark_auto_add_screenshot)

        profile = self.root / "wm-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertTrue(imported.watermark_auto_add_screenshot)

        dialog = SettingsDialog(Settings(watermark_auto_add_screenshot=False, settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)
        chk = dialog.extra_controls["watermark_auto_add_screenshot"]
        self.assertFalse(chk.isChecked())
        chk.setChecked(True)
        self.assertTrue(emitted[-1].watermark_auto_add_screenshot)

        with (
            patch.object(WatermarkInputDialog, "exec", return_value=QDialog.DialogCode.Accepted),
            patch.object(WatermarkInputDialog, "watermark_text", return_value="机密 $yyyy$"),
        ):
            dialog.watermark_template_button.click()
        self.assertEqual(load_watermark_state().text, "机密 $yyyy$")
        self.assertIn("机密", dialog.watermark_template_button.text())

        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertFalse(dialog.candidate().watermark_auto_add_screenshot)

    def test_auto_add_watermark_on_screenshot_and_shift_j_excludes_remember_last_tool(self):
        save_watermark_state(WatermarkState(text="INTERNAL ONLY", color="#e11d48", opacity=60, position=0))
        save_mark_state(last_screenshot_tool="geometry", last_pin_tool="arrow")

        prefs = Settings(
            element_detection=0,
            watermark_auto_add_screenshot=True,
            mark_remember_last_tool_screenshot=True,
            mark_same_color_for_all=False,
        )
        with patch("ui.overlay.cursor_position", return_value=(200, 200)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image.copy(), "synthetic")],
                10_000_000,
                preferences=prefs,
            )
            session.show()
        session.timer.stop()
        self.sessions.append(session)
        win = session.windows[0]

        # Complete a selection -> auto-watermark added once & remembered geometry tool restored
        session.begin_drag((100, 100), manual=True)
        session.end_drag((320, 240))
        wm_items = [it for it in session.annotations.items if isinstance(it, WatermarkAnnotation)]
        self.assertEqual(len(wm_items), 1)
        self.assertEqual(wm_items[0].text, "INTERNAL ONLY")
        self.assertEqual(session.active_tool, "geometry")

        # Press Shift+J -> switches to Watermark mode without overwriting remembered "geometry" tool!
        self.app.sendEvent(win, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_J, Qt.KeyboardModifier.ShiftModifier))
        self.app.processEvents()
        self.assertEqual(session.active_tool, "text")
        self.assertEqual(session.annotation_style.text_mode, "watermark")
        self.assertEqual(load_mark_state()["last_screenshot_tool"], "geometry")

        # Wheel adjusts watermark font_size; clearing watermark text removes the singleton WatermarkAnnotation
        prev_sz = session.watermark_state.font_size
        self.assertTrue(session.handle_wheel((150, 150), 120))
        self.assertEqual(session.watermark_state.font_size, prev_sz + 2)

        session.set_watermark_text("")
        self.assertEqual([it for it in session.annotations.items if isinstance(it, WatermarkAnnotation)], [])

        # Re-set text and verify PinWindow Shift+J & rememberLastToolInPin exclusion
        session.set_watermark_text("PIN-WM")
        self.assertEqual(len([it for it in session.annotations.items if isinstance(it, WatermarkAnnotation)]), 1)

        pin_img = QImage(200, 140, QImage.Format.Format_RGB32)
        pin_img.fill(QColor("#ffffff"))
        pin = PinWindow(
            pin_img,
            PixelRect(50, 50, 200, 140),
            preferences=Settings(mark_remember_last_tool_pin=True, pin_default_text_selectable=False),
        )
        pin.show()
        self.pins.append(pin)
        pin.set_markup_bar_visible(True)
        self.assertEqual(pin.active_mark_tool, "arrow")

        self.app.sendEvent(pin, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_J, Qt.KeyboardModifier.ShiftModifier))
        self.app.processEvents()
        self.assertEqual(pin.active_mark_tool, "text")
        self.assertEqual(pin.mark_style.text_mode, "watermark")
        self.assertEqual(len([it for it in pin.annotations.items if isinstance(it, WatermarkAnnotation)]), 1)
        # Remembered pin tool remains "arrow" per REA 0x1401d0c20!
        self.assertEqual(load_mark_state()["last_pin_tool"], "arrow")


if __name__ == "__main__":
    unittest.main()
