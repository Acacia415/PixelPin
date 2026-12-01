"""Tests for Polygon Screenshot & Screenshot/Polygon screenshot/PolygonCornerRadius (#3)."""
from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, QPointF, Qt, Signal
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent, QPainterPath
from PySide6.QtWidgets import QApplication, QMessageBox

from core.annotations import GeometryAnnotation
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.polygon_capture import (
    DEFAULT_POLYGON_CORNER_RADIUS,
    MAX_POLYGON_CORNER_RADIUS,
    MIN_POLYGON_CORNER_RADIUS,
    build_rounded_polygon_path,
    clip_image_to_local_path,
    deduplicate_polygon_vertices,
    finalize_polygon_selection,
)
from core.settings_transfer import export_settings, import_settings
from core.shortcut_tips import shortcut_tip_rows
from main import Controller
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class _PolygonSimCapture(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def capture(self, _backend):
        geometry = QApplication.primaryScreen().geometry()
        rect = PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height())
        image = QImage(geometry.size(), QImage.Format.Format_RGB32)
        image.fill(QColor("#2596be"))
        self.ready.emit(
            [ScreenFrame(ScreenMapping("synthetic", rect, rect, 1), image, "simulated")],
            {"milliseconds": 1, "issues": [], "backends": ["simulated"]},
        )

    def shutdown(self):
        pass


class _PolygonSimHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def configure(self, capture, pin, translate="", disabled=False):
        labels = {"capture": capture, "pin": pin}
        if translate:
            labels["translate"] = translate
        return {
            action: {"key": key, "registered": not disabled, "disabled": disabled}
            for action, key in labels.items()
        }

    def shutdown(self):
        pass


class PolygonGeometryCoreTests(unittest.TestCase):
    def test_deduplicate_and_sharp_vs_rounded_quadratic_bezier_path(self):
        pts = [(100, 100), (100, 100), (200, 100), (200, 200), (100, 200), (100, 100)]
        verts = deduplicate_polygon_vertices(pts)
        self.assertEqual(verts, [(100.0, 100.0), (200.0, 100.0), (200.0, 200.0), (100.0, 200.0)])

        sharp = build_rounded_polygon_path(verts, corner_radius=0, closed=True)
        self.assertEqual(sharp.fillRule(), Qt.FillRule.WindingFill)
        self.assertTrue(sharp.contains(QPointF(101.0, 101.0)))
        self.assertTrue(sharp.contains(QPointF(150.0, 150.0)))

        # With r=10 on a 90-degree square corner, corner apex (100.2, 100.2) lies outside the rounded tangent arc!
        rounded = build_rounded_polygon_path(verts, corner_radius=10, closed=True)
        self.assertEqual(rounded.fillRule(), Qt.FillRule.WindingFill)
        self.assertTrue(rounded.contains(QPointF(150.0, 150.0)))
        self.assertFalse(rounded.contains(QPointF(100.2, 100.2)))
        self.assertTrue(rounded.contains(QPointF(110.0, 110.0)))

    def test_short_edge_half_length_clamping_prevents_overshoot(self):
        # Short 8px top edge with max corner_radius=10 -> offset clamped to 0.5 * 8 = 4px
        pts = [(10, 10), (18, 10), (18, 50), (10, 50)]
        path = build_rounded_polygon_path(pts, corner_radius=10, closed=True)
        bbox = path.boundingRect()
        self.assertGreaterEqual(bbox.left(), 10.0 - 1e-4)
        self.assertLessEqual(bbox.right(), 18.0 + 1e-4)
        self.assertTrue(path.contains(QPointF(14.0, 30.0)))

    def test_finalize_and_alpha_clipping_masks_outside_pixels_to_transparent(self):
        # Right triangle inside (50, 50) -> (150, 50) -> (50, 150)
        tri = [(50, 50), (150, 50), (50, 150)]
        res = finalize_polygon_selection(tri, PixelRect(0, 0, 300, 300), corner_radius=0)
        self.assertIsNotNone(res)
        rect, local_path = res
        self.assertEqual(rect, PixelRect(50, 50, 100, 100))

        src = QImage(rect.width, rect.height, QImage.Format.Format_RGB32)
        src.fill(QColor("#e11d48"))
        clipped = clip_image_to_local_path(src, local_path)
        self.assertEqual(clipped.format(), QImage.Format.Format_ARGB32)
        # Upper-left interior (15, 15) is opaque red; lower-right exterior (85, 85) is transparent alpha=0
        inside = clipped.pixelColor(15, 15)
        outside = clipped.pixelColor(85, 85)
        self.assertEqual(inside.alpha(), 255)
        self.assertEqual((inside.red(), inside.green(), inside.blue()), (0xE1, 0x1D, 0x48))
        self.assertEqual(outside.alpha(), 0)


class PolygonSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(
            dir=Path(__file__).resolve().parents[1] / "work",
            prefix="polygon-cfg-",
        )
        self.root = Path(self.temp.name)
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()
        self.dialogs = []

    def tearDown(self):
        for dialog in self.dialogs:
            dialog.close()
            dialog.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_settings_default_bounds_persistence_transfer_and_ui_spinbox(self):
        defaults = Settings()
        self.assertEqual(defaults.capture_polygon_corner_radius, DEFAULT_POLYGON_CORNER_RADIUS)
        self.assertEqual((MIN_POLYGON_CORNER_RADIUS, MAX_POLYGON_CORNER_RADIUS), (0, 10))
        raw_defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(raw_defaults["capture_polygon_corner_radius"], 5)

        for valid in (0, 5, 10):
            replace(defaults, capture_polygon_corner_radius=valid).validate()
        for invalid in (-1, 11, True, "5"):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                replace(defaults, capture_polygon_corner_radius=invalid).validate()

        saved = Settings(capture_polygon_corner_radius=8, desktop_toolbar_mode=0)
        saved.save()
        loaded = Settings.load()
        self.assertEqual(loaded.capture_polygon_corner_radius, 8)

        profile = self.root / "poly-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertEqual(imported.capture_polygon_corner_radius, 8)

        dialog = SettingsDialog(Settings(capture_polygon_corner_radius=8, settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)
        spin = dialog.extra_controls["capture_polygon_corner_radius"]
        self.assertEqual((spin.minimum(), spin.maximum()), (0, 10))
        self.assertEqual(spin.value(), 8)

        spin.setValue(0)
        self.assertEqual(emitted[-1].capture_polygon_corner_radius, 0)

        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertEqual(dialog.candidate().capture_polygon_corner_radius, 5)


class PolygonOverlayAndControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(
            dir=Path(__file__).resolve().parents[1] / "work",
            prefix="polygon-ovl-",
        )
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
        self.image.fill(QColor("#0284c7"))
        self.sessions = []

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def make_session(self, cursor=(200, 200), initial_polygon_mode=False, **pref_overrides):
        prefs = Settings(element_detection=0, capture_confirm_close_by_key=False, **pref_overrides)
        with patch("ui.overlay.cursor_position", return_value=cursor):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image.copy(), "synthetic")],
                10_000_000,
                preferences=prefs,
                initial_polygon_mode=initial_polygon_mode,
            )
            session.show()
        session.timer.stop()
        self.app.processEvents()
        self.sessions.append(session)
        return session

    def _mouse_click(self, win, pt, button=Qt.MouseButton.LeftButton, dbl=False):
        qpt = QPointF(float(pt[0]), float(pt[1]))
        with patch("ui.overlay.cursor_position", return_value=pt):
            if dbl:
                ev = QMouseEvent(
                    QEvent.Type.MouseButtonDblClick,
                    qpt,
                    qpt,
                    button,
                    button,
                    Qt.KeyboardModifier.NoModifier,
                )
                self.app.sendEvent(win, ev)
            else:
                press = QMouseEvent(
                    QEvent.Type.MouseButtonPress,
                    qpt,
                    qpt,
                    button,
                    button,
                    Qt.KeyboardModifier.NoModifier,
                )
                rel = QMouseEvent(
                    QEvent.Type.MouseButtonRelease,
                    qpt,
                    qpt,
                    button,
                    Qt.MouseButton.NoButton,
                    Qt.KeyboardModifier.NoModifier,
                )
                self.app.sendEvent(win, press)
                self.app.sendEvent(win, rel)
        self.app.processEvents()

    def test_key_g_toggle_backspace_esc_draft_and_right_click_close_with_transparent_commit(self):
        session = self.make_session(capture_polygon_corner_radius=0)
        win = session.windows[0]
        self.assertFalse(session.polygon_mode)
        self.assertIn("多边形截图模式", [d for _, d in shortcut_tip_rows(session.preferences, has_selection=False)])

        # Press G to toggle polygon mode on
        self.app.sendEvent(win, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_G, Qt.KeyboardModifier.NoModifier))
        self.app.processEvents()
        self.assertTrue(session.polygon_mode)
        self.assertIn("添加多边形顶点", [d for _, d in win.shortcut_tips.rows])

        # Add two vertices, undo one via Backspace, then Esc clears draft without cancelling session
        self._mouse_click(win, (100, 100))
        self._mouse_click(win, (220, 100))
        self.assertEqual(len(session.polygon_points), 2)
        self.app.sendEvent(win, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Backspace, Qt.KeyboardModifier.NoModifier))
        self.assertEqual(len(session.polygon_points), 1)
        self.app.sendEvent(win, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.assertEqual(session.polygon_points, [])
        self.assertTrue(session.active)

        # Build right-triangle polygon (100, 100) -> (220, 100) -> (100, 220), render draft, close via Right-Click
        self._mouse_click(win, (100, 100))
        self._mouse_click(win, (220, 100))
        self._mouse_click(win, (100, 220))
        session.cursor = (160, 160)
        self.assertFalse(win.grab().isNull())

        self._mouse_click(win, (100, 220), button=Qt.MouseButton.RightButton)
        self.assertIsNotNone(session.selection)
        self.assertEqual(session.selection, PixelRect(100, 100, 120, 120))
        self.assertIsNotNone(session.selection_clip_path)
        # Confirmed polygon selection disables 8-handle rectangular resize
        self.assertIsNone(session.selection_handle((100, 100)))

        # Nudge move shifts selection while preserving relative polygon clip path; add an annotation spanning entire rect
        session.nudge(20, 10, "move")
        self.assertEqual(session.selection, PixelRect(120, 110, 120, 120))
        session.annotations.add(
            GeometryAnnotation(
                shape="rect",
                rect=session.selection,
                color="#ff0000",
                stroke_width=4,
                filled=True,
            )
        )
        self.assertFalse(win.grab().isNull())

        captured_results = []
        session.completed.connect(lambda img, sel, act: captured_results.append((img, sel, act)))
        session.commit("pin")
        self.assertEqual(len(captured_results), 1)
        out_img, out_sel, out_act = captured_results[0]
        self.assertEqual(out_act, "pin")
        self.assertEqual(out_sel, PixelRect(120, 110, 120, 120))
        # Inside upper-left of triangle (20, 20) -> opaque red annotation; outside lower-right (100, 100) -> alpha 0!
        self.assertEqual(out_img.pixelColor(20, 20).alpha(), 255)
        self.assertEqual(out_img.pixelColor(20, 20).red(), 255)
        self.assertEqual(out_img.pixelColor(100, 100).alpha(), 0)

    def test_first_vertex_click_and_double_click_close_and_tray_action(self):
        # 1. Close by clicking within 10px of first vertex
        s1 = self.make_session(initial_polygon_mode=True, capture_polygon_corner_radius=6)
        w1 = s1.windows[0]
        self._mouse_click(w1, (80, 80))
        self._mouse_click(w1, (200, 80))
        self._mouse_click(w1, (200, 200))
        self._mouse_click(w1, (80, 200))
        self._mouse_click(w1, (84, 83))
        self.assertIsNotNone(s1.selection)
        self.assertIsNotNone(s1.selection_clip_path)

        # 2. Close by double-clicking third vertex
        s2 = self.make_session(initial_polygon_mode=True, capture_polygon_corner_radius=5)
        w2 = s2.windows[0]
        self._mouse_click(w2, (60, 60))
        self._mouse_click(w2, (180, 60))
        self._mouse_click(w2, (120, 180), dbl=True)
        self.assertIsNotNone(s2.selection)
        self.assertIsNotNone(s2.selection_clip_path)

        # 3. Controller start_polygon_capture & tray menu action
        screen = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, screen.width(), screen.height()),
            PixelRect(screen.x(), screen.y(), screen.width(), screen.height()),
            1,
        )
        with (
            patch("main.CaptureService", _PolygonSimCapture),
            patch("main.HotkeyManager", _PolygonSimHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
            patch("ui.overlay.cursor_position", return_value=(100, 100)),
        ):
            ctrl = Controller(self.app, Settings(capture_directory=self.temp.name, element_detection=0))
            try:
                labels = [a.text() for a in ctrl.tray_menu.actions()]
                self.assertIn("多边形截图", labels)
                ctrl.start_polygon_capture()
                self.app.processEvents()
                QApplication.sendPostedEvents()
                self.app.processEvents()
                self.assertIsNotNone(ctrl.session)
                self.assertTrue(ctrl.session.polygon_mode)
                ctrl.session.cancel()
            finally:
                ctrl.shutdown()
                self.app.aboutToQuit.disconnect(ctrl.shutdown)
                ctrl.deleteLater()


if __name__ == "__main__":
    unittest.main()
