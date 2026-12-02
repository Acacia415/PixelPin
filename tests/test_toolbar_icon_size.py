"""Tests for Appearance/ToolBarIconSize (ledger item #154)."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPoint, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QMouseEvent, QPainter, QRegion
from PySide6.QtWidgets import QApplication, QWidget

from core.annotations import AnnotationStyle
from core.capture import ScreenFrame
from core.fixed_toolbar_layout import fixed_toolbar_layout
from core.geometry import PixelRect, ScreenMapping
from ui.capture_toolbar import CaptureToolbar
from ui.desktop_tools import DesktopBall
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import VALID_TOOLBAR_ICON_SIZES, apply_theme, toolbar_icon_scale
from utils.settings import Settings


class ToolbarIconSizeSettingsTests(unittest.TestCase):
    def test_defaults_and_scale_mapping(self):
        defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(defaults["toolbar_icon_size"], 1)
        self.assertEqual(Settings().toolbar_icon_size, 1)
        self.assertEqual(VALID_TOOLBAR_ICON_SIZES, (0, 1, 2))
        self.assertAlmostEqual(toolbar_icon_scale(0), 0.8)
        self.assertAlmostEqual(toolbar_icon_scale(1), 1.0)
        self.assertAlmostEqual(toolbar_icon_scale(2), 1.2)
        self.assertAlmostEqual(toolbar_icon_scale(True), 1.0)
        self.assertAlmostEqual(toolbar_icon_scale(99), 1.0)

    def test_validation_accepts_only_three_levels(self):
        for level in (0, 1, 2):
            s = Settings(toolbar_icon_size=level)
            s.validate()
        for invalid in (-1, 3, True, False, "1", 1.0):
            with self.subTest(invalid=invalid):
                with self.assertRaises(ValueError):
                    Settings(toolbar_icon_size=invalid).validate()


class ToolbarIconSizeUiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="toolbar-icon-size-")
        self.root = Path(self.temp.name).resolve()
        self.env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self.env_patch.start()
        apply_theme(self.app)
        geometry = self.app.primaryScreen().geometry()
        self.image = QImage(geometry.size(), QImage.Format.Format_RGB32)
        self.image.fill(QColor("#223344"))
        self.mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, self.image.width(), self.image.height()),
            PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height()),
            1,
        )
        self.sessions: list[CaptureSession] = []

    def tearDown(self):
        apply_theme(self.app)
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env_patch.stop()
        self.temp.cleanup()

    def _mouse(self, widget: QWidget, kind: QEvent.Type, point: QPointF) -> None:
        pressed = kind == QEvent.Type.MouseButtonPress
        event = QMouseEvent(
            kind,
            point,
            QPointF(widget.mapToGlobal(point.toPoint())),
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.LeftButton if pressed else Qt.MouseButton.NoButton,
            Qt.KeyboardModifier.NoModifier,
        )
        self.app.sendEvent(widget, event)

    def test_apply_theme_stores_icon_size_properties(self):
        apply_theme(self.app, toolbar_icon_size=0)
        self.assertEqual(self.app.property("toolbarIconSizeLevel"), 0)
        self.assertAlmostEqual(float(self.app.property("toolbarIconSizeScale")), 0.8)

        apply_theme(self.app, toolbar_icon_size=2)
        self.assertEqual(self.app.property("toolbarIconSizeLevel"), 2)
        self.assertAlmostEqual(float(self.app.property("toolbarIconSizeScale")), 1.2)

    def test_capture_toolbar_scales_across_small_medium_large_and_renders_cleanly(self):
        host = QWidget()
        host.resize(800, 600)
        toolbar = CaptureToolbar(host)
        self.addCleanup(host.deleteLater)

        # Default is Medium (1 -> 1.0x), matching exact baseline pixel geometry
        self.assertEqual(toolbar.icon_size_level, 1)
        self.assertAlmostEqual(toolbar.icon_scale, 1.0)
        self.assertEqual((toolbar.buttons["copy"].width(), toolbar.buttons["copy"].height()), (35, 34))
        self.assertEqual((toolbar.tool_buttons["geometry"].width(), toolbar.tool_buttons["geometry"].height()), (35, 34))
        self.assertEqual(toolbar.grip.width(), 20)
        self.assertAlmostEqual(toolbar.main_bar_rect().height(), 41.0)
        self.assertEqual(toolbar.subbar.height(), 36)
        medium_width = toolbar.width()

        # Small (0 -> 0.8x)
        toolbar.set_icon_size_level(0)
        toolbar.sync_annotation_state("mosaic", AnnotationStyle(), True)
        self.assertEqual(toolbar.icon_size_level, 0)
        self.assertAlmostEqual(toolbar.icon_scale, 0.8)
        self.assertEqual((toolbar.buttons["copy"].width(), toolbar.buttons["copy"].height()), (28, 27))
        self.assertEqual((toolbar.tool_buttons["geometry"].width(), toolbar.tool_buttons["geometry"].height()), (28, 27))
        self.assertEqual(toolbar.grip.width(), 16)
        self.assertAlmostEqual(toolbar.main_bar_rect().height(), 32.0)
        self.assertEqual(toolbar.subbar.height(), 29)
        small_width = toolbar.width()
        self.assertLess(small_width, medium_width)

        # Large (2 -> 1.2x)
        toolbar.set_icon_size_level(2)
        toolbar.sync_annotation_state("geometry", AnnotationStyle(), True)
        self.assertEqual(toolbar.icon_size_level, 2)
        self.assertAlmostEqual(toolbar.icon_scale, 1.2)
        self.assertEqual((toolbar.buttons["copy"].width(), toolbar.buttons["copy"].height()), (42, 41))
        self.assertEqual((toolbar.tool_buttons["geometry"].width(), toolbar.tool_buttons["geometry"].height()), (42, 41))
        self.assertEqual(toolbar.grip.width(), 24)
        self.assertAlmostEqual(toolbar.main_bar_rect().height(), 50.0)
        self.assertEqual(toolbar.subbar.height(), 43)
        large_width = toolbar.width()
        self.assertGreater(large_width, medium_width)

        # Render into an offscreen QImage to exercise scaled paint paths
        canvas = QImage(max(1, toolbar.width()), max(1, toolbar.height()), QImage.Format.Format_ARGB32_Premultiplied)
        canvas.fill(Qt.GlobalColor.transparent)
        toolbar.render(canvas)
        self.assertFalse(canvas.isNull())

    def test_main_toolbar_background_is_transparent_with_faint_hover_feedback(self):
        host = QWidget()
        self.addCleanup(host.deleteLater)
        toolbar = CaptureToolbar(host, icon_size_level=1)
        geom_btn = toolbar.tool_buttons["geometry"]
        copy_btn = toolbar.buttons["copy"]

        def render_button(button):
            image = QImage(button.size(), QImage.Format.Format_ARGB32_Premultiplied)
            image.fill(Qt.GlobalColor.transparent)
            button.render(image, QPoint(), QRegion(), QWidget.RenderFlag.DrawChildren)
            return image

        probe = QPoint(7, 7)
        for button in (geom_btn, copy_btn, toolbar.undo_button, toolbar.qrcode_button, toolbar.more_button):
            with self.subTest(button=button.objectName()):
                button.setAttribute(Qt.WidgetAttribute.WA_UnderMouse, False)
                self.assertEqual(render_button(button).pixelColor(probe).alpha(), 0)
                button.set_active(True)
                self.assertEqual(render_button(button).pixelColor(probe).alpha(), 0)

        for button in (geom_btn, copy_btn):
            button.setAttribute(Qt.WidgetAttribute.WA_UnderMouse, True)
            self.assertIn(render_button(button).pixelColor(probe).alpha(), range(1, 32))
            button.setAttribute(Qt.WidgetAttribute.WA_UnderMouse, False)

        caret_image = render_button(geom_btn)
        caret_rows = [
            y for y in range(caret_image.height())
            if any(caret_image.pixelColor(x, y).alpha() for x in range(24, caret_image.width()))
        ]
        self.assertTrue(caret_rows)
        self.assertLessEqual(max(abs(y - caret_image.height() / 2) for y in caret_rows), 3)

        ocr_btn = toolbar.buttons["ocr"]
        self.assertEqual(render_button(ocr_btn).pixelColor(probe).alpha(), 255)
        toolbar.set_function_buttons_config("copy:1,ocr:0")
        self.assertEqual(render_button(copy_btn).pixelColor(probe).alpha(), 255)
        self.assertEqual(render_button(ocr_btn).pixelColor(probe).alpha(), 0)

    def test_caret_hit_and_action_click_work_at_all_toolbar_sizes(self):
        host = QWidget()
        host.resize(800, 600)
        self.addCleanup(host.deleteLater)
        for level in VALID_TOOLBAR_ICON_SIZES:
            with self.subTest(level=level):
                toolbar = CaptureToolbar(host, icon_size_level=level)
                cycled: list[str] = []
                triggered: list[str] = []
                toolbar.action_requested.connect(triggered.append)

                geom_btn = toolbar.tool_buttons["geometry"]
                geom_btn.submode_cycle_requested.connect(cycled.append)
                clicks: list[bool] = []
                geom_btn.clicked.connect(lambda checked=False: clicks.append(checked))
                caret = QPointF(geom_btn.width() - 6 * toolbar.icon_scale, geom_btn.height() / 2)
                self._mouse(geom_btn, QEvent.Type.MouseButtonPress, caret)
                self._mouse(geom_btn, QEvent.Type.MouseButtonRelease, caret)
                self.assertEqual(cycled, ["geometry"])
                self.assertEqual(clicks, [])

                icon = QPointF(geom_btn.width() / 2 - 3.5 * toolbar.icon_scale, geom_btn.height() / 2)
                self._mouse(geom_btn, QEvent.Type.MouseButtonPress, icon)
                self._mouse(geom_btn, QEvent.Type.MouseButtonRelease, icon)
                self.assertEqual(cycled, ["geometry"])
                self.assertEqual(clicks, [False])

                copy_btn = toolbar.buttons["copy"]
                center = QPointF(copy_btn.rect().center())
                self._mouse(copy_btn, QEvent.Type.MouseButtonPress, center)
                self._mouse(copy_btn, QEvent.Type.MouseButtonRelease, center)
                self.assertEqual(triggered, ["copy"])
                toolbar.deleteLater()

    def test_capture_session_initializes_and_live_updates_toolbar_icon_size(self):
        prefs = Settings(toolbar_icon_size=2)
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image, "synthetic")],
                10_000_000,
                preferences=prefs,
            )
        self.sessions.append(session)
        session.selection = PixelRect(40, 40, 240, 160)
        session.show()
        session.timer.stop()
        session.show_selection_tools()
        self.app.processEvents()

        toolbar = session.windows[0].toolbar
        self.assertEqual(toolbar.icon_size_level, 2)
        self.assertEqual((toolbar.buttons["pin"].width(), toolbar.buttons["pin"].height()), (42, 41))
        large_w = toolbar.width()

        session.set_toolbar_icon_size(0)
        self.app.processEvents()
        self.assertEqual(session.preferences.toolbar_icon_size, 0)
        self.assertEqual(toolbar.icon_size_level, 0)
        self.assertEqual((toolbar.buttons["pin"].width(), toolbar.buttons["pin"].height()), (28, 27))
        self.assertLess(toolbar.width(), large_w)

    def test_settings_dialog_exposes_toolbar_icon_size_combobox(self):
        emitted: list[Settings] = []
        dialog = SettingsDialog(Settings(toolbar_icon_size=1))
        self.addCleanup(dialog.deleteLater)
        dialog.settings_changed.connect(emitted.append)

        combo = dialog.extra_controls["toolbar_icon_size"]
        items = [(combo.itemText(i), combo.itemData(i)) for i in range(combo.count())]
        self.assertEqual(items, [("小", 0), ("中", 1), ("大", 2)])
        self.assertEqual(combo.currentData(), 1)

        combo.setCurrentIndex(combo.findData(2))
        self.app.processEvents()
        self.assertTrue(emitted)
        self.assertEqual(emitted[-1].toolbar_icon_size, 2)

        combo.setCurrentIndex(combo.findData(0))
        self.app.processEvents()
        self.assertEqual(emitted[-1].toolbar_icon_size, 0)

    def test_desktop_ball_and_fixed_toolbar_unaffected_by_toolbar_icon_size(self):
        ball_before = DesktopBall(compact=False)
        self.addCleanup(ball_before.deleteLater)
        fixed_before = fixed_toolbar_layout(3)

        apply_theme(self.app, toolbar_icon_size=2)
        ball_after = DesktopBall(compact=False)
        self.addCleanup(ball_after.deleteLater)
        fixed_after = fixed_toolbar_layout(3)

        self.assertEqual(ball_before.size(), ball_after.size())
        self.assertEqual(fixed_before, fixed_after)


if __name__ == "__main__":
    unittest.main()
