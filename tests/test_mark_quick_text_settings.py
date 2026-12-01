"""Tests for Mark quick-rect, subtool memory & text wrap settings (ledger items #75, #81, #84, #99)."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, QPointF, Qt, Signal
from PySide6.QtGui import QColor, QImage, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.annotations import (
    QUICK_SET_MARK_CHOICES,
    TEXT_AUTO_WRAP_CHOICES,
    GeometryAnnotation,
    MosaicAnnotation,
    TextAnnotation,
    hit_test_annotation,
    layout_text_annotation_lines,
    load_mark_state,
    render_annotations_on_image,
    reset_mark_state,
)
from core.capture import ScreenFrame
from core.element_detector import ElementDetector
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from core.window_inventory import WindowCandidate
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class _StubDetector(QObject):
    changed = Signal(object)

    def __init__(self, target_rect: PixelRect | None) -> None:
        super().__init__()
        self.target_rect = target_rect
        self.mode = 2

    def begin_session(self, exclude=()) -> None:
        pass

    def request(self, point) -> None:
        pass

    def pause(self) -> None:
        pass

    def end_session(self) -> None:
        pass

    def query_rect_at(self, point) -> PixelRect | None:
        if self.target_rect is not None and self.target_rect.contains(point):
            return self.target_rect
        return None


class MarkQuickAndTextSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="mark-quick-text-")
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
        detector=None,
        selection: PixelRect = PixelRect(50, 50, 320, 240),
    ) -> tuple[CaptureSession, object]:
        prefs = settings or Settings()
        screen = self.app.primaryScreen()
        geo = screen.geometry()
        rect = PixelRect(0, 0, geo.width(), geo.height())
        logical = PixelRect(geo.x(), geo.y(), geo.width(), geo.height())
        img = QImage(geo.size(), QImage.Format.Format_ARGB32)
        img.fill(QColor("#1e293b"))
        frame = ScreenFrame(ScreenMapping("synthetic", rect, logical, 1.0), img, "synthetic")
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            sess = CaptureSession(
                self.app,
                [frame],
                10_000_000,
                detector=detector,
                preferences=prefs,
            )
        sess.selection = selection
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
    ) -> None:
        buttons = button if event_type != QEvent.Type.MouseButtonRelease else Qt.MouseButton.NoButton
        ev = QMouseEvent(event_type, QPointF(*point), QPointF(*point), button, buttons, Qt.KeyboardModifier.NoModifier)
        with patch("ui.overlay.cursor_position", return_value=(int(point[0]), int(point[1]))):
            self.app.sendEvent(window, ev)

    def test_defaults_validation_and_profile_roundtrip(self):
        defaults_json = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(defaults_json["quick_set_mark_rect"], 1)
        self.assertIs(defaults_json["mark_remember_toolbar_selection"], False)
        self.assertEqual(defaults_json["quick_mark_padding"], 0)
        self.assertEqual(defaults_json["text_auto_line_wrap"], 4)

        self.assertEqual([v for _, v in QUICK_SET_MARK_CHOICES], [0, 1])
        self.assertEqual([v for _, v in TEXT_AUTO_WRAP_CHOICES], [0, 3, 4])

        s = Settings()
        s.validate()
        with self.assertRaises(ValueError):
            replace(s, quick_set_mark_rect=2).validate()
        with self.assertRaises(ValueError):
            replace(s, mark_remember_toolbar_selection=1).validate()
        with self.assertRaises(ValueError):
            replace(s, quick_mark_padding=-1).validate()
        with self.assertRaises(ValueError):
            replace(s, quick_mark_padding=1000).validate()
        with self.assertRaises(ValueError):
            replace(s, text_auto_line_wrap=1).validate()

        custom = replace(
            s,
            quick_set_mark_rect=0,
            mark_remember_toolbar_selection=True,
            quick_mark_padding=12,
            text_auto_line_wrap=3,
        )
        exported = self.root / "mark-quick-text-profile.json"
        export_settings(custom, exported)
        imported = import_settings(exported, Settings())
        self.assertEqual(imported, custom)

    def test_element_detector_query_rect_at_and_right_click_quick_mark_with_padding(self):
        # 1. Verify ElementDetector.query_rect_at prefers leaf control when cached, else HWND candidate
        det = ElementDetector()
        det.active = True
        det.windows = [WindowCandidate(1001, PixelRect(20, 20, 400, 300), "TestWin")]
        self.assertEqual(det.query_rect_at((120, 120)), PixelRect(20, 20, 400, 300))
        det._cached_chain = (1001, [PixelRect(90, 90, 80, 40)], "UIA", 999999.0)
        self.assertEqual(det.query_rect_at((120, 110)), PixelRect(90, 90, 80, 40))
        det.end_session()

        # 2. Right-click with geometry tool + quick_set_mark_rect=1 + quick_mark_padding=6 creates padded rect!
        stub = _StubDetector(PixelRect(100, 100, 80, 50))
        sess, win = self._make_session(
            Settings(quick_set_mark_rect=1, quick_mark_padding=6),
            detector=stub,
        )
        sess.set_active_tool("geometry")
        sess.set_annotation_style(replace(sess.annotation_style, geometry_shape="ellipse"))
        self._send_mouse(win, QEvent.Type.MouseButtonPress, (120, 120), button=Qt.MouseButton.RightButton)
        self._send_mouse(win, QEvent.Type.MouseButtonRelease, (120, 120), button=Qt.MouseButton.RightButton)
        self.assertTrue(sess.active)
        self.assertEqual(len(sess.annotations), 1)
        geo_item = sess.annotations.items[0]
        self.assertIsInstance(geo_item, GeometryAnnotation)
        self.assertEqual(geo_item.shape, "ellipse")
        self.assertEqual(geo_item.rect, PixelRect(94, 94, 92, 62))

        # Also works for region mosaic and intersects to selection boundary [50..370] x [50..290]
        stub.target_rect = PixelRect(48, 60, 100, 40)
        sess.set_active_tool("mosaic")
        sess.set_annotation_style(replace(sess.annotation_style, mosaic_draw_mode="rect"))
        self._send_mouse(win, QEvent.Type.MouseButtonPress, (80, 75), button=Qt.MouseButton.RightButton)
        self._send_mouse(win, QEvent.Type.MouseButtonRelease, (80, 75), button=Qt.MouseButton.RightButton)
        self.assertEqual(len(sess.annotations), 2)
        mos_item = sess.annotations.items[1]
        self.assertIsInstance(mos_item, MosaicAnnotation)
        # (48-6=42, 60-6=54, 112, 52) intersected with (50, 50, 320, 240) -> (50, 54, 104, 52)
        self.assertEqual(mos_item.rect, PixelRect(50, 54, 104, 52))
        sess.cancel()

        # 3. When quick_set_mark_rect=0 (disabled), right-click neither creates mark nor accidentally exits capture.
        sess_off, win_off = self._make_session(
            Settings(quick_set_mark_rect=0, quick_mark_padding=6),
            detector=_StubDetector(PixelRect(100, 100, 80, 50)),
        )
        sess_off.set_active_tool("geometry")
        self._send_mouse(win_off, QEvent.Type.MouseButtonPress, (120, 120), button=Qt.MouseButton.RightButton)
        self.assertTrue(sess_off.active)
        self.assertEqual(len(sess_off.annotations), 0)
        sess_off.cancel()

    def test_remember_toolbar_subtool_selections_across_sessions(self):
        # 1. Default False: changing subtools does NOT carry over to a new session
        sess_off1, _ = self._make_session(Settings(mark_remember_toolbar_selection=False))
        sess_off1.set_annotation_style(
            replace(
                sess_off1.annotation_style,
                geometry_shape="ellipse",
                geometry_filled=True,
                pencil_mode="marker",
                arrow_mode="line",
                mosaic_mode="blur",
                mosaic_draw_mode="brush",
            )
        )
        sess_off1.cancel()

        sess_off2, _ = self._make_session(Settings(mark_remember_toolbar_selection=False))
        self.assertEqual(sess_off2.annotation_style.geometry_shape, "rect")
        self.assertFalse(sess_off2.annotation_style.geometry_filled)
        self.assertEqual(sess_off2.annotation_style.pencil_mode, "pencil")
        self.assertEqual(sess_off2.annotation_style.arrow_mode, "arrow")
        sess_off2.cancel()

        # 2. Enabled True: subtool choices persist to mark_state.json and restore in next session!
        s_on = Settings(mark_remember_toolbar_selection=True)
        sess_on1, _ = self._make_session(s_on)
        sess_on1.set_annotation_style(
            replace(
                sess_on1.annotation_style,
                geometry_shape="ellipse",
                geometry_filled=True,
                mosaic_mode="blur",
                mosaic_draw_mode="ellipse",
            )
        )
        sess_on1.trigger_tool_shortcut(2)  # Shift+2 -> arrow_mode="line"
        sess_on1.trigger_tool_shortcut(6)  # Shift+6 -> pencil_mode="marker"
        sess_on1.cancel()

        saved_sub = load_mark_state()["subtool_selections"]
        self.assertEqual(saved_sub["geometry_shape"], "ellipse")
        self.assertEqual(saved_sub["arrow_mode"], "line")
        self.assertEqual(saved_sub["pencil_mode"], "marker")

        sess_on2, _ = self._make_session(s_on)
        self.assertEqual(sess_on2.annotation_style.geometry_shape, "ellipse")
        self.assertTrue(sess_on2.annotation_style.geometry_filled)
        self.assertEqual(sess_on2.annotation_style.pencil_mode, "marker")
        self.assertEqual(sess_on2.annotation_style.arrow_mode, "line")
        self.assertEqual(sess_on2.annotation_style.mosaic_mode, "blur")
        self.assertEqual(sess_on2.annotation_style.mosaic_draw_mode, "ellipse")

    def test_text_auto_line_wrap_modes_0_3_4_and_overlay_commit(self):
        sample = "Alpha BetaGammaDeltaEpsilon"
        # Mode 0 (No Wrapping): single line regardless of max_width
        t_nowrap = TextAnnotation(pos=(10, 10), text=sample, color="#ef4444", font_size=20, wrap_mode=0, max_width=95)
        lines_0, _, h_0 = layout_text_annotation_lines(t_nowrap)
        self.assertEqual(len(lines_0), 1)

        # Mode 4 (Word Boundary or Anywhere): breaks cleanly after "Alpha " before "BetaGamma..."
        t_word = TextAnnotation(pos=(10, 10), text=sample, color="#ef4444", font_size=20, wrap_mode=4, max_width=115)
        lines_4, _, h_4 = layout_text_annotation_lines(t_word)
        self.assertGreater(len(lines_4), 1)
        self.assertGreater(h_4, h_0)
        self.assertTrue(lines_4[0].rstrip() == "Alpha")

        # Mode 3 (Anywhere Wrapping): packs part of "Beta..." onto line 1 before breaking mid-word!
        t_any = TextAnnotation(pos=(10, 10), text=sample, color="#ef4444", font_size=20, wrap_mode=3, max_width=115)
        lines_3, _, _ = layout_text_annotation_lines(t_any)
        self.assertGreater(len(lines_3), 1)
        self.assertGreater(len(lines_3[0].rstrip()), len("Alpha"))

        # Verify hit_test & rendering on wrapped multi-line item
        self.assertTrue(hit_test_annotation(t_word, (15, int(10 + h_4 - 4)), radius=4.0))
        base = QImage(200, 140, QImage.Format.Format_ARGB32)
        base.fill(QColor("#111827"))
        rendered = render_annotations_on_image(base, PixelRect(0, 0, 200, 140), (t_word,))
        lower_line_pixels = sum(
            1
            for x in range(10, 130)
            for y in range(int(10 + h_0 + 2), min(139, int(10 + h_4)))
            if rendered.pixelColor(x, y) != QColor("#111827")
        )
        self.assertGreater(lower_line_pixels, 15)

        # Verify CaptureSession.commit_text_editor populates wrap_mode & max_width from selection right edge
        sess, win = self._make_session(
            Settings(text_auto_line_wrap=4),
            selection=PixelRect(50, 50, 200, 150),
        )
        sess.set_active_tool("text")
        self._send_mouse(win, QEvent.Type.MouseButtonPress, (120, 80))
        self.assertIsNotNone(sess.text_editor)
        sess.text_editor.setText(sample)
        self.assertTrue(sess.commit_text_editor())
        committed = sess.annotations.items[0]
        self.assertIsInstance(committed, TextAnnotation)
        self.assertEqual(committed.wrap_mode, 4)
        self.assertEqual(committed.max_width, 250 - 120 - 4)

    def test_settings_dialog_mark_quick_and_text_controls(self):
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dlg)
        nav_labels = [dlg.navigation.item(i).text() for i in range(dlg.navigation.count())]
        dlg.navigation.setCurrentRow(nav_labels.index("标注"))

        quick_combo = dlg.extra_controls["quick_set_mark_rect"]
        quick_combo.setCurrentIndex(quick_combo.findData(0))
        self.assertEqual(dlg._applied.quick_set_mark_rect, 0)
        self.assertTrue(quick_combo._settings_label.font().bold())

        rem_sub = dlg.extra_controls["mark_remember_toolbar_selection"]
        rem_sub.setChecked(True)
        self.assertTrue(dlg._applied.mark_remember_toolbar_selection)
        self.assertTrue(rem_sub.font().bold())

        pad_spin = dlg.extra_controls["quick_mark_padding"]
        pad_spin.setValue(15)
        self.assertEqual(dlg._applied.quick_mark_padding, 15)
        self.assertTrue(pad_spin._settings_label.font().bold())

        wrap_combo = dlg.extra_controls["text_auto_line_wrap"]
        wrap_combo.setCurrentIndex(wrap_combo.findData(3))
        self.assertEqual(dlg._applied.text_auto_line_wrap, 3)
        self.assertTrue(wrap_combo._settings_label.font().bold())


if __name__ == "__main__":
    unittest.main()
