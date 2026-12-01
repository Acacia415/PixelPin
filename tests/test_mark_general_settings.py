"""Tests for Mark general settings (ledger items #73, #79, #80, #83)."""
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
from PySide6.QtGui import QColor, QImage, QMouseEvent, QPixmap, QWheelEvent
from PySide6.QtWidgets import QApplication

from core.annotations import (
    ANNOTATION_COLORS,
    AnnotationStyle,
    GeometryAnnotation,
    load_mark_state,
    reset_mark_state,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class MarkGeneralSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="mark-general-")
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

    def _make_session(
        self,
        settings: Settings | None = None,
        *,
        with_selection: PixelRect | None = PixelRect(80, 80, 240, 160),
        history_areas: tuple[PixelRect, ...] = (),
        fill: str = "#1e293b",
    ) -> tuple[CaptureSession, object]:
        prefs = settings or Settings()
        screen = self.app.primaryScreen()
        geo = screen.geometry()
        rect = PixelRect(0, 0, geo.width(), geo.height())
        logical = PixelRect(geo.x(), geo.y(), geo.width(), geo.height())
        img = QImage(geo.size(), QImage.Format.Format_ARGB32)
        img.fill(QColor(fill))
        frame = ScreenFrame(ScreenMapping("synthetic", rect, logical, 1.0), img, "synthetic")
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            sess = CaptureSession(
                self.app,
                [frame],
                10_000_000,
                preferences=prefs,
                history_areas=history_areas,
            )
        sess.selection = with_selection
        sess.show()
        sess.timer.stop()
        if with_selection is not None:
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
        self.assertIs(defaults_json["mark_same_color_for_all"], True)
        self.assertIs(defaults_json["mark_remember_last_tool_screenshot"], False)
        self.assertIs(defaults_json["mark_limit_to_selection"], True)
        self.assertIs(defaults_json["mark_disable_wheel_adjust"], False)

        s = Settings()
        s.validate()
        for field in (
            "mark_same_color_for_all",
            "mark_remember_last_tool_screenshot",
            "mark_limit_to_selection",
            "mark_disable_wheel_adjust",
        ):
            with self.assertRaises(ValueError):
                replace(s, **{field: 1}).validate()

        custom = replace(
            s,
            mark_same_color_for_all=False,
            mark_remember_last_tool_screenshot=True,
            mark_limit_to_selection=False,
            mark_disable_wheel_adjust=True,
        )
        exported = self.root / "mark-general-profile.json"
        export_settings(custom, exported)
        imported = import_settings(exported, Settings())
        self.assertEqual(imported, custom)

    def test_same_color_vs_per_tool_independent_colors_persisted(self):
        # 1. Shared color mode (default True): changing color on geometry also applies to arrow & next session.
        s_shared = Settings(mark_same_color_for_all=True)
        sess1, _ = self._make_session(s_shared)
        sess1.set_active_tool("geometry")
        sess1.set_annotation_style(replace(sess1.annotation_style, color=ANNOTATION_COLORS[2]))
        sess1.set_active_tool("arrow")
        self.assertEqual(sess1.annotation_style.color, ANNOTATION_COLORS[2])
        sess1.cancel()

        sess2, _ = self._make_session(s_shared)
        sess2.set_active_tool("serial")
        self.assertEqual(sess2.annotation_style.color, ANNOTATION_COLORS[2])
        sess2.cancel()

        # 2. Per-tool color mode (False): geometry & arrow remember independent colors across switches & sessions.
        s_indep = Settings(mark_same_color_for_all=False)
        sess3, _ = self._make_session(s_indep)
        sess3.set_active_tool("geometry")
        sess3.set_annotation_style(replace(sess3.annotation_style, color=ANNOTATION_COLORS[1]))
        sess3.set_active_tool("arrow")
        sess3.set_annotation_style(replace(sess3.annotation_style, color=ANNOTATION_COLORS[4]))

        sess3.set_active_tool("geometry")
        self.assertEqual(sess3.annotation_style.color, ANNOTATION_COLORS[1])
        sess3.trigger_tool_shortcut(3)  # Shift+3 -> arrow
        self.assertEqual(sess3.annotation_style.color, ANNOTATION_COLORS[4])
        sess3.cancel()

        state = load_mark_state()
        self.assertEqual(state["tool_colors"]["geometry"], ANNOTATION_COLORS[1])
        self.assertEqual(state["tool_colors"]["arrow"], ANNOTATION_COLORS[4])

        sess4, _ = self._make_session(s_indep)
        sess4.set_active_tool("geometry")
        self.assertEqual(sess4.annotation_style.color, ANNOTATION_COLORS[1])
        sess4.set_active_tool("arrow")
        self.assertEqual(sess4.annotation_style.color, ANNOTATION_COLORS[4])

    def test_remember_last_tool_in_screenshot_on_new_selection(self):
        # Record "serial" as the last used tool in session 1
        sess1, _ = self._make_session(Settings(mark_remember_last_tool_screenshot=False))
        sess1.set_active_tool("serial")
        sess1.cancel()
        self.assertEqual(load_mark_state()["last_screenshot_tool"], "serial")

        # When setting is False (default), dragging a new selection leaves active_tool as None
        sess_off, win_off = self._make_session(
            Settings(mark_remember_last_tool_screenshot=False),
            with_selection=None,
        )
        self._send_mouse(win_off, QEvent.Type.MouseButtonPress, (50, 50))
        self._send_mouse(win_off, QEvent.Type.MouseMove, (220, 180))
        self._send_mouse(win_off, QEvent.Type.MouseButtonRelease, (220, 180))
        self.assertIsNotNone(sess_off.selection)
        self.assertIsNone(sess_off.active_tool)
        sess_off.cancel()

        # When setting is True, confirming a new selection automatically restores "serial" and expands SubBar!
        sess_on, win_on = self._make_session(
            Settings(mark_remember_last_tool_screenshot=True),
            with_selection=None,
        )
        self._send_mouse(win_on, QEvent.Type.MouseButtonPress, (60, 60))
        self._send_mouse(win_on, QEvent.Type.MouseMove, (240, 190))
        self._send_mouse(win_on, QEvent.Type.MouseButtonRelease, (240, 190))
        self.assertEqual(sess_on.active_tool, "serial")
        self.assertFalse(win_on.toolbar.subbar.isHidden())

        # If user manually turns off the tool, resizing the selection later must NOT re-force it on.
        sess_on.set_active_tool(None)
        self.assertIsNone(sess_on.active_tool)
        sess_on.select_screen()
        self.assertIsNone(sess_on.active_tool)

    def test_limit_content_to_selection_true_vs_false_and_expanded_export(self):
        # 1. Default True: dragging outside selection clamps to selection [80..319] x [80..239]
        sess_clamped, win_clamped = self._make_session(Settings(mark_limit_to_selection=True))
        sess_clamped.set_active_tool("geometry")
        sess_clamped.set_annotation_style(
            AnnotationStyle(color="#ef4444", geometry_shape="rect", geometry_filled=True, size_index=1)
        )
        self._send_mouse(win_clamped, QEvent.Type.MouseButtonPress, (260, 180))
        self._send_mouse(win_clamped, QEvent.Type.MouseMove, (420, 310))
        self._send_mouse(win_clamped, QEvent.Type.MouseButtonRelease, (420, 310))
        self.assertEqual(len(sess_clamped.annotations), 1)
        item_clamped = sess_clamped.annotations.items[0]
        self.assertIsInstance(item_clamped, GeometryAnnotation)
        self.assertEqual(item_clamped.rect, PixelRect(260, 180, 60, 60))
        sess_clamped.cancel()

        # 2. Limit False: annotation can start inside or outside selection and extend beyond selection!
        sess_free, win_free = self._make_session(
            Settings(mark_limit_to_selection=False),
            with_selection=PixelRect(80, 80, 200, 150),
            fill="#102030",
        )
        sess_free.set_active_tool("geometry")
        sess_free.set_annotation_style(
            AnnotationStyle(color="#ef4444", geometry_shape="rect", geometry_filled=True, size_index=1)
        )
        # Drag from inside selection (220, 160) to outside selection (380, 290)
        self._send_mouse(win_free, QEvent.Type.MouseButtonPress, (220, 160))
        self._send_mouse(win_free, QEvent.Type.MouseMove, (380, 290))
        self._send_mouse(win_free, QEvent.Type.MouseButtonRelease, (380, 290))
        self.assertEqual(len(sess_free.annotations), 1)
        item_free = sess_free.annotations.items[0]
        self.assertIsInstance(item_free, GeometryAnnotation)
        self.assertEqual(item_free.rect, PixelRect(220, 160, 161, 131))

        # Verify overlay renders the annotation outside selection onto offscreen pixmap without toolbar occlusion
        sess_free.set_toolbar_hidden("probe", True)
        overlay_grab = QPixmap(win_free.size())
        win_free.render(overlay_grab, QPoint(), win_free.rect(), win_free.RenderFlag.DrawWindowBackground)
        sess_free.set_toolbar_hidden("probe", False)
        outside_img = overlay_grab.toImage()
        self.assertEqual(outside_img.pixelColor(350, 260), QColor("#ef4444"))

        # Expand selection to (80, 80, 340, 240) -> previously out-of-selection annotation is now exported!
        sess_free.selection = PixelRect(80, 80, 340, 240)
        exported_list: list[QImage] = []
        sess_free.completed.connect(lambda img, sel, act: exported_list.append(img))
        sess_free.commit("copy")
        self.assertEqual(len(exported_list), 1)
        exported = exported_list[0]
        # Relative (350 - 80 = 270, 260 - 80 = 180) was outside initial 200x150 selection, now inside!
        self.assertEqual(exported.pixelColor(270, 180), QColor("#ef4444"))

    def test_wheel_adjusts_tool_size_unless_disabled(self):
        # 1. Default False: mouse wheel adjusts active tool size_index (0..2) without resizing selection!
        sess_ok, win_ok = self._make_session(Settings(mark_disable_wheel_adjust=False))
        orig_sel = sess_ok.selection
        sess_ok.set_active_tool("pencil")
        self.assertEqual(sess_ok.annotation_style.size_index, 1)

        wheel_up = QWheelEvent(
            QPointF(150, 150),
            QPointF(150, 150),
            QPoint(0, 0),
            QPoint(0, 120),
            Qt.MouseButton.NoButton,
            Qt.KeyboardModifier.NoModifier,
            Qt.ScrollPhase.NoScrollPhase,
            False,
        )
        with patch("ui.overlay.cursor_position", return_value=(150, 150)):
            self.app.sendEvent(win_ok, wheel_up)
        self.assertEqual(sess_ok.annotation_style.size_index, 2)
        self.assertEqual(sess_ok.selection, orig_sel)

        self.assertTrue(sess_ok.handle_wheel((150, 150), -120))
        self.assertTrue(sess_ok.handle_wheel((150, 150), -120))
        self.assertEqual(sess_ok.annotation_style.size_index, 0)
        self.assertFalse(sess_ok.handle_wheel((150, 150), -120))
        self.assertEqual(sess_ok.selection, orig_sel)
        sess_ok.cancel()

        # 2. Disabled True: wheel neither changes tool size_index nor resizes selection while tool is active.
        sess_dis, _ = self._make_session(Settings(mark_disable_wheel_adjust=True))
        orig_sel2 = sess_dis.selection
        sess_dis.set_active_tool("pencil")
        self.assertFalse(sess_dis.handle_wheel((150, 150), 120))
        self.assertEqual(sess_dis.annotation_style.size_index, 1)
        self.assertEqual(sess_dis.selection, orig_sel2)

    def test_settings_dialog_mark_general_controls_and_bold_highlight(self):
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dlg)
        nav_labels = [dlg.navigation.item(i).text() for i in range(dlg.navigation.count())]
        dlg.navigation.setCurrentRow(nav_labels.index("标注"))

        for key, expected_default in (
            ("mark_same_color_for_all", True),
            ("mark_remember_last_tool_screenshot", False),
            ("mark_limit_to_selection", True),
            ("mark_disable_wheel_adjust", False),
        ):
            ctrl = dlg.extra_controls[key]
            self.assertEqual(ctrl.isChecked(), expected_default)
            self.assertFalse(ctrl.font().bold())
            ctrl.setChecked(not expected_default)
            self.assertEqual(getattr(dlg._applied, key), not expected_default)
            self.assertTrue(ctrl.font().bold())


if __name__ == "__main__":
    unittest.main()
