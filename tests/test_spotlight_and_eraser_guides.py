"""Tests for spotlight/magnifier annotation, rounded rect eraser & magnifier bit-64 control guides."""
from __future__ import annotations

import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from shiboken6 import isValid

from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent, QPainter
from PySide6.QtWidgets import QApplication

from core.annotations import (
    DEFAULT_MARK_TOOLBAR_BUTTONS,
    AnnotationStyle,
    EraserRectAnnotation,
    GeometryAnnotation,
    SpotlightAnnotation,
    load_mark_state,
    paint_eraser_rect_handles,
    render_annotations_on_image,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.magnifier import MagnifierContent, MagnifierOptions
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.theme import apply_theme
from utils.settings import Settings


class SpotlightAndEraserGuidesTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self) -> None:
        root = Path(__file__).resolve().parents[1] / "work" / "temp"
        root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=root, prefix="spotlight-eraser-")
        self.env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env_patch.start()
        self.sessions: list[CaptureSession] = []
        self.pins: list[PinWindow] = []

    def tearDown(self) -> None:
        for s in self.sessions:
            s.dispose()
        for p in self.pins:
            if isValid(p):
                p.close()
                p.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env_patch.stop()
        self.temp.cleanup()

    def _make_session(
        self,
        settings: Settings | None = None,
        *,
        fill_color: str = "#e2e8f0",
        magnifier_options: MagnifierOptions | None = None,
    ) -> tuple[CaptureSession, object]:
        geometry = self.app.primaryScreen().geometry()
        image = QImage(geometry.size(), QImage.Format.Format_ARGB32)
        image.fill(QColor(fill_color))
        mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, image.width(), image.height()),
            PixelRect(geometry.x(), geometry.y(), image.width(), image.height()),
            1.0,
        )
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(mapping, image, "synthetic")],
                10_000_000,
                preferences=settings or Settings(),
                magnifier_options=magnifier_options or MagnifierOptions(),
            )
        session.selection = PixelRect(40, 40, 320, 220)
        session.show()
        session.timer.stop()
        session.show_selection_tools()
        self.sessions.append(session)
        return session, session.windows[0]

    def _send_mouse(
        self,
        widget,
        event_type: QEvent.Type,
        point: tuple[int, int],
        button: Qt.MouseButton = Qt.MouseButton.LeftButton,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        buttons = button if event_type != QEvent.Type.MouseButtonRelease else Qt.MouseButton.NoButton
        ev = QMouseEvent(event_type, QPointF(*point), QPointF(*point), button, buttons, modifiers)
        with patch("ui.overlay.cursor_position", return_value=(int(point[0]), int(point[1]))):
            self.app.sendEvent(widget, ev)
        self.app.processEvents()

    def test_spotlight_magnifier_renders_zoom_and_erase_mark_switch(self) -> None:
        sel = PixelRect(40, 40, 200, 160)
        # Selection-sized base image: world (100, 100) maps to local (60, 60)
        base = QImage(sel.width, sel.height, QImage.Format.Format_ARGB32)
        base.fill(QColor("#102030"))
        for y in range(52, 68):
            for x in range(52, 68):
                base.setPixelColor(x, y, QColor("#22d3ee"))

        red_line = GeometryAnnotation(
            shape="rect",
            rect=PixelRect(98, 98, 4, 4),
            color="#ff0000",
            stroke_width=2,
            filled=True,
        )
        # 1) erase_mark=False: zooms red rect together with base cyan square
        mag_keep = SpotlightAnnotation(
            rect=PixelRect(80, 80, 40, 40),
            mode="magnifier",
            shape="rect",
            color="#3388ff",
            stroke_width=2,
            magnification=2.0,
            show_shadow=False,
            erase_mark=False,
        )
        out_keep = render_annotations_on_image(base, sel, [red_line, mag_keep])
        center_keep = out_keep.pixelColor(60, 60)
        self.assertGreater(center_keep.red(), 200)
        self.assertLess(center_keep.blue(), 40)

        # 2) erase_mark=True: ignores red rect inside magnifier, magnifying only clean cyan base
        mag_erase = SpotlightAnnotation(
            rect=PixelRect(80, 80, 40, 40),
            mode="magnifier",
            shape="rect",
            color="#3388ff",
            stroke_width=2,
            magnification=2.0,
            show_shadow=False,
            erase_mark=True,
        )
        out_erase = render_annotations_on_image(base, sel, [red_line, mag_erase])
        center_erase = out_erase.pixelColor(60, 60)
        self.assertGreater(center_erase.blue(), 200)
        self.assertLess(center_erase.red(), 80)

    def test_spotlight_mode_dims_surroundings_corner_handles_and_toolbar_wiring(self) -> None:
        sel = PixelRect(40, 40, 240, 180)
        base = QImage(sel.width, sel.height, QImage.Format.Format_ARGB32)
        base.fill(QColor("#ffffff"))
        spot = SpotlightAnnotation(
            rect=PixelRect(100, 80, 80, 80),
            mode="spotlight",
            shape="ellipse",
            color="#f59e0b",
            stroke_width=2,
            magnification=1.0,
            show_shadow=True,
            erase_mark=False,
        )
        out = render_annotations_on_image(base, sel, [spot])
        outside_px = out.pixelColor(10, 10)
        inside_px = out.pixelColor(100, 80)
        self.assertLess(outside_px.red(), 150)
        self.assertGreater(inside_px.red(), 245)

        # Verify toolbar slot & Shift+0 shortcut + subbar controls + rectangular corner handle drag
        session, window = self._make_session(
            Settings(geometry_control_point_display=1, quick_set_mark_rect=1),
            fill_color="#ffffff",
        )
        self.assertIn("spotlight", DEFAULT_MARK_TOOLBAR_BUTTONS)
        self.assertIn("spotlight", window.toolbar.tool_buttons)
        self.assertTrue(session.trigger_tool_shortcut(0))
        self.assertEqual(session.active_tool, "spotlight")
        window.toolbar.subbar.btn_spotlight_dim.click()
        window.toolbar.subbar.btn_spotlight_rect.click()
        window.toolbar.subbar.btn_spotlight_erase_mark.click()
        idx_3x = window.toolbar.subbar.combo_spotlight_mag.findData(3.0)
        window.toolbar.subbar.combo_spotlight_mag.setCurrentIndex(idx_3x)
        self.assertEqual(session.annotation_style.spotlight_mode, "spotlight")
        self.assertEqual(session.annotation_style.spotlight_shape, "rect")
        self.assertTrue(session.annotation_style.spotlight_erase_mark)
        self.assertAlmostEqual(session.annotation_style.spotlight_magnification, 3.0)

        self._send_mouse(window, QEvent.Type.MouseButtonPress, (80, 80))
        self._send_mouse(window, QEvent.Type.MouseMove, (180, 180))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (180, 180))
        self.assertEqual(len(session.annotations.items), 1)
        self.assertIsInstance(session.annotations.items[0], SpotlightAnnotation)
        self.assertEqual(session._focused_geometry_index, 0)

        # Drag inner corner handle (80+16, 80+16)=(96, 96) to (104, 104) -> corner_radius becomes 24.0
        self.assertTrue(session.hit_focused_corner_control_point((96, 96)))
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (96, 96))
        self._send_mouse(window, QEvent.Type.MouseMove, (104, 104))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (104, 104))
        self.assertAlmostEqual(session.annotations.items[0].corner_radius, 24.0)
        self.assertAlmostEqual(session.annotation_style.spotlight_round_radius, 24.0)

        # Right-click quick mark also works for spotlight
        session._quick_mark_hover_rect = PixelRect(200, 90, 80, 60)
        self.assertTrue(session.quick_mark_at((220, 110)))
        self.assertEqual(len(session.annotations.items), 2)
        self.assertIsInstance(session.annotations.items[1], SpotlightAnnotation)

        # Verify PinWindow spotlight annotation flow too
        pin = PinWindow(base.copy(), preferences=Settings(pin_confirmation_flags=0, pin_default_text_selectable=False))
        pin.show()
        self.app.processEvents()
        self.pins.append(pin)
        pin.set_markup_bar_visible(True)
        pin.set_active_mark_tool("spotlight")
        pin.set_mark_style(AnnotationStyle(spotlight_mode="spotlight", spotlight_shape="ellipse"))
        self._send_mouse(pin, QEvent.Type.MouseButtonPress, (80, 80))
        self._send_mouse(pin, QEvent.Type.MouseMove, (150, 140))
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, (150, 140))
        self.assertEqual(len(pin.annotations.items), 1)
        self.assertIsInstance(pin.annotations.items[0], SpotlightAnnotation)

    def test_rounded_rect_eraser_preserves_corners_persists_and_esc_rolls_back(self) -> None:
        sel = PixelRect(40, 40, 200, 160)
        base = QImage(sel.width, sel.height, QImage.Format.Format_ARGB32)
        base.fill(QColor("#ffffff"))
        bg_rect = GeometryAnnotation(
            shape="rect",
            rect=PixelRect(80, 80, 80, 80),
            color="#ef4444",
            stroke_width=2,
            filled=True,
        )
        er_rounded = EraserRectAnnotation(rect=PixelRect(80, 80, 80, 80), corner_radius=24.0)
        out = render_annotations_on_image(base, sel, [bg_rect, er_rounded])
        center_px = out.pixelColor(80, 80)
        self.assertEqual((center_px.red(), center_px.green(), center_px.blue()), (255, 255, 255))
        corner_px = out.pixelColor(40, 40)
        self.assertGreater(corner_px.red(), 200)
        self.assertLess(corner_px.blue(), 80)

        dummy = QImage(240, 240, QImage.Format.Format_ARGB32)
        painter = QPainter(dummy)
        try:
            self.assertEqual(
                paint_eraser_rect_handles(painter, er_rounded, re_editing_enabled=True, visible=True),
                4,
            )
            self.assertEqual(
                paint_eraser_rect_handles(
                    painter,
                    er_rounded,
                    re_editing_enabled=True,
                    visible=True,
                    include_corner_handles=True,
                ),
                8,
            )
        finally:
            painter.end()

        # Interactive corner handle drag on EraserRectAnnotation: Esc cancels without writing disk; Release persists
        prefs = Settings(eraser_re_editing=True, mark_secondary_editing=1)
        session, window = self._make_session(prefs, fill_color="#ffffff")
        session.set_active_tool("eraser")
        session.set_annotation_style(AnnotationStyle(eraser_mode="rect"))
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (80, 80))
        self._send_mouse(window, QEvent.Type.MouseMove, (180, 180))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (180, 180))
        self.assertEqual(len(session.annotations.items), 1)
        hit = session.hit_eraser_re_edit((92, 92))
        self.assertEqual(hit, (0, "corner"))

        # Drag corner then press Escape -> must NOT persist or alter committed corner_radius
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (92, 92))
        self._send_mouse(window, QEvent.Type.MouseMove, (110, 110))
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.assertAlmostEqual(session.annotations.items[0].corner_radius, 0.0)
        self.assertAlmostEqual(float(load_mark_state()["eraser_rect_round_radius"]), 0.0)

        # Drag corner and release -> commits & persists to mark_state.json
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (92, 92))
        self._send_mouse(window, QEvent.Type.MouseMove, (105, 105))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (105, 105))
        updated_er = session.annotations.items[0]
        self.assertIsInstance(updated_er, EraserRectAnnotation)
        self.assertAlmostEqual(updated_er.corner_radius, 25.0)
        self.assertAlmostEqual(float(load_mark_state()["eraser_rect_round_radius"]), 25.0)

    def test_magnifier_bit64_renders_secondary_corner_handles(self) -> None:
        opts = MagnifierOptions(
            content=int(MagnifierContent.ANNOTATIONS | MagnifierContent.ANNOTATION_GUIDES),
            power=11,
            show_shortcut_tips=False,
        )
        session, window = self._make_session(
            Settings(geometry_control_point_display=1, eraser_re_editing=True),
            magnifier_options=opts,
        )
        session.annotations.add(
            GeometryAnnotation(
                shape="rect",
                rect=PixelRect(80, 80, 120, 100),
                color="#ef4444",
                stroke_width=2,
                filled=False,
            )
        )
        session._focused_geometry_index = 0
        session.cursor = (96, 96)
        session.refresh_magnifiers()
        with_guide = window.magnifier.sample_color()

        session.magnifier_options = MagnifierOptions(
            content=int(MagnifierContent.ANNOTATIONS),
            power=11,
            show_shortcut_tips=False,
        )
        session.refresh_magnifiers()
        without_guide = window.magnifier.sample_color()

        self.assertNotEqual(with_guide, without_guide)
        self.assertEqual(without_guide, QColor("#e2e8f0"))


if __name__ == "__main__":
    unittest.main()
