"""Tests for Pin/enableWheelZoomInRoiMode (#62) and Pin/thumbnailZoomMode (#64)."""

from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPoint, QPointF, QRectF, QSize, Qt
from PySide6.QtGui import QColor, QImage, QWheelEvent
from PySide6.QtWidgets import QApplication

from core.pin_geometry import (
    THUMBNAIL_ZOOM_MODE_CHOICES,
    PinScaleMode,
    ThumbnailZoomMode,
    scale_thumbnail_geometry,
)
from core.settings_transfer import export_settings, import_settings
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class ThumbnailZoomGeometryPureTests(unittest.TestCase):
    def test_enum_choices_and_both_modes_invariants(self):
        self.assertEqual(
            THUMBNAIL_ZOOM_MODE_CHOICES,
            (
                ("同时缩放缩略图和内容", 0),
                ("仅缩放内容", 1),
            ),
        )

        # Mode 0: Scale thumbnail and content — crop stays constant, window size scales around anchor
        crop0 = QRectF(50.0, 40.0, 60.0, 60.0)
        size0 = QSize(60, 60)
        pos0 = QPoint(100, 120)
        margin = 14
        anchor_br = QPointF(margin + 60.0, margin + 60.0)
        old_global_br = QPointF(pos0) + anchor_br

        z, new_crop, new_size, new_pos = scale_thumbnail_geometry(
            mode=ThumbnailZoomMode.SCALE_THUMBNAIL_AND_CONTENT,
            target_zoom=2.0,
            zoom_bounds=(0.05, 8.0),
            image_size=QSize(300, 200),
            dpr=1.0,
            current_crop=crop0,
            current_thumb_size=size0,
            current_window_pos=pos0,
            anchor_local=anchor_br,
            margin=margin,
        )
        self.assertAlmostEqual(z, 2.0)
        self.assertEqual(new_crop, crop0)
        self.assertEqual(new_size, QSize(120, 120))
        new_global_br = QPointF(new_pos) + QPointF(margin + 120.0, margin + 120.0)
        self.assertEqual(new_global_br.toPoint(), old_global_br.toPoint())

        # Mode 1: Scale content only — thumb size & window pos stay constant, source pixel under anchor stays fixed
        anchor_mouse = QPointF(margin + 15.0, margin + 45.0)  # rx=0.25, ry=0.75
        expected_src_x = crop0.x() + 0.25 * crop0.width()
        expected_src_y = crop0.y() + 0.75 * crop0.height()

        z1, crop1, size1, pos1 = scale_thumbnail_geometry(
            mode=ThumbnailZoomMode.SCALE_CONTENT_ONLY,
            target_zoom=2.0,
            zoom_bounds=(0.05, 8.0),
            image_size=QSize(300, 200),
            dpr=1.0,
            current_crop=crop0,
            current_thumb_size=size0,
            current_window_pos=pos0,
            anchor_local=anchor_mouse,
            margin=margin,
        )
        self.assertAlmostEqual(z1, 2.0)
        self.assertEqual(size1, size0)
        self.assertEqual(pos1, pos0)
        self.assertAlmostEqual(crop1.width(), 30.0)
        self.assertAlmostEqual(crop1.height(), 30.0)
        self.assertAlmostEqual(crop1.x() + 0.25 * crop1.width(), expected_src_x)
        self.assertAlmostEqual(crop1.y() + 0.75 * crop1.height(), expected_src_y)

        # Mode 1 clamps minimum zoom so crop never exceeds image dimensions (60 / 120 = 0.5)
        z_min, crop_min, _, _ = scale_thumbnail_geometry(
            mode=ThumbnailZoomMode.SCALE_CONTENT_ONLY,
            target_zoom=0.1,
            zoom_bounds=(0.05, 8.0),
            image_size=QSize(200, 120),
            dpr=1.0,
            current_crop=crop0,
            current_thumb_size=size0,
            current_window_pos=pos0,
            anchor_local=None,
            margin=margin,
        )
        self.assertAlmostEqual(z_min, 0.5)
        self.assertGreaterEqual(crop_min.left(), 0.0)
        self.assertGreaterEqual(crop_min.top(), 0.0)
        self.assertLessEqual(crop_min.right(), 200.0)
        self.assertLessEqual(crop_min.bottom(), 120.0)


class ThumbnailZoomSettingsAndRuntimeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-thumb-zoom-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self.env.start()
        self.widgets = []

    def tearDown(self):
        for w in self.widgets:
            w.close()
            w.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    @staticmethod
    def _make_image(width: int = 240, height: int = 180) -> QImage:
        img = QImage(width, height, QImage.Format.Format_ARGB32)
        img.fill(QColor("#2c5e8a"))
        return img

    def _send_wheel(
        self,
        pin: PinWindow,
        local_pos: QPointF,
        steps: int = 1,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        global_pos = QPointF(pin.mapToGlobal(local_pos.toPoint()))
        ev = QWheelEvent(
            local_pos,
            global_pos,
            QPoint(0, 0),
            QPoint(0, steps * 120),
            Qt.MouseButton.NoButton,
            modifiers,
            Qt.ScrollPhase.NoScrollPhase,
            False,
        )
        self.app.sendEvent(pin, ev)

    def test_defaults_validation_transfer_and_settings_panel_controls(self):
        defaults = Settings()
        self.assertTrue(defaults.pin_wheel_zoom_in_thumbnail)
        self.assertEqual(defaults.pin_thumbnail_zoom_mode, 0)

        raw = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(
                encoding="utf-8"
            )
        )
        self.assertIs(raw["pin_wheel_zoom_in_thumbnail"], True)
        self.assertEqual(raw["pin_thumbnail_zoom_mode"], 0)

        for bad_bool in (0, 1, "true", None):
            with self.assertRaises(ValueError):
                replace(defaults, pin_wheel_zoom_in_thumbnail=bad_bool).validate()
        for bad_mode in (-1, 2, True, "0"):
            with self.assertRaises(ValueError):
                replace(defaults, pin_thumbnail_zoom_mode=bad_mode).validate()

        out = self.root / "thumb_zoom.json"
        export_settings(
            replace(
                defaults,
                pin_wheel_zoom_in_thumbnail=False,
                pin_thumbnail_zoom_mode=int(ThumbnailZoomMode.SCALE_CONTENT_ONLY),
            ),
            out,
        )
        loaded = import_settings(out, defaults)
        self.assertFalse(loaded.pin_wheel_zoom_in_thumbnail)
        self.assertEqual(loaded.pin_thumbnail_zoom_mode, 1)

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.widgets.append(dialog)
        wheel_chk = dialog.extra_controls["pin_wheel_zoom_in_thumbnail"]
        mode_combo = dialog.extra_controls["pin_thumbnail_zoom_mode"]
        self.assertTrue(wheel_chk.isChecked())
        self.assertEqual(mode_combo.currentData(), 0)
        self.assertFalse(wheel_chk.font().bold())
        self.assertFalse(mode_combo._settings_label.font().bold())

        wheel_chk.setChecked(False)
        mode_combo.setCurrentIndex(mode_combo.findData(1))
        self.app.processEvents()
        cand = dialog.candidate()
        self.assertFalse(cand.pin_wheel_zoom_in_thumbnail)
        self.assertEqual(cand.pin_thumbnail_zoom_mode, 1)
        self.assertTrue(wheel_chk.font().bold())
        self.assertTrue(mode_combo._settings_label.font().bold())

    def test_wheel_zoom_gate_and_both_thumbnail_zoom_modes_on_pin_window(self):
        cfg = Settings(
            pin_wheel_zoom_in_thumbnail=False,
            pin_thumbnail_zoom_mode=int(ThumbnailZoomMode.SCALE_THUMBNAIL_AND_CONTENT),
            pin_wheel_scale_mode=int(PinScaleMode.BASE_ON_TOP_LEFT),
            pin_wheel_step=20,
            pin_wheel_opacity_step=10,
            pin_confirmation_flags=0,
        )
        pin = PinWindow(self._make_image(), preferences=cfg)
        self.widgets.append(pin)
        pin.move(100, 100)
        pin.show()
        self.app.processEvents()

        # Normal mode still zooms even when pin_wheel_zoom_in_thumbnail is False
        self._send_wheel(pin, QPointF(30, 30), steps=1)
        self.assertAlmostEqual(pin.zoom, 1.2)
        pin.set_zoom(1.0)

        # Enter thumbnail mode (60x60)
        pin.set_thumbnail_mode(True)
        self.assertTrue(pin.thumbnail_mode)
        self.assertEqual(pin._thumb_size, QSize(60, 60))
        initial_crop = QRectF(pin._thumb_source_rect)

        # Wheel zoom is gated in thumbnail mode when pin_wheel_zoom_in_thumbnail == False
        self._send_wheel(pin, QPointF(30, 30), steps=2)
        self.assertAlmostEqual(pin.zoom, 1.0)
        self.assertEqual(pin._thumb_size, QSize(60, 60))

        # Ctrl+wheel opacity still works when thumbnail wheel zoom is disabled
        self._send_wheel(pin, QPointF(30, 30), steps=-2, modifiers=Qt.KeyboardModifier.ControlModifier)
        self.assertAlmostEqual(pin.opacity, 0.8)

        # Enable wheel zoom in thumbnail mode (Mode 0: scale thumbnail & content)
        cfg_mode0 = replace(cfg, pin_wheel_zoom_in_thumbnail=True)
        pin.set_preferences(cfg_mode0)
        top_left_before = QPoint(pin.pos())
        self._send_wheel(pin, QPointF(30, 30), steps=2)  # +0.4 -> zoom 1.4
        self.assertAlmostEqual(pin.zoom, 1.4)
        self.assertEqual(pin._thumb_source_rect, initial_crop)
        self.assertEqual(pin._thumb_size, QSize(84, 84))
        self.assertEqual(pin.pos(), top_left_before)

        # Switch to Mode 1 (Scale content only): window size stays 84x84, source crop shrinks
        cfg_mode1 = replace(
            cfg_mode0,
            pin_thumbnail_zoom_mode=int(ThumbnailZoomMode.SCALE_CONTENT_ONLY),
            pin_wheel_scale_mode=int(PinScaleMode.BASE_ON_CENTER),
        )
        pin.set_preferences(cfg_mode1)
        size_before = QSize(pin._thumb_size)
        pos_before = QPoint(pin.pos())
        self._send_wheel(pin, QPointF(40, 40), steps=3)  # +0.6 -> zoom 2.0
        self.assertAlmostEqual(pin.zoom, 2.0)
        self.assertEqual(pin._thumb_size, size_before)
        self.assertEqual(pin.pos(), pos_before)
        self.assertAlmostEqual(pin._thumb_source_rect.width(), 42.0)
        self.assertAlmostEqual(pin._thumb_source_rect.height(), 42.0)


if __name__ == "__main__":
    unittest.main()
