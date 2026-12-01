"""Tests for custom screenshot presets, 'Start' in-session semantics, and persistent aspect-ratio lock."""
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QTimer, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.presets import CapturePreset, PresetStore, auto_preset_title, default_presets
from core.selection import resize_rect
from ui.overlay import CaptureSession
from ui.selection_info import AddPresetDialog, ManagePresetsDialog, PresetMessageDialog, SelectionEditor
from ui.theme import apply_theme
from utils.settings import data_directory


class PresetModelAndStorageTests(unittest.TestCase):
    def setUp(self):
        root = data_directory().parent / "work"
        root.mkdir(parents=True, exist_ok=True)
        self.temporary = tempfile.TemporaryDirectory(dir=root, prefix="preset-store-test-")
        assert Path(self.temporary.name).resolve().is_relative_to(root.resolve())

    def tearDown(self):
        self.temporary.cleanup()

    def test_default_presets_match_verified_chinese_builtins(self):
        presets = default_presets()
        self.assertEqual(
            [(p.title, p.width, p.height, p.description, p.size_enabled, p.position_enabled, p.lock_ratio, p.builtin)
             for p in presets],
            [
                ("小红书笔记", 1080, 1440, "3:4", True, False, False, True),
                ("短视频", 1080, 1920, "9:16", True, False, False, True),
                ("公众号首图", 900, 383, "2.35:1", True, False, False, True),
                ("B站视频封面", 1146, 717, "", True, False, False, True),
                ("电商主图", 800, 800, "1:1", True, False, False, True),
            ],
        )

    def test_auto_title_and_validation_rules(self):
        self.assertEqual(auto_preset_title(True, 800, 600, False, 10, 20), "800x600")
        self.assertEqual(auto_preset_title(False, 800, 600, True, -120, 45), "-120,45")
        self.assertEqual(auto_preset_title(True, 800, 600, True, 100, 200), "100,200 800x600")
        with self.assertRaises(ValueError):
            auto_preset_title(False, 800, 600, False, 0, 0)
        with self.assertRaises(ValueError):
            CapturePreset(title="无效", size_enabled=False, position_enabled=False)

        auto_both = CapturePreset(title="  ", size_enabled=True, width=640, height=360, position_enabled=True, x=12, y=34)
        self.assertEqual(auto_both.title, "12,34 640x360")

    def test_store_refuses_c_drive_and_persists_atomically_on_d(self):
        with self.assertRaises(ValueError):
            PresetStore(r"C:\Temp\pixelpin-presets.json").load()

        target = Path(self.temporary.name) / "presets.json"
        store = PresetStore(target)
        self.assertEqual(store.storage_path().drive.upper(), "D:")
        self.assertFalse(target.exists())
        self.assertEqual(len(store.load()), 5)

        added = CapturePreset(title="", description="16:9", size_enabled=True, width=1280, height=720, lock_ratio=True)
        saved = store.add_preset(added)
        self.assertEqual(len(saved), 6)
        self.assertEqual(saved[-1].title, "1280x720")
        self.assertTrue(target.exists())
        self.assertFalse(target.with_suffix(".json.tmp").exists())

        # Corrupt/empty entries with neither size nor position are ignored on load.
        raw = json.loads(target.read_text(encoding="utf-8"))
        raw.append({"title": "空条目", "size_enabled": False, "position_enabled": False})
        target.write_text(json.dumps(raw, ensure_ascii=False), encoding="utf-8")
        reloaded = store.load()
        self.assertEqual(len(reloaded), 6)

        after_delete = store.delete_at(0)
        self.assertEqual(len(after_delete), 5)
        self.assertNotEqual(after_delete[0].title, "小红书笔记")

        restored = store.restore_defaults()
        self.assertEqual([item.title for item in restored], [item.title for item in default_presets()])


class LockedAspectRatioSelectionTests(unittest.TestCase):
    def test_resize_rect_keeps_aspect_ratio_across_corners_and_edges(self):
        bounds = PixelRect(0, 0, 1920, 1080)
        rect = PixelRect(200, 200, 200, 100)

        # Corner expand and shrink
        self.assertEqual(resize_rect(rect, "se", 100, 10, bounds, aspect_ratio=2.0), PixelRect(200, 200, 300, 150))
        self.assertEqual(resize_rect(rect, "se", -100, 0, bounds, aspect_ratio=2.0), PixelRect(200, 200, 100, 50))
        self.assertEqual(resize_rect(rect, "nw", -80, -10, bounds, aspect_ratio=2.0), PixelRect(120, 160, 280, 140))

        # Edge expand centers orthogonal axis while anchoring opposite edge
        east = resize_rect(rect, "e", 100, 0, bounds, aspect_ratio=2.0)
        self.assertEqual((east.x, east.width, east.height), (200, 300, 150))
        self.assertEqual(east.y, 175)

        south = resize_rect(rect, "s", 0, 50, bounds, aspect_ratio=2.0)
        self.assertEqual((south.y, south.width, south.height), (200, 300, 150))
        self.assertEqual(south.x, 150)

        # Clamping near desktop boundary keeps valid positive dimensions inside bounds
        clamped = resize_rect(rect, "se", 3000, 3000, bounds, aspect_ratio=2.0)
        self.assertLessEqual(clamped.right, bounds.right)
        self.assertLessEqual(clamped.bottom, bounds.bottom)
        self.assertAlmostEqual(clamped.width / clamped.height, 2.0, places=2)


