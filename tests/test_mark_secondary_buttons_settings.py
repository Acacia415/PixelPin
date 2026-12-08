"""Offline tests for `MarkSecondaryEditing` (#74) & `AdjustmentMarkButtons` (#82)."""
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
from PySide6.QtGui import QColor, QImage, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.annotations import (
    DEFAULT_MARK_TOOLBAR_BUTTONS,
    TOOL_SLOTS,
    GeometryAnnotation,
    LineAnnotation,
    TextAnnotation,
    can_secondary_edit_annotation,
    compute_rect_corner_control_points,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from ui.mark_buttons_dialog import MarkButtonsEditorDialog
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class MarkSecondaryAndButtonsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="mark-sec-btn-")
        self.root = Path(self._tmp.name).resolve()
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env.start()
        self.sessions: list[CaptureSession] = []
        self.dialogs: list = []

    def tearDown(self):
        for s in self.sessions:
            s.dispose()
        for dlg in self.dialogs:
            if hasattr(dlg, "close_for_shutdown"):
                dlg.close_for_shutdown()
            else:
                dlg.close()
            dlg.deleteLater()
        self.app.processEvents()
        self._env.stop()
        self._tmp.cleanup()

    def _make_session(self, preferences: Settings | None = None):
        prefs = preferences or Settings()
        geometry = self.app.primaryScreen().geometry()
        image = QImage(geometry.size(), QImage.Format.Format_ARGB32)
        image.fill(QColor("#1e293b"))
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
            session.selection = PixelRect(40, 40, 480, 340)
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
        self.assertEqual(defaults_json["mark_secondary_editing"], 1)
        self.assertEqual(defaults_json["mark_toolbar_buttons"], DEFAULT_MARK_TOOLBAR_BUTTONS)

        s = Settings()
        self.assertEqual(s.mark_secondary_editing, 1)
        self.assertEqual(s.mark_toolbar_buttons, DEFAULT_MARK_TOOLBAR_BUTTONS)
        s.validate()

        # Empty string (all moved to recycle bin) is valid
        replace(s, mark_toolbar_buttons="").validate()

        for invalid in (
            {"mark_secondary_editing": -1},
            {"mark_secondary_editing": 3},  # 3 does not exist in PixPin 0x140023c80 (0, 1, 2, 4)
            {"mark_secondary_editing": 5},
            {"mark_secondary_editing": True},
            {"mark_toolbar_buttons": "geometry,unknown_tool"},
            {"mark_toolbar_buttons": "geometry,geometry"},
            {"mark_toolbar_buttons": "geometry,,pencil"},
            {"mark_toolbar_buttons": 123},
        ):
            with self.assertRaises(ValueError):
                replace(s, **invalid).validate()

        exported = self.root / "mark_sec_profile.json"
        custom = replace(s, mark_secondary_editing=4, mark_toolbar_buttons="text,arrow,geometry")
        export_settings(custom, exported)
        restored = import_settings(exported, s)
        self.assertEqual(restored.mark_secondary_editing, 4)
        self.assertEqual(restored.mark_toolbar_buttons, "text,arrow,geometry")

    def test_pure_secondary_editing_gate_truth_table(self):
        rect_item = GeometryAnnotation(shape="rect", rect=PixelRect(50, 50, 100, 80), color="#ef4444", stroke_width=4)
        text_item = TextAnnotation(pos=(80, 80), text="Hello", color="#ef4444", font_size=20)

        # Mode 2: Completely Disable -> always False even when newly created
        self.assertFalse(can_secondary_edit_annotation(2, rect_item, is_current_unblurred=True))
        self.assertFalse(can_secondary_edit_annotation(2, text_item, is_current_unblurred=True))

        # Mode 0: Disable -> True while unblurred, False once blurred
        self.assertTrue(can_secondary_edit_annotation(0, rect_item, is_current_unblurred=True))
        self.assertFalse(can_secondary_edit_annotation(0, rect_item, is_current_unblurred=False))
        self.assertFalse(can_secondary_edit_annotation(0, text_item, is_current_unblurred=False))

        # Mode 4: Only Text Annotation Available -> blurred rect False, blurred text True
        self.assertTrue(can_secondary_edit_annotation(4, rect_item, is_current_unblurred=True))
        self.assertFalse(can_secondary_edit_annotation(4, rect_item, is_current_unblurred=False))
        self.assertTrue(can_secondary_edit_annotation(4, text_item, is_current_unblurred=False))

        # Mode 1: Enable -> all True
        self.assertTrue(can_secondary_edit_annotation(1, rect_item, is_current_unblurred=False))
        self.assertTrue(can_secondary_edit_annotation(1, text_item, is_current_unblurred=False))

    def test_secondary_editing_modes_in_capture_session(self):
        # 1) Mode 2 (Completely Disable): clears focus immediately after drawing
        s2, w2 = self._make_session(Settings(mark_secondary_editing=2))
        s2.set_active_tool("geometry")
        self._send_mouse(w2, QEvent.Type.MouseButtonPress, (80, 80))
        self._send_mouse(w2, QEvent.Type.MouseMove, (200, 180))
        self._send_mouse(w2, QEvent.Type.MouseButtonRelease, (200, 180))
        self.assertEqual(len(s2.annotations.items), 1)
        self.assertIsNone(s2.focused_rect_annotation())

        s2.set_active_tool("arrow")
        self._send_mouse(w2, QEvent.Type.MouseButtonPress, (90, 220))
        self._send_mouse(w2, QEvent.Type.MouseMove, (240, 220))
        self._send_mouse(w2, QEvent.Type.MouseButtonRelease, (240, 220))
        self.assertIsNone(s2.focused_arrow_annotation())
        self.assertFalse(s2.edit_arrow_comment_at((160, 220), owner=w2))

        # 2) Mode 0 (Disable): newly drawn rect keeps focus & corner handles, but once blurred cannot be re-focused
        s0, w0 = self._make_session(Settings(mark_secondary_editing=0))
        s0.set_active_tool("geometry")
        self._send_mouse(w0, QEvent.Type.MouseButtonPress, (70, 70))
        self._send_mouse(w0, QEvent.Type.MouseMove, (190, 160))
        self._send_mouse(w0, QEvent.Type.MouseButtonRelease, (190, 160))
        self.assertEqual(s0._focused_geometry_index, 0)
        tl_pt = compute_rect_corner_control_points(s0.annotations.items[0].rect, 0.0)[0]
        self.assertTrue(s0.hit_focused_corner_control_point((round(tl_pt[0]), round(tl_pt[1]))))

        # Draw second rect -> first rect blurs
        self._send_mouse(w0, QEvent.Type.MouseButtonPress, (230, 70))
        self._send_mouse(w0, QEvent.Type.MouseMove, (350, 160))
        self._send_mouse(w0, QEvent.Type.MouseButtonRelease, (350, 160))
        self.assertEqual(s0._focused_geometry_index, 1)

        # Alt-clicking the blurred rectangle keeps it locked under mode 0.
        alt = Qt.KeyboardModifier.AltModifier
        self._send_mouse(w0, QEvent.Type.MouseButtonPress, (70, 110), modifiers=alt)
        self._send_mouse(w0, QEvent.Type.MouseButtonRelease, (70, 110), modifiers=alt)
        self.assertIsNone(s0._focused_geometry_index)

        # 3) Mode 4 (Only Text Annotation Available): blurred text re-edits, blurred arrow does not
        s4, w4 = self._make_session(Settings(mark_secondary_editing=4))
        s4.set_active_tool("text")
        self._send_mouse(w4, QEvent.Type.MouseButtonPress, (100, 100))
        self.assertIsNotNone(s4.text_editor)
        s4.text_editor.setText("初始文字")
        s4.commit_text_editor()
        self.assertEqual(len(s4.annotations.items), 1)

        # Switch to arrow & draw an arrow (blurs text), then switch back to text (blurs arrow)
        s4.set_active_tool("arrow")
        self._send_mouse(w4, QEvent.Type.MouseButtonPress, (100, 220))
        self._send_mouse(w4, QEvent.Type.MouseMove, (260, 220))
        self._send_mouse(w4, QEvent.Type.MouseButtonRelease, (260, 220))
        s4.set_active_tool("text")
        self.assertFalse(s4.edit_arrow_comment_at((180, 220), owner=w4))

        # Click existing blurred text -> opens inline editor prefilled with "初始文字" and updates in place!
        self._send_mouse(w4, QEvent.Type.MouseButtonPress, (115, 110))
        self.assertIsNotNone(s4.text_editor)
        self.assertEqual(s4.text_editor.text(), "初始文字")
        s4.text_editor.setText("更新后文字")
        s4.commit_text_editor()
        self.assertEqual(len(s4.annotations.items), 2)
        self.assertEqual(s4.annotations.items[0].text, "更新后文字")

        # 4) Mode 1 (Enable): blurred rect & blurred text both re-editable; clearing text deletes it
        s1, w1 = self._make_session(Settings(mark_secondary_editing=1))
        s1.set_active_tool("geometry")
        self._send_mouse(w1, QEvent.Type.MouseButtonPress, (70, 70))
        self._send_mouse(w1, QEvent.Type.MouseMove, (190, 160))
        self._send_mouse(w1, QEvent.Type.MouseButtonRelease, (190, 160))
        s1.set_active_tool("text")
        self._send_mouse(w1, QEvent.Type.MouseButtonPress, (240, 100))
        s1.text_editor.setText("待删除")
        s1.commit_text_editor()

        # Alt-click the blurred rectangle while the drawing tool is selected.
        s1.set_active_tool("geometry")
        self._send_mouse(w1, QEvent.Type.MouseButtonPress, (70, 110), modifiers=alt)
        self._send_mouse(w1, QEvent.Type.MouseButtonRelease, (70, 110), modifiers=alt)
        self.assertEqual(s1._focused_geometry_index, 0)

        # Re-open text & clear to empty -> deletes text item cleanly
        s1.set_active_tool("text")
        self._send_mouse(w1, QEvent.Type.MouseButtonPress, (250, 110))
        self.assertIsNotNone(s1.text_editor)
        s1.text_editor.setText("   ")
        s1.commit_text_editor()
        self.assertEqual(len(s1.annotations.items), 1)
        self.assertIsInstance(s1.annotations.items[0], GeometryAnnotation)

    def test_mark_buttons_editor_dialog_and_toolbar_slot_filtering(self):
        editor = MarkButtonsEditorDialog(DEFAULT_MARK_TOOLBAR_BUTTONS)
        self.dialogs.append(editor)
        self.assertEqual(editor.active_slots(), TOOL_SLOTS)
        self.assertEqual(editor.recycled_slots(), ())

        editor.hide_slot("mosaic")
        editor.hide_slot("eraser")
        editor.move_slot("text", -2)  # move "text" earlier
        self.assertEqual(editor.active_slots(), ("geometry", "text", "pencil", "arrow", "serial", "spotlight"))
        self.assertEqual(editor.recycled_slots(), ("mosaic", "eraser"))

        # Verify CaptureSession & CaptureToolbar respect custom order & hidden slots
        session, window = self._make_session(Settings(mark_toolbar_buttons=editor.value()))
        self.assertEqual(window.toolbar.visible_tool_slots, ("geometry", "text", "pencil", "arrow", "serial", "spotlight"))
        self.assertTrue(window.toolbar.tool_buttons["mosaic"].isHidden())
        self.assertTrue(window.toolbar.tool_buttons["eraser"].isHidden())
        self.assertFalse(window.toolbar.tool_buttons["text"].isHidden())

        # Shortcut for hidden tool (Shift+7 -> mosaic) is ignored; visible tool (Shift+8 -> text) works
        self.assertFalse(session.trigger_tool_shortcut(7))
        self.assertTrue(session.trigger_tool_shortcut(8))
        self.assertEqual(session.active_tool, "text")

        # Hiding currently active tool deselects it cleanly
        session.set_mark_toolbar_buttons("geometry,arrow")
        self.assertIsNone(session.active_tool)
        self.assertEqual(window.toolbar.visible_tool_slots, ("geometry", "arrow"))

        # Hiding all tools hides first divider cleanly
        session.set_mark_toolbar_buttons("")
        self.assertEqual(window.toolbar.visible_tool_slots, ())
        self.assertTrue(window.toolbar._main_dividers[0].isHidden())

        # Restore defaults in editor brings back all 7 slots
        editor.restore_defaults()
        self.assertEqual(editor.active_slots(), TOOL_SLOTS)

    def test_settings_dialog_exposes_secondary_editing_and_mark_buttons_controls(self):
        dlg = SettingsDialog(Settings())
        self.dialogs.append(dlg)
        sec_combo = dlg.extra_controls["mark_secondary_editing"]
        btn_cfg = dlg.extra_controls["mark_toolbar_buttons"]
        self.assertEqual(sec_combo.currentData(), 1)
        self.assertEqual(btn_cfg.value(), DEFAULT_MARK_TOOLBAR_BUTTONS)

        emitted: list[Settings] = []
        dlg.settings_changed.connect(emitted.append)
        sec_combo.setCurrentIndex(sec_combo.findData(4))
        popup = btn_cfg.open_editor()
        self.dialogs.append(popup)
        popup.hide_slot("serial")
        self.assertTrue(emitted)
        self.assertEqual(emitted[-1].mark_secondary_editing, 4)
        self.assertNotIn("serial", emitted[-1].mark_toolbar_buttons)


if __name__ == "__main__":
    unittest.main()
