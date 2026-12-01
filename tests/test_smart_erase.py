"""Offline tests for Phase 6 local Smart Erase (`Smart Erase` / `PixInpaint`) across rect, ellipse, brush & auto-mosaic."""
from __future__ import annotations

import os

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from dataclasses import replace
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import numpy as np
from shiboken6 import isValid
from PySide6.QtCore import QEvent, Qt
from PySide6.QtGui import QColor, QImage, QLinearGradient, QPainter, QPen
from PySide6.QtWidgets import QApplication, QWidget

from core.annotations import (
    AnnotationStyle,
    AutoMosaicAnnotation,
    MosaicAnnotation,
    load_mark_state,
    render_annotations_on_image,
    save_mark_state,
)
from core.auto_mosaic import AutoMosaicState, load_auto_mosaic_state, save_auto_mosaic_state
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.smart_erase import SmartEraseCache, qimage_to_rgba_array
from ui.capture_toolbar import CaptureToolbar
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.theme import apply_theme
from utils.settings import Settings


class SmartEraseTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        root = Path(__file__).resolve().parents[1] / "work"
        self.temp = tempfile.TemporaryDirectory(dir=root, prefix="smart-erase-test-")
        self.env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env_patch.start()
        self.widgets: list = []
        self.sessions: list[CaptureSession] = []

    def tearDown(self):
        for s in self.sessions:
            if s.active:
                s.cancel()
        for w in self.widgets:
            if isValid(w):
                w.close()
                w.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env_patch.stop()
        self.temp.cleanup()

    def test_flat_background_rect_ellipse_and_brush_smart_erase_removes_strokes_cleanly(self):
        bg_color = QColor(248, 250, 252)
        clean_bg = QImage(240, 140, QImage.Format.Format_ARGB32)
        clean_bg.fill(bg_color)

        dirty = clean_bg.copy()
        painter = QPainter(dirty)
        painter.setPen(QPen(QColor(17, 24, 39), 5))
        painter.drawLine(70, 50, 160, 80)
        painter.drawLine(70, 80, 160, 50)
        # Keep an untouched reference mark outside the erase region
        painter.fillRect(10, 10, 16, 16, QColor(220, 38, 38))
        painter.end()

        sel = PixelRect(0, 0, 240, 140)
        clean_arr = qimage_to_rgba_array(clean_bg)[:, :, :3].astype(np.int16)

        # 1) Rectangular Smart Erase
        rect_item = MosaicAnnotation(
            mode="smart_erase",
            shape="rect",
            rect=PixelRect(60, 40, 110, 50),
        )
        out_rect = render_annotations_on_image(dirty, sel, (rect_item,))
        out_arr = qimage_to_rgba_array(out_rect)[:, :, :3].astype(np.int16)
        roi_diff = np.abs(out_arr[42:88, 62:168] - clean_arr[42:88, 62:168])
        self.assertLessEqual(int(roi_diff.max()), 3)
        # Reference red square outside erase box remains untouched
        self.assertEqual(out_rect.pixelColor(15, 15).red(), 220)

        # 2) Elliptical Smart Erase
        ellipse_item = MosaicAnnotation(
            mode="smart_erase",
            shape="ellipse",
            rect=PixelRect(50, 30, 130, 70),
        )
        out_ell = render_annotations_on_image(dirty, sel, (ellipse_item,))
        center_px = out_ell.pixelColor(115, 65)
        self.assertLessEqual(abs(center_px.red() - bg_color.red()), 3)

        # 3) Brush stroke Smart Erase along a line
        brush_img = clean_bg.copy()
        bp = QPainter(brush_img)
        bp.setPen(QPen(QColor(0, 0, 0), 4))
        bp.drawLine(60, 70, 180, 70)
        bp.end()
        brush_item = MosaicAnnotation(
            mode="smart_erase",
            shape="brush",
            points=((56, 70), (120, 70), (184, 70)),
            brush_width=20,
        )
        out_brush = render_annotations_on_image(brush_img, sel, (brush_item,))
        mid_px = out_brush.pixelColor(120, 70)
        self.assertLessEqual(abs(mid_px.red() - bg_color.red()), 3)

    def test_smooth_gradient_and_textured_backgrounds_inpaint_seamlessly(self):
        # 1) Smooth gradient background (triggers Navier-Stokes PDE branch)
        grad_clean = QImage(220, 120, QImage.Format.Format_ARGB32)
        gp = QPainter(grad_clean)
        grad = QLinearGradient(0, 0, 220, 120)
        grad.setColorAt(0.0, QColor(219, 234, 254))
        grad.setColorAt(1.0, QColor(147, 197, 253))
        gp.fillRect(0, 0, 220, 120, grad)
        gp.end()

        grad_dirty = grad_clean.copy()
        dp = QPainter(grad_dirty)
        dp.fillRect(95, 48, 30, 18, QColor(15, 23, 42))
        dp.end()

        sel = PixelRect(0, 0, 220, 120)
        repaired_grad = render_annotations_on_image(
            grad_dirty,
            sel,
            (MosaicAnnotation(mode="smart_erase", shape="rect", rect=PixelRect(90, 44, 40, 26)),),
        )
        clean_rgb = qimage_to_rgba_array(grad_clean)[48:66, 95:125, :3].astype(np.float32)
        dirty_rgb = qimage_to_rgba_array(grad_dirty)[48:66, 95:125, :3].astype(np.float32)
        rep_rgb = qimage_to_rgba_array(repaired_grad)[48:66, 95:125, :3].astype(np.float32)
        err_before = float(np.mean(np.abs(dirty_rgb - clean_rgb)))
        err_after = float(np.mean(np.abs(rep_rgb - clean_rgb)))
        self.assertGreater(err_before, 120.0)
        self.assertLess(err_after, 12.0)

        # 2) High-variance textured background (triggers Telea fast-marching branch) & LRU cache hit
        ys, xs = np.mgrid[0:120, 0:220]
        tex = np.zeros((120, 220, 4), dtype=np.uint8)
        tex[:, :, 0] = ((xs * 5 + ys * 3) % 180 + 50).astype(np.uint8)
        tex[:, :, 1] = ((xs * 2 + ys * 7) % 160 + 60).astype(np.uint8)
        tex[:, :, 2] = 180
        tex[:, :, 3] = 255
        tex_img = QImage(tex.data, 220, 120, 220 * 4, QImage.Format.Format_RGBA8888).copy()
        tp = QPainter(tex_img)
        tp.fillRect(100, 50, 20, 14, QColor(0, 0, 0))
        tp.end()

        cache = SmartEraseCache(max_entries=4)
        p1 = cache.resolve_mosaic_patch(
            tex_img, sel, shape="rect", rect=PixelRect(98, 48, 24, 18), points=(), brush_width=10
        )
        p2 = cache.resolve_mosaic_patch(
            tex_img, sel, shape="rect", rect=PixelRect(98, 48, 24, 18), points=(), brush_width=10
        )
        self.assertIsNotNone(p1)
        self.assertIs(p1, p2)

    def test_auto_mosaic_smart_erase_persistence_toolbar_and_pin_session_end_to_end(self):
        # 1) State normalization & D-drive persistence
        saved_am = save_auto_mosaic_state(AutoMosaicState(mode="smart_erase", sync_enabled=False))
        self.assertEqual(saved_am.mode, "smart_erase")
        loaded_am = load_auto_mosaic_state()
        self.assertEqual(loaded_am.mode, "smart_erase")
        self.assertFalse(loaded_am.sync_enabled)

        style = AnnotationStyle(mosaic_mode="smart_erase").normalized()
        self.assertEqual(style.mosaic_mode, "smart_erase")
        save_mark_state(
            shared_color="#ef4444",
            tool_colors={},
            last_screenshot_tool="mosaic",
            last_pin_tool="mosaic",
            subtool_selections={"mosaic_mode": "smart_erase", "mosaic_draw_mode": "rect"},
        )
        self.assertEqual(load_mark_state()["subtool_selections"]["mosaic_mode"], "smart_erase")

        # 2) CaptureToolbar SubBar button & AutoMosaicModeComboBox visibility rules
        host = QWidget()
        self.widgets.append(host)
        tb = CaptureToolbar(host)
        self.widgets.append(tb)
        tb.show()
        tb.sync_annotation_state("mosaic", AnnotationStyle(mosaic_draw_mode="rect", mosaic_mode="pixelate"), False)
        self.assertFalse(tb.subbar.btn_smart_erase.isHidden())
        emitted_styles: list[AnnotationStyle] = []
        tb.style_changed.connect(emitted_styles.append)
        tb.subbar.btn_smart_erase.click()
        self.assertEqual(emitted_styles[-1].mosaic_mode, "smart_erase")

        # Auto-mosaic mode: selecting "smart_erase" hides strength slider; "blur" shows it
        tb.sync_auto_mosaic_state(AutoMosaicState(mode="smart_erase"))
        tb.sync_annotation_state("mosaic", AnnotationStyle(mosaic_draw_mode="auto"), False)
        self.assertEqual(tb.subbar.combo_auto_mosaic_mode.count(), 3)
        self.assertTrue(tb.subbar.slider_auto_mosaic_strength.isHidden())
        tb.sync_auto_mosaic_state(AutoMosaicState(mode="blur"))
        tb.sync_annotation_state("mosaic", AnnotationStyle(mosaic_draw_mode="auto"), False)
        self.assertFalse(tb.subbar.slider_auto_mosaic_strength.isHidden())

        # 3) CaptureSession drag & PinWindow export with AutoMosaicAnnotation(mode="smart_erase")
        geo = self.app.primaryScreen().geometry()
        canvas_img = QImage(geo.size(), QImage.Format.Format_ARGB32)
        canvas_img.fill(QColor(255, 255, 255))
        cp = QPainter(canvas_img)
        cp.fillRect(80, 70, 50, 20, QColor(0, 0, 0))
        cp.end()
        mapping = ScreenMapping(
            self.app.primaryScreen().name(),
            PixelRect(0, 0, canvas_img.width(), canvas_img.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        with patch("ui.overlay.cursor_position", return_value=(100, 100)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(mapping, canvas_img, "synthetic")],
                10_000_000,
                preferences=Settings(),
            )
        self.sessions.append(session)
        session.selection = PixelRect(40, 40, 200, 120)
        session.show()
        session.timer.stop()
        session.set_active_tool("mosaic")
        session.set_annotation_style(replace(session.annotation_style, mosaic_draw_mode="rect", mosaic_mode="smart_erase"))
        session.begin_annotation((72, 64))
        session.update_annotation((138, 96))
        session.end_annotation((138, 96))
        self.assertEqual(len(session.annotations.items), 1)
        self.assertEqual(session.annotations.items[0].mode, "smart_erase")

        # PinWindow with AutoMosaicAnnotation(mode="smart_erase") exports clean white background
        pin_src = canvas_img.copy(40, 40, 200, 120)  # black box is now at (40, 30, 50, 20) inside pin_src
        pin = PinWindow(pin_src, preferences=Settings(pin_export_original=False))
        self.widgets.append(pin)
        pin.annotations.add(
            AutoMosaicAnnotation(mode="smart_erase", rects=(PixelRect(38, 28, 54, 24),))
        )
        exported = pin.export_image()
        self.assertGreaterEqual(exported.pixelColor(60, 40).red(), 252)


if __name__ == "__main__":
    unittest.main()