class CustomCapturePresetUITests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        root = data_directory().parent / "work"
        root.mkdir(parents=True, exist_ok=True)
        self.temporary = tempfile.TemporaryDirectory(dir=root, prefix="preset-ui-test-")
        assert Path(self.temporary.name).resolve().is_relative_to(root.resolve())
        self.store = PresetStore(Path(self.temporary.name) / "presets.json")
        self.sessions = []
        self.dialogs = []

    def tearDown(self):
        for dialog in self.dialogs:
            dialog.close()
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.temporary.cleanup()

    def session(self, physical=None, last_selection=None):
        geometry = self.app.primaryScreen().geometry()
        physical = physical or PixelRect(0, 0, max(2560, geometry.width()), max(1600, geometry.height()))
        mapping = ScreenMapping(
            "synthetic",
            physical,
            PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height()),
            physical.width / geometry.width(),
        )
        image = QImage(physical.width, physical.height, QImage.Format.Format_RGB32)
        image.fill(QColor("#234567"))
        with patch("ui.overlay.cursor_position", return_value=(physical.x + 120, physical.y + 120)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(mapping, image, "synthetic")],
                20_000_000,
                last_selection=last_selection,
                preset_store=self.store,
            )
        self.sessions.append(session)
        return session

    def test_preset_menu_structure_and_size_only_preset_preserves_origin(self):
        session_no_history = self.session()
        session_no_history.selection = PixelRect(300, 120, 400, 250)
        session_no_history.edit_measurements(session_no_history.windows[0])
        editor = session_no_history.measurement_editor
        menu = editor.build_preset_menu()
        labels = [a.text() for a in menu.actions() if not a.isSeparator()]
        self.assertEqual(labels[:2], ["添加到预设列表...", "管理预设列表..."])
        self.assertEqual(len(labels), 7)
        self.assertTrue(labels[2].startswith("小红书笔记"))

        # Selecting a preset fills the form without closing the dialog
        menu.actions()[3].trigger()  # index 0=add, 1=manage, 2=separator, 3=小红书笔记
        self.assertIs(session_no_history.measurement_editor, editor)
        self.assertEqual(editor.preset_button.text(), "小红书笔记")
        self.assertTrue(editor.size_enabled.isChecked())
        self.assertFalse(editor.position_enabled.isChecked())
        self.assertEqual((editor.width_input.value(), editor.height_input.value()), (1080, 1440))

        # Manual tweak resets dropdown text back to "预设..."
        editor.width_input.setValue(1000)
        self.assertEqual(editor.preset_button.text(), "预设...")

        # Re-select preset and click "开始": preserves original X=300, Y=120 and updates size to 1080x1440
        menu.actions()[3].trigger()
        editor.accept()
        self.assertEqual(session_no_history.selection, PixelRect(300, 120, 1080, 1440))
        self.assertIsNone(session_no_history.locked_aspect_ratio)

    def test_last_selection_and_persistent_ratio_lock_in_capture_session(self):
        last_rect = PixelRect(180, 220, 500, 300)
        session = self.session(last_selection=last_rect)
        session.selection = PixelRect(50, 60, 200, 100)
        session.edit_measurements(session.windows[0])
        editor = session.measurement_editor
        menu = editor.build_preset_menu()
        self.assertEqual(menu.actions()[0].text(), "上次截图区域")
        menu.actions()[0].trigger()
        self.assertEqual(editor.preset_button.text(), "上次截图区域")
        self.assertEqual(editor.requested_rect(), last_rect)

        # Turn on aspect ratio lock at 400x200 (2:1) and click "开始"
        editor.width_input.setValue(400)
        editor.height_input.setValue(200)
        editor.lock_ratio.setChecked(True)
        editor.accept()
        self.assertEqual(session.selection, PixelRect(180, 220, 400, 200))
        self.assertAlmostEqual(session.locked_aspect_ratio, 2.0)

        # Subsequent handle drag on SE corner keeps 2:1 aspect ratio
        se_point = (180 + 399, 220 + 199)
        session.begin_drag(se_point)
        session.update_drag((se_point[0] + 120, se_point[1] + 10))
        session.end_drag((se_point[0] + 120, se_point[1] + 10))
        self.assertEqual(session.selection, PixelRect(180, 220, 520, 260))

        # Reopening editor reflects active lock_ratio; cancelling keeps lock; turning it off unlocks
        session.edit_measurements(session.windows[0])
        self.assertTrue(session.measurement_editor.lock_ratio.isChecked())
        session.measurement_editor.reject()
        self.assertAlmostEqual(session.locked_aspect_ratio, 2.0)

        session.edit_measurements(session.windows[0])
        session.measurement_editor.lock_ratio.setChecked(False)
        session.measurement_editor.accept()
        self.assertIsNone(session.locked_aspect_ratio)

        # Free resize now changes width independently of height
        se_point = (session.selection.right - 1, session.selection.bottom - 1)
        session.begin_drag(se_point)
        session.end_drag((se_point[0] + 50, se_point[1]))
        self.assertEqual((session.selection.width, session.selection.height), (570, 260))

    def test_add_manage_restore_presets_and_subdialog_escape_isolation(self):
        session = self.session()
        session.selection = PixelRect(100, 150, 640, 360)
        session.edit_measurements(session.windows[0])
        editor = session.measurement_editor

        # 1. Saving with both switches off is rejected with warning dialog
        editor.size_enabled.setChecked(False)
        editor.position_enabled.setChecked(False)
        QTimer.singleShot(0, lambda: next(
            w for w in self.app.topLevelWidgets() if isinstance(w, PresetMessageDialog)
        ).accept())
        self.assertIsNone(editor.prompt_add_preset())
        self.assertIn("至少启用", editor.last_warning)
        self.assertEqual(len(self.store.load()), 5)

        # 2. Esc inside AddPresetDialog closes ONLY the subdialog, not SelectionEditor or CaptureSession
        editor.size_enabled.setChecked(True)
        add_dialog = AddPresetDialog(editor.current_preset_kwargs(), parent=editor)
        self.dialogs.append(add_dialog)
        add_dialog.show()
        self.app.sendEvent(add_dialog, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.assertEqual(add_dialog.result(), AddPresetDialog.DialogCode.Rejected)
        self.assertTrue(session.active)
        self.assertIs(session.measurement_editor, editor)

        # 3. Adding preset with blank title uses auto WxH title and persists to D drive
        def accept_blank_title():
            dlg = next(w for w in self.app.topLevelWidgets() if isinstance(w, AddPresetDialog) and w.isVisible())
            dlg.title_input.setText("")
            dlg.description_input.setText("16:9")
            dlg.accept()

        QTimer.singleShot(0, accept_blank_title)
        created = editor.prompt_add_preset()
        self.assertIsNotNone(created)
        self.assertEqual(created.title, "640x360")
        self.assertEqual(editor.preset_button.text(), "640x360")
        self.assertEqual(len(self.store.load()), 6)

        # 4. Esc inside ManagePresetsDialog closes ONLY ManagePresetsDialog
        manage_dialog = ManagePresetsDialog(self.store, parent=editor)
        self.dialogs.append(manage_dialog)
        manage_dialog.show()
        self.assertEqual(manage_dialog.list_widget.count(), 6)
        manage_dialog.list_widget.setCurrentRow(5)
        manage_dialog.delete_selected()
        self.assertEqual(manage_dialog.list_widget.count(), 5)

        # Delete one more and then restore defaults via confirmation dialog
        manage_dialog.list_widget.setCurrentRow(0)
        manage_dialog.delete_selected()
        self.assertEqual(len(self.store.load()), 4)
        QTimer.singleShot(0, lambda: next(
            w for w in self.app.topLevelWidgets() if isinstance(w, PresetMessageDialog) and w.isVisible()
        ).accept())
        self.assertTrue(manage_dialog.confirm_restore_defaults())
        self.assertEqual(len(self.store.load()), 5)

        self.app.sendEvent(manage_dialog, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.assertEqual(manage_dialog.result(), ManagePresetsDialog.DialogCode.Rejected)
        self.assertTrue(session.active)
        self.assertIs(session.measurement_editor, editor)

        # 5. Esc on SelectionEditor itself still exits the entire capture session immediately
        self.app.sendEvent(editor, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.assertFalse(session.active)


if __name__ == "__main__":
    unittest.main()
