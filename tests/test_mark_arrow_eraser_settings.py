"""Tests for Mark Arrow & Eraser settings (#96, #97, #100)."""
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
    AnnotationStyle,
    EraserRectAnnotation,
    GeometryAnnotation,
    LineAnnotation,
    arrow_comment_rect,
    compute_arrow_mid_control_point,
    paint_arrow_curve_handle,
    paint_eraser_rect_handles,
    render_annotations_on_image,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class MarkArrowEraserSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="mark-arrow-ers-")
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
        self.assertIs(defaults_json["arrow_disable_double_click_comment"], False)
        self.assertIs(defaults_json["arrow_disable_curve_control_point"], False)
        self.assertIs(defaults_json["eraser_re_editing"], False)

        s = Settings()
        s.validate()
        for bad_kwargs in (
            {"arrow_disable_double_click_comment": 1},
            {"arrow_disable_curve_control_point": "false"},
            {"eraser_re_editing": 0},
        ):
            with self.assertRaises(ValueError):
                replace(s, **bad_kwargs).validate()

        custom = replace(
            s,
            arrow_disable_double_click_comment=True,
            arrow_disable_curve_control_point=True,
            eraser_re_editing=True,
        )
        out = self.root / "mark-arrow-ers-profile.json"
        export_settings(custom, out)
        restored = import_settings(out, Settings())
        self.assertEqual(restored, custom)

    def test_double_click_arrow_comment_enabled_vs_disabled(self):
        # 1) Enabled by default (False): double-clicking finished arrow opens inline comment editor & renders tail text
        session, window = self._make_session(
            Settings(arrow_disable_double_click_comment=False),
            fill="#0f172a",
        )
        session.set_active_tool("arrow")
        session.set_annotation_style(AnnotationStyle(color="#ef4444", arrow_mode="arrow", size_index=1))
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (160, 160))
        self._send_mouse(window, QEvent.Type.MouseMove, (300, 160))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (300, 160))
        self.assertEqual(len(session.annotations.items), 1)

        # Double-click on the arrow shaft at (220, 160)
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (220, 160))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (220, 160))
        self._send_mouse(window, QEvent.Type.MouseButtonDblClick, (220, 160))
        self.assertIsNotNone(session.text_editor)
        session.text_editor.setText("重点说明")
        enter_ev = QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Return, Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(session.text_editor, enter_ev)
        self.assertIsNone(session.text_editor)
        arrow_with_comment = session.annotations.items[0]
        self.assertIsInstance(arrow_with_comment, LineAnnotation)
        self.assertEqual(arrow_with_comment.comment, "重点说明")

        c_box = arrow_comment_rect(arrow_with_comment)
        self.assertFalse(c_box.isEmpty())
        base = QImage(420, 300, QImage.Format.Format_ARGB32)
        base.fill(QColor("#0f172a"))
        rendered = render_annotations_on_image(base, PixelRect(40, 40, 420, 300), (arrow_with_comment,))
        rx0 = max(0, int(c_box.left()) - 40)
        rx1 = min(419, int(c_box.right()) - 40)
        ry0 = max(0, int(c_box.top()) - 40)
        ry1 = min(299, int(c_box.bottom()) - 40)
        red_comment_pixels = sum(
            1
            for x in range(rx0, rx1)
            for y in range(ry0, ry1)
            if rendered.pixelColor(x, y).red() > 150
        )
        self.assertGreater(red_comment_pixels, 15)

        # 2) Disabled (True): double-clicking finished arrow does NOT open comment editor
        sess_off, win_off = self._make_session(Settings(arrow_disable_double_click_comment=True))
        sess_off.set_active_tool("arrow")
        self._send_mouse(win_off, QEvent.Type.MouseButtonPress, (160, 160))
        self._send_mouse(win_off, QEvent.Type.MouseMove, (300, 160))
        self._send_mouse(win_off, QEvent.Type.MouseButtonRelease, (300, 160))
        self._send_mouse(win_off, QEvent.Type.MouseButtonDblClick, (220, 160))
        self.assertIsNone(sess_off.text_editor)
        self.assertFalse(sess_off.active)

    def test_arrow_curve_control_point_drag_right_click_reset_and_hide_option(self):
        # 1) Curve control point visible by default -> drag midpoint upward -> curve bends -> right-click resets straight
        session, window = self._make_session(
            Settings(arrow_disable_curve_control_point=False),
            fill="#000000",
        )
        session.set_active_tool("arrow")
        session.set_annotation_style(AnnotationStyle(color="#22c55e", arrow_mode="arrow", size_index=1))
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (100, 200))
        self._send_mouse(window, QEvent.Type.MouseMove, (300, 200))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (300, 200))

        arrow = session.annotations.items[0]
        self.assertEqual(compute_arrow_mid_control_point(arrow), (200.0, 200.0))

        # Drag midpoint (200, 200) upward to (200, 120)
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (200, 200))
        self._send_mouse(window, QEvent.Type.MouseMove, (200, 120))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (200, 120))
        curved = session.annotations.items[0]
        self.assertEqual(curved.mid_control_point, (200, 120))

        # Verify curve actually passes through (200, 120) and leaves straight midpoint (200, 200) dark
        blank = QImage(420, 300, QImage.Format.Format_ARGB32)
        blank.fill(QColor("#000000"))
        img_curved = render_annotations_on_image(blank, PixelRect(40, 40, 420, 300), (curved,))
        self.assertGreater(img_curved.pixelColor(200 - 40, 120 - 40).green(), 150)
        self.assertEqual(img_curved.pixelColor(200 - 40, 200 - 40), QColor("#000000"))

        # Right-click on the curved control point (200, 120) resets MidCtrlPoint to None without closing session!
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (200, 120), button=Qt.MouseButton.RightButton)
        self.assertTrue(session.active)
        self.assertIsNone(session.annotations.items[0].mid_control_point)

        # 2) Hide curve control points (True): handle helper returns False and dragging midpoint starts new arrow instead
        dummy = QImage(80, 80, QImage.Format.Format_ARGB32)
        p = QPainter(dummy)
        self.assertFalse(paint_arrow_curve_handle(p, curved, disable_curve_point=True, visible=True))
        self.assertTrue(paint_arrow_curve_handle(p, curved, disable_curve_point=False, visible=True))
        p.end()

        sess_hide, win_hide = self._make_session(Settings(arrow_disable_curve_control_point=True))
        sess_hide.set_active_tool("arrow")
        self._send_mouse(win_hide, QEvent.Type.MouseButtonPress, (100, 200))
        self._send_mouse(win_hide, QEvent.Type.MouseMove, (300, 200))
        self._send_mouse(win_hide, QEvent.Type.MouseButtonRelease, (300, 200))
        self.assertIsNone(sess_hide.hit_arrow_curve_control_point((200, 200)))

    def test_rectangular_eraser_destination_out_and_secondary_editing(self):
        # 1) eraser_re_editing=True: draw filled red rect -> rect eraser over left half -> reveals #1e293b background -> drag eraser to right half!
        session, window = self._make_session(
            Settings(eraser_re_editing=True),
            fill="#1e293b",
        )
        session.set_active_tool("geometry")
        session.set_annotation_style(
            AnnotationStyle(color="#ef4444", geometry_shape="rect", geometry_filled=True, size_index=1)
        )
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (100, 100))
        self._send_mouse(window, QEvent.Type.MouseMove, (300, 200))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (300, 200))

        session.set_active_tool("eraser")
        window.toolbar.subbar.btn_eraser_rect.click()
        self.assertEqual(session.annotation_style.eraser_mode, "rect")

        # Erase left half (95..200, 95..205)
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (95, 95))
        self._send_mouse(window, QEvent.Type.MouseMove, (200, 205))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (200, 205))
        self.assertEqual(len(session.annotations.items), 2)
        self.assertIsInstance(session.annotations.items[1], EraserRectAnnotation)
        self.assertIsNotNone(session.focused_eraser_annotation())

        base = QImage(420, 300, QImage.Format.Format_ARGB32)
        base.fill(QColor("#1e293b"))
        sel = PixelRect(40, 40, 420, 300)
        img1 = render_annotations_on_image(base, sel, session.annotations.items)
        # Left side (150-40=110, 150-40=110) erased back to #1e293b; Right side (250-40=210, 150-40=110) still red!
        self.assertEqual(img1.pixelColor(110, 110), QColor("#1e293b"))
        self.assertEqual(img1.pixelColor(210, 110), QColor("#ef4444"))

        # Drag the rectangular eraser rightward by +105 px so it covers the right half instead!
        self._send_mouse(window, QEvent.Type.MouseButtonPress, (150, 150))
        self._send_mouse(window, QEvent.Type.MouseMove, (255, 150))
        self._send_mouse(window, QEvent.Type.MouseButtonRelease, (255, 150))
        self.assertEqual(len(session.annotations.items), 2)
        img2 = render_annotations_on_image(base, sel, session.annotations.items)
        # Now left side re-appears red, right side is erased to #1e293b!
        self.assertEqual(img2.pixelColor(110, 110), QColor("#ef4444"))
        self.assertEqual(img2.pixelColor(210, 110), QColor("#1e293b"))

        # Verify handle painter gates on re_editing_enabled
        dummy = QImage(300, 300, QImage.Format.Format_ARGB32)
        p = QPainter(dummy)
        self.assertEqual(paint_eraser_rect_handles(p, session.annotations.items[1], re_editing_enabled=True, visible=True), 4)
        self.assertEqual(paint_eraser_rect_handles(p, session.annotations.items[1], re_editing_enabled=False, visible=True), 0)
        p.end()

        # 2) eraser_re_editing=False: rectangular eraser is NOT focusable/re-editable
        sess_off, win_off = self._make_session(Settings(eraser_re_editing=False))
        sess_off.set_active_tool("eraser")
        win_off.toolbar.subbar.btn_eraser_rect.click()
        self._send_mouse(win_off, QEvent.Type.MouseButtonPress, (100, 100))
        self._send_mouse(win_off, QEvent.Type.MouseMove, (200, 200))
        self._send_mouse(win_off, QEvent.Type.MouseButtonRelease, (200, 200))
        self.assertIsNone(sess_off.focused_eraser_annotation())
        self.assertIsNone(sess_off.hit_eraser_re_edit((150, 150)))

    def test_settings_dialog_arrow_and_eraser_checkboxes(self):
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dlg)
        nav_labels = [dlg.navigation.item(i).text() for i in range(dlg.navigation.count())]
        dlg.navigation.setCurrentRow(nav_labels.index("标注"))

        cb_comment = dlg.extra_controls["arrow_disable_double_click_comment"]
        cb_curve = dlg.extra_controls["arrow_disable_curve_control_point"]
        cb_eraser = dlg.extra_controls["eraser_re_editing"]
        for cb in (cb_comment, cb_curve, cb_eraser):
            self.assertFalse(cb.isChecked())
            self.assertFalse(cb.font().bold())

        cb_comment.setChecked(True)
        cb_curve.setChecked(True)
        cb_eraser.setChecked(True)
        self.app.processEvents()

        self.assertTrue(dlg._applied.arrow_disable_double_click_comment)
        self.assertTrue(dlg._applied.arrow_disable_curve_control_point)
        self.assertTrue(dlg._applied.eraser_re_editing)
        for cb in (cb_comment, cb_curve, cb_eraser):
            self.assertTrue(cb.font().bold())


if __name__ == "__main__":
    unittest.main()
