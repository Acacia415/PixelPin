"""Tests for Mark Geometry/Serial/BrokenLine settings (#85, #91, #94, #95)."""
from __future__ import annotations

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
from PySide6.QtWidgets import QApplication

from core.annotations import (
    BROKEN_LINE_CAP_CHOICES,
    BROKEN_LINE_JOIN_CHOICES,
    GEOMETRY_CONTROL_POINT_CHOICES,
    SERIAL_ARROW_SIZE_CHOICES,
    SERIAL_ARROW_SIZE_FACTORS,
    AnnotationStyle,
    GeometryAnnotation,
    LineAnnotation,
    SerialAnnotation,
    compute_rect_corner_control_points,
    hit_test_annotation,
    paint_geometry_corner_handles,
    render_annotations_on_image,
    resolve_broken_line_pen_styles,
    should_show_corner_control_points,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class MarkGeometryBrokenLineSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="mark-geo-bl-")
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

    def _make_session(self, preferences: Settings | None = None, fill: str = "#1e293b"):
        prefs = preferences or Settings()
        geometry = self.app.primaryScreen().geometry()
        image = QImage(geometry.size(), QImage.Format.Format_ARGB32)
        image.fill(QColor(fill))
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
                detector=None,
                preferences=prefs,
            )
            self.sessions.append(session)
            session.selection = PixelRect(40, 40, 420, 300)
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

    def test_defaults_validation_and_transfer_roundtrip(self):
        defaults_json = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(defaults_json["geometry_control_point_display"], 2)
        self.assertEqual(defaults_json["serial_arrow_size_level"], 1)
        self.assertEqual(defaults_json["broken_line_join_style"], 1)
        self.assertEqual(defaults_json["broken_line_cap_style"], 1)

        self.assertEqual([v for _, v in GEOMETRY_CONTROL_POINT_CHOICES], [0, 1, 2])
        self.assertEqual([v for _, v in SERIAL_ARROW_SIZE_CHOICES], [0, 1, 2])
        self.assertEqual([v for _, v in BROKEN_LINE_JOIN_CHOICES], [1, 0])
        self.assertEqual([v for _, v in BROKEN_LINE_CAP_CHOICES], [1, 0])

        s = Settings()
        s.validate()
        for bad_kwargs in (
            {"geometry_control_point_display": 3},
            {"geometry_control_point_display": True},
            {"serial_arrow_size_level": -1},
            {"serial_arrow_size_level": 3},
            {"broken_line_join_style": 2},
            {"broken_line_join_style": False},
            {"broken_line_cap_style": -1},
        ):
            with self.assertRaises(ValueError):
                replace(s, **bad_kwargs).validate()

        custom = replace(
            s,
            geometry_control_point_display=1,
            serial_arrow_size_level=0,
            broken_line_join_style=0,
            broken_line_cap_style=0,
        )
        out = self.root / "mark-geo-bl-profile.json"
        export_settings(custom, out)
        restored = import_settings(out, Settings())
        self.assertEqual(restored, custom)

    def test_corner_control_points_visibility_and_interactive_radius_drag(self):
        # Small rect (< 32px short side) hides corner handles (0x14017ad30)
        self.assertEqual(compute_rect_corner_control_points(PixelRect(10, 10, 40, 28), 0.0), ())
        pts = compute_rect_corner_control_points(PixelRect(100, 100, 120, 80), 0.0)
        self.assertEqual(pts, ((116.0, 116.0), (204.0, 116.0), (204.0, 164.0), (116.0, 164.0)))

        self.assertFalse(should_show_corner_control_points(0, has_focus=True, is_hovered=True))
        self.assertTrue(should_show_corner_control_points(1, has_focus=True, is_hovered=False))
        self.assertFalse(should_show_corner_control_points(2, has_focus=True, is_hovered=False))
        self.assertTrue(should_show_corner_control_points(2, has_focus=True, is_hovered=True))

        # Interactive draw rect -> drag top-left corner handle -> undo/redo -> export omits handle bullseyes
        session, window = self._make_session(
            Settings(geometry_control_point_display=1, theme_color="#ff3388ff"),
            fill="#111827",
        )
        session.set_active_tool("geometry")
        session.set_annotation_style(
            AnnotationStyle(color="#ef4444", geometry_shape="rect", geometry_filled=True, size_index=1)
        )
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (100, 100))
        self._send_mouse(window, QEvent.Type.MouseMove, (240, 200))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (240, 200))

        focused = session.focused_rect_annotation()
        self.assertIsNotNone(focused)
        self.assertEqual(focused.corner_radius, 0.0)

        # Drag top-left corner control point at (116, 116) inward to (132, 134) -> radius becomes 32.0
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (116, 116))
        self._send_mouse(window, QEvent.Type.MouseMove, (132, 134))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (132, 134))

        rounded = session.focused_rect_annotation()
        self.assertIsNotNone(rounded)
        self.assertAlmostEqual(rounded.corner_radius, 32.0, places=1)

        # Verify bullseye handles paint on canvas helper in mode 1, not in mode 0
        canvas_img = QImage(300, 260, QImage.Format.Format_ARGB32)
        canvas_img.fill(QColor("#111827"))
        p = QPainter(canvas_img)
        drawn_1 = paint_geometry_corner_handles(p, rounded, 1, has_focus=True, is_hovered=False)
        drawn_0 = paint_geometry_corner_handles(p, rounded, 0, has_focus=True, is_hovered=True)
        p.end()
        self.assertEqual(drawn_1, 4)
        self.assertEqual(drawn_0, 0)

        # Undo restores sharp corner, Redo restores 32px rounded corner
        self.assertTrue(session.undo_annotation())
        self.assertEqual(session.focused_rect_annotation().corner_radius, 0.0)
        self.assertTrue(session.redo_annotation())
        self.assertAlmostEqual(session.focused_rect_annotation().corner_radius, 32.0, places=1)

        # Exported image clips the rounded outer corner at (101, 101) while center is filled red, and omits white handles!
        exported = []
        session.completed.connect(lambda img, sel, act: exported.append(img))
        session.commit("copy")
        self.assertEqual(len(exported), 1)
        out_img = exported[0]
        # Selection starts at (40, 40): rect is at (60..200, 60..160) in selection coords
        self.assertEqual(out_img.pixelColor(61, 61), QColor("#111827"))
        self.assertEqual(out_img.pixelColor(130, 110), QColor("#ef4444"))
        # Handle center (132-40=92, 132-40=92) must be pure red fill, NOT white bullseye!
        self.assertEqual(out_img.pixelColor(92, 92), QColor("#ef4444"))

    def test_serial_drag_arrow_and_three_size_levels(self):
        self.assertEqual(SERIAL_ARROW_SIZE_FACTORS, {0: 0.5, 1: 0.4, 2: 0.3})

        session, window = self._make_session(Settings(serial_arrow_size_level=0))
        session.set_active_tool("serial")
        # 1) Click without drag -> no arrow_end
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (90, 90))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (90, 90))
        self.assertEqual(len(session.annotations.items), 1)
        self.assertIsNone(session.annotations.items[0].arrow_end)

        # 2) Press and drag -> creates pointed serial arrow in a single undo step
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (150, 150))
        self._send_mouse(window, QEvent.Type.MouseMove, (270, 150))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (270, 150))
        self.assertEqual(len(session.annotations.items), 2)
        dragged_serial = session.annotations.items[1]
        self.assertIsInstance(dragged_serial, SerialAnnotation)
        self.assertEqual(dragged_serial.arrow_end, (270, 150))
        self.assertEqual(dragged_serial.arrow_size_level, 0)
        self.assertTrue(hit_test_annotation(dragged_serial, (230, 150)))

        # Single Ctrl+Z removes the entire dragged serial arrow item
        self.assertTrue(session.undo_annotation())
        self.assertEqual(len(session.annotations.items), 1)

        # 3) Render arrow pixel area comparison across levels 0 (Large 0.5) > 1 (Medium 0.4) > 2 (Small 0.3)
        base = QImage(300, 120, QImage.Format.Format_ARGB32)
        base.fill(QColor("#000000"))
        sel = PixelRect(0, 0, 300, 120)
        counts: dict[int, int] = {}
        for lvl in (0, 1, 2):
            item = SerialAnnotation(
                center=(40, 60),
                number=1,
                color="#ef4444",
                radius=18,
                arrow_end=(260, 60),
                arrow_size_level=lvl,
            )
            rendered = render_annotations_on_image(base, sel, (item,))
            # Count painted arrow pixels strictly to the right of the circular badge (x >= 70)
            counts[lvl] = sum(
                1
                for x in range(70, 275)
                for y in range(20, 100)
                if rendered.pixelColor(x, y) != QColor("#000000")
            )
        self.assertGreater(counts[0], counts[1])
        self.assertGreater(counts[1], counts[2])
        self.assertGreater(counts[2], 50)

    def test_broken_line_polyline_workflow_and_join_cap_styles(self):
        self.assertEqual(
            resolve_broken_line_pen_styles(1, 1),
            (Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin),
        )
        self.assertEqual(
            resolve_broken_line_pen_styles(0, 0),
            (Qt.PenCapStyle.SquareCap, Qt.PenJoinStyle.MiterJoin),
        )

        # Multi-vertex polyline creation via clicks + right-click finish
        session, window = self._make_session(
            Settings(broken_line_join_style=0, broken_line_cap_style=0)
        )
        session.set_active_tool("arrow")
        window.toolbar.subbar.btn_polyline.click()
        self.assertEqual(session.annotation_style.arrow_mode, "polyline")

        self._send_mouse(window, QEvent.Type.MouseButtonPress, (100, 180))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (100, 180))
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (180, 90))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (180, 90))
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (260, 180))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (260, 180))
        # Right-click finishes the polyline without cancelling the capture session!
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (260, 180), button=Qt.MouseButton.RightButton)
        self.assertTrue(session.active)
        self.assertEqual(len(session.annotations.items), 1)
        poly = session.annotations.items[0]
        self.assertIsInstance(poly, LineAnnotation)
        self.assertEqual(poly.mode, "polyline")
        self.assertEqual(poly.points, ((100, 180), (180, 90), (260, 180)))
        self.assertEqual(poly.join_style, 0)
        self.assertEqual(poly.cap_style, 0)

        # Verify MiterJoin (0) extends further above a sharp apex than RoundJoin (1)
        blank = QImage(200, 160, QImage.Format.Format_ARGB32)
        blank.fill(QColor("#000000"))
        sel = PixelRect(0, 0, 200, 160)
        pts_sharp = ((40, 130), (100, 40), (160, 130))
        img_miter = render_annotations_on_image(
            blank,
            sel,
            (LineAnnotation("polyline", pts_sharp[0], pts_sharp[-1], "#22c55e", 14, points=pts_sharp, join_style=0, cap_style=0),),
        )
        img_round = render_annotations_on_image(
            blank,
            sel,
            (LineAnnotation("polyline", pts_sharp[0], pts_sharp[-1], "#22c55e", 14, points=pts_sharp, join_style=1, cap_style=1),),
        )
        min_y_miter = min(y for y in range(160) for x in range(85, 116) if img_miter.pixelColor(x, y).green() > 80)
        min_y_round = min(y for y in range(160) for x in range(85, 116) if img_round.pixelColor(x, y).green() > 80)
        self.assertLess(min_y_miter, min_y_round)

        # Verify SquareCap (0) vs RoundCap (1) at horizontal segment outer corners
        seg_sq = LineAnnotation("line", (60, 80), (140, 80), "#3b82f6", 20, join_style=1, cap_style=0)
        seg_rd = LineAnnotation("line", (60, 80), (140, 80), "#3b82f6", 20, join_style=1, cap_style=1)
        img_sq = render_annotations_on_image(blank, sel, (seg_sq,))
        img_rd = render_annotations_on_image(blank, sel, (seg_rd,))
        # At extreme outer corner (52, 72) of a 20px stroke starting at x=60, SquareCap fills while RoundCap clips!
        self.assertGreater(img_sq.pixelColor(52, 72).blue(), img_rd.pixelColor(52, 72).blue() + 80)

    def test_settings_dialog_mark_groups_and_bold_labels(self):
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dlg)
        nav_labels = [dlg.navigation.item(i).text() for i in range(dlg.navigation.count())]
        dlg.navigation.setCurrentRow(nav_labels.index("标注"))

        c_geo = dlg.extra_controls["geometry_control_point_display"]
        c_arrow = dlg.extra_controls["serial_arrow_size_level"]
        c_join = dlg.extra_controls["broken_line_join_style"]
        c_cap = dlg.extra_controls["broken_line_cap_style"]

        self.assertEqual(c_geo.currentData(), 2)
        self.assertEqual(c_arrow.currentData(), 1)
        self.assertEqual(c_join.currentData(), 1)
        self.assertEqual(c_cap.currentData(), 1)
        for combo in (c_geo, c_arrow, c_join, c_cap):
            self.assertFalse(combo._settings_label.font().bold())

        c_geo.setCurrentIndex(c_geo.findData(0))
        c_arrow.setCurrentIndex(c_arrow.findData(2))
        c_join.setCurrentIndex(c_join.findData(0))
        c_cap.setCurrentIndex(c_cap.findData(0))
        self.app.processEvents()

        self.assertEqual(dlg._applied.geometry_control_point_display, 0)
        self.assertEqual(dlg._applied.serial_arrow_size_level, 2)
        self.assertEqual(dlg._applied.broken_line_join_style, 0)
        self.assertEqual(dlg._applied.broken_line_cap_style, 0)
        for combo in (c_geo, c_arrow, c_join, c_cap):
            self.assertTrue(combo._settings_label.font().bold())


if __name__ == "__main__":
    unittest.main()
