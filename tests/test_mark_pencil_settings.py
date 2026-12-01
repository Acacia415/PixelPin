"""Tests for Mark Pencil & Highlighter settings (ledger items #76, #77, #92, #93, #98)."""
from __future__ import annotations

from dataclasses import replace
import json
import math
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QMouseEvent, QPainterPath
from PySide6.QtWidgets import QApplication

from core.annotations import (
    HIGHLIGHTER_DEFAULT_MODE_CHOICES,
    PENCIL_CURSOR_TYPE_CHOICES,
    PENCIL_SHIFT_MODE_CHOICES,
    AnnotationStyle,
    StrokeAnnotation,
    build_pencil_cursor,
    build_smooth_stroke_path,
    hit_test_annotation,
    render_annotations_on_image,
    reset_mark_state,
    snap_point_to_angle_step,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class MarkPencilSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="mark-pencil-")
        self.root = Path(self._tmp.name).resolve()
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env.start()
        reset_mark_state()
        self.dialogs: list[SettingsDialog] = []
        self.sessions: list[CaptureSession] = []

    def tearDown(self):
        for sess in self.sessions:
            if sess.active:
                sess.cancel()
        for dlg in self.dialogs:
            dlg.close_for_shutdown()
            dlg.deleteLater()
        self.app.processEvents()
        self._env.stop()
        self._tmp.cleanup()

    def _make_session(self, settings: Settings | None = None) -> tuple[CaptureSession, object]:
        prefs = settings or Settings()
        screen = self.app.primaryScreen()
        geo = screen.geometry()
        rect = PixelRect(0, 0, geo.width(), geo.height())
        logical = PixelRect(geo.x(), geo.y(), geo.width(), geo.height())
        img = QImage(geo.size(), QImage.Format.Format_ARGB32)
        img.fill(QColor("#1e293b"))
        frame = ScreenFrame(ScreenMapping("synthetic", rect, logical, 1.0), img, "synthetic")
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            sess = CaptureSession(self.app, [frame], 10_000_000, preferences=prefs)
        sess.selection = PixelRect(50, 50, 320, 240)
        sess.show()
        sess.timer.stop()
        sess.show_selection_tools()
        self.sessions.append(sess)
        return sess, sess.windows[0]

    def _send_mouse(
        self,
        window,
        event_type: QEvent.Type,
        point: tuple[int, int],
        button=Qt.MouseButton.LeftButton,
        buttons=None,
        modifiers=Qt.KeyboardModifier.NoModifier,
    ) -> None:
        if buttons is None:
            buttons = button if event_type != QEvent.Type.MouseButtonRelease else Qt.MouseButton.NoButton
        ev = QMouseEvent(event_type, QPointF(*point), QPointF(*point), button, buttons, modifiers)
        with patch("ui.overlay.cursor_position", return_value=(int(point[0]), int(point[1]))):
            self.app.sendEvent(window, ev)

    def test_defaults_validation_and_profile_roundtrip(self):
        defaults_json = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(defaults_json["pencil_cursor_type"], 3)
        self.assertEqual(defaults_json["max_pencil_width"], 50)
        self.assertEqual(defaults_json["pencil_shift_mode"], 0)
        self.assertIs(defaults_json["pencil_smooth_handwriting"], True)
        self.assertEqual(defaults_json["highlighter_default_mode"], 0)

        self.assertEqual([v for _, v in PENCIL_CURSOR_TYPE_CHOICES], [3, 1, 2])
        self.assertEqual([v for _, v in PENCIL_SHIFT_MODE_CHOICES], [0, 1, 2, 3, 4, 5])
        self.assertEqual([v for _, v in HIGHLIGHTER_DEFAULT_MODE_CHOICES], [0, 1])

        s = Settings()
        s.validate()
        with self.assertRaises(ValueError):
            replace(s, pencil_cursor_type=0).validate()
        with self.assertRaises(ValueError):
            replace(s, max_pencil_width=1000).validate()
        with self.assertRaises(ValueError):
            replace(s, max_pencil_width=-1).validate()
        with self.assertRaises(ValueError):
            replace(s, pencil_shift_mode=6).validate()
        with self.assertRaises(ValueError):
            replace(s, pencil_smooth_handwriting=1).validate()
        with self.assertRaises(ValueError):
            replace(s, highlighter_default_mode=2).validate()

        custom = replace(
            s,
            pencil_cursor_type=2,
            max_pencil_width=120,
            pencil_shift_mode=3,
            pencil_smooth_handwriting=False,
            highlighter_default_mode=1,
        )
        exported = self.root / "mark-pencil-profile.json"
        export_settings(custom, exported)
        imported = import_settings(exported, Settings())
        self.assertEqual(imported, custom)

    def test_pencil_cursor_types_and_overlay_hover_cursor(self):
        # Mode 2 (Circle only): center is opaque red, top crosshair edge is transparent
        cur_circle = build_pencil_cursor(2, 12.0, "#ef4444")
        img_circle = cur_circle.pixmap().toImage()
        mid = img_circle.width() // 2
        self.assertGreater(img_circle.pixelColor(mid, mid).alpha(), 200)
        self.assertEqual(img_circle.pixelColor(mid, 2).alpha(), 0)

        # Mode 1 (Cross only): top crosshair edge is opaque, center has alpha 0 for small crosshair gap
        cur_cross = build_pencil_cursor(1, 12.0, "#ef4444")
        img_cross = cur_cross.pixmap().toImage()
        mid_c = img_cross.width() // 2
        self.assertGreater(img_cross.pixelColor(mid_c, 2).alpha(), 200)
        self.assertEqual(img_cross.pixelColor(mid_c, mid_c).alpha(), 0)

        # Mode 3 (Cross + Circle, default): both center circle and edge crosshair are drawn!
        cur_both = build_pencil_cursor(3, 12.0, "#ffffff")
        img_both = cur_both.pixmap().toImage()
        mid_b = img_both.width() // 2
        self.assertGreater(img_both.pixelColor(mid_b, mid_b).alpha(), 200)
        self.assertGreater(img_both.pixelColor(mid_b, 2).alpha(), 200)

        # Overlay applies custom BitmapCursor on hover when active_tool == "pencil" (pencil_mode == "pencil")
        sess, win = self._make_session(Settings(pencil_cursor_type=2))
        sess.set_active_tool("pencil")
        self._send_mouse(win, QEvent.Type.MouseMove, (140, 140), button=Qt.MouseButton.NoButton)
        self.assertEqual(win.cursor().shape(), Qt.CursorShape.BitmapCursor)

    def test_max_pencil_width_caps_presets_and_wheel_growth(self):
        # 1. When max_pencil_width=12, wheel can grow pencil stroke beyond 7 up to 12 and stops at 12.
        sess, _ = self._make_session(Settings(max_pencil_width=12))
        sess.set_active_tool("pencil")
        for _ in range(15):
            sess.handle_wheel((120, 120), 120)
        self.assertEqual(sess.annotation_style.effective_pencil_width(12), 12)
        self.assertFalse(sess.handle_wheel((120, 120), 120))

        # 2. When max_pencil_width=3, even large size_index=2 is capped to stroke_width=3 on commit!
        sess_small, win_small = self._make_session(Settings(max_pencil_width=3))
        sess_small.set_active_tool("pencil")
        sess_small.set_annotation_style(replace(sess_small.annotation_style, size_index=2))
        self._send_mouse(win_small, QEvent.Type.MouseButtonPress, (80, 100))
        self._send_mouse(win_small, QEvent.Type.MouseMove, (180, 100))
        self._send_mouse(win_small, QEvent.Type.MouseButtonRelease, (180, 100))
        self.assertEqual(len(sess_small.annotations), 1)
        stroke = sess_small.annotations.items[0]
        self.assertIsInstance(stroke, StrokeAnnotation)
        self.assertEqual(stroke.stroke_width, 3)

    def test_pencil_shift_straight_line_modes(self):
        # Pure angle snap verification across 0 (free), 1 (45°), 2 (30°), 3 (15°), 4 (10°), 5 (5°)
        p_free = snap_point_to_angle_step((100, 100), (200, 123), None)
        self.assertEqual(p_free, (200, 123))

        p_45 = snap_point_to_angle_step((100, 100), (200, 115), 45.0)
        self.assertEqual(p_45[1], 100)  # Snaps to 0° horizontal

        p_30 = snap_point_to_angle_step((100, 100), (200, 155), 30.0)
        angle_deg = math.degrees(math.atan2(p_30[1] - 100, p_30[0] - 100))
        self.assertAlmostEqual(angle_deg, 30.0, delta=1.2)

        # Overlay interaction: holding Shift with pencil_shift_mode=1 (45°) creates straight horizontal line
        sess, win = self._make_session(Settings(pencil_shift_mode=1))
        sess.set_active_tool("pencil")
        self._send_mouse(
            win,
            QEvent.Type.MouseButtonPress,
            (100, 120),
            modifiers=Qt.KeyboardModifier.ShiftModifier,
        )
        self._send_mouse(
            win,
            QEvent.Type.MouseMove,
            (220, 132),
            modifiers=Qt.KeyboardModifier.ShiftModifier,
        )
        self._send_mouse(
            win,
            QEvent.Type.MouseButtonRelease,
            (220, 132),
            modifiers=Qt.KeyboardModifier.ShiftModifier,
        )
        stroke = sess.annotations.items[0]
        self.assertIsInstance(stroke, StrokeAnnotation)
        self.assertEqual(stroke.points[0], (100, 120))
        self.assertEqual(stroke.points[-1][1], 120)

    def test_smooth_handwriting_quadratic_curve_vs_polyline(self):
        pts = ((60, 80), (80, 120), (105, 75), (130, 125), (155, 80), (180, 120), (205, 85))
        smooth_path = build_smooth_stroke_path(pts)
        elem_types = {smooth_path.elementAt(i).type for i in range(smooth_path.elementCount())}
        self.assertIn(QPainterPath.ElementType.CurveToElement, elem_types)

        # Overlay respects pencil_smooth_handwriting=True vs False
        sess_smooth, win_smooth = self._make_session(Settings(pencil_smooth_handwriting=True))
        sess_smooth.set_active_tool("pencil")
        self._send_mouse(win_smooth, QEvent.Type.MouseButtonPress, pts[0])
        for pt in pts[1:]:
            self._send_mouse(win_smooth, QEvent.Type.MouseMove, pt)
        self._send_mouse(win_smooth, QEvent.Type.MouseButtonRelease, pts[-1])
        item_on = sess_smooth.annotations.items[0]
        self.assertTrue(item_on.smooth)
        self.assertTrue(hit_test_annotation(item_on, pts[0], radius=8.0))

        base = QImage(320, 240, QImage.Format.Format_ARGB32)
        base.fill(QColor("#000000"))
        rendered = render_annotations_on_image(base, PixelRect(50, 50, 320, 240), (item_on,))
        self.assertFalse(rendered.isNull())

        sess_raw, win_raw = self._make_session(Settings(pencil_smooth_handwriting=False))
        sess_raw.set_active_tool("pencil")
        self._send_mouse(win_raw, QEvent.Type.MouseButtonPress, pts[0])
        for pt in pts[1:]:
            self._send_mouse(win_raw, QEvent.Type.MouseMove, pt)
        self._send_mouse(win_raw, QEvent.Type.MouseButtonRelease, pts[-1])
        self.assertFalse(sess_raw.annotations.items[0].smooth)

    def test_highlighter_default_mode_and_shift_inversion(self):
        # highlighter_default_mode=1 (Eight-direction): without Shift, marker snaps to 45° straight line!
        sess, win = self._make_session(Settings(highlighter_default_mode=1))
        sess.set_active_tool("pencil")
        sess.set_annotation_style(replace(sess.annotation_style, pencil_mode="marker"))

        self._send_mouse(win, QEvent.Type.MouseButtonPress, (100, 140))
        self._send_mouse(win, QEvent.Type.MouseMove, (160, 152))
        self._send_mouse(win, QEvent.Type.MouseMove, (220, 148))
        self._send_mouse(win, QEvent.Type.MouseButtonRelease, (220, 148))
        snapped_marker = sess.annotations.items[0]
        self.assertEqual(len(snapped_marker.points), 2)
        self.assertEqual(snapped_marker.points[-1][1], 140)

        # Holding Shift when highlighter_default_mode=1 inverts to Any-angle freehand!
        self._send_mouse(
            win,
            QEvent.Type.MouseButtonPress,
            (100, 180),
            modifiers=Qt.KeyboardModifier.ShiftModifier,
        )
        self._send_mouse(
            win,
            QEvent.Type.MouseMove,
            (150, 195),
            modifiers=Qt.KeyboardModifier.ShiftModifier,
        )
        self._send_mouse(
            win,
            QEvent.Type.MouseMove,
            (210, 172),
            modifiers=Qt.KeyboardModifier.ShiftModifier,
        )
        self._send_mouse(
            win,
            QEvent.Type.MouseButtonRelease,
            (210, 172),
            modifiers=Qt.KeyboardModifier.ShiftModifier,
        )
        free_marker = sess.annotations.items[1]
        self.assertGreaterEqual(len(free_marker.points), 3)
        self.assertEqual(free_marker.points[-1], (210, 172))

    def test_settings_dialog_pencil_and_highlighter_groups(self):
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dlg)
        nav_labels = [dlg.navigation.item(i).text() for i in range(dlg.navigation.count())]
        dlg.navigation.setCurrentRow(nav_labels.index("标注"))

        cursor_combo = dlg.extra_controls["pencil_cursor_type"]
        cursor_combo.setCurrentIndex(cursor_combo.findData(1))
        self.assertEqual(dlg._applied.pencil_cursor_type, 1)
        self.assertTrue(cursor_combo._settings_label.font().bold())

        max_w_spin = dlg.extra_controls["max_pencil_width"]
        max_w_spin.setValue(88)
        self.assertEqual(dlg._applied.max_pencil_width, 88)
        self.assertTrue(max_w_spin._settings_label.font().bold())

        shift_combo = dlg.extra_controls["pencil_shift_mode"]
        shift_combo.setCurrentIndex(shift_combo.findData(2))
        self.assertEqual(dlg._applied.pencil_shift_mode, 2)

        smooth_chk = dlg.extra_controls["pencil_smooth_handwriting"]
        smooth_chk.setChecked(False)
        self.assertFalse(dlg._applied.pencil_smooth_handwriting)
        self.assertTrue(smooth_chk.font().bold())

        hl_combo = dlg.extra_controls["highlighter_default_mode"]
        hl_combo.setCurrentIndex(hl_combo.findData(1))
        self.assertEqual(dlg._applied.highlighter_default_mode, 1)


if __name__ == "__main__":
    unittest.main()
