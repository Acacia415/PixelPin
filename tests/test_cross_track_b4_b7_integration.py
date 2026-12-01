"""Cross-track integration tests for B4 (dynamic actions & built-in shortcuts) and B7 (pin groups & history center)."""
from __future__ import annotations

from dataclasses import replace
import os
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent
from PySide6.QtWidgets import QApplication

from core.builtin_shortcuts import serialize_builtin_shortcuts
from core.capture import ScreenFrame
from core.custom_actions import CustomAction, serialize_custom_actions
from core.geometry import PixelRect, ScreenMapping
from core.pin_groups import DEFAULT_PIN_GROUP
from main import Controller
from ui.color_picker import ModernColorDialog
from ui.image_edit_window import ImageEditWindow, _PaddingDialog
from ui.long_screenshot_window import LongScreenshotControlBar
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.theme import apply_theme
from utils.settings import Settings


class _StubSystemBackend:
    is_admin = False

    def sync_auto_run(self, *_args, **_kwargs):
        return None

    def sync_context_menu(self, *_args, **_kwargs):
        return None


class CrossTrackB4B7IntegrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp-agy"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="cross-b4-b7-")
        self.root = Path(self._tmp.name).resolve()
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env.start()
        self._user32_mock = Mock()
        self._user32_mock.RegisterHotKey.return_value = True
        self._u32_patch = patch("core.hotkeys.user32", self._user32_mock)
        self._u32_patch.start()
        self.controllers: list[Controller] = []
        self.sessions: list[CaptureSession] = []

    def tearDown(self):
        for s in self.sessions:
            s.dispose()
        for ctrl in self.controllers:
            ctrl.shutdown()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self._u32_patch.stop()
        self._env.stop()
        self._tmp.cleanup()

    def _make_controller(self, settings: Settings | None = None) -> Controller:
        cfg = settings or Settings(pin_confirmation_flags=0, pin_default_text_selectable=False)
        ctrl = Controller(
            self.app,
            cfg,
            archive_root=self.root,
            system_backend=_StubSystemBackend(),
            is_admin=False,
        )
        self.controllers.append(ctrl)
        return ctrl

    def test_controller_registers_custom_global_actions_and_tray_entries(self):
        act_copy = CustomAction("c_copy", "一键复制截图", "Ctrl+Shift+F7", "screenshot", "copy", enabled=True, show_in_tray=True)
        act_ocr = CustomAction("c_ocr", "快捷文字识别", "Ctrl+Shift+F8", "ocr", "", enabled=True, show_in_tray=False)
        cfg = Settings(
            global_shortcut_actions=serialize_custom_actions([act_copy, act_ocr]),
            pin_confirmation_flags=0,
            pin_default_text_selectable=False,
        )
        ctrl = self._make_controller(cfg)
        self.assertIn(act_copy.token, ctrl.hotkeys.status)
        self.assertIn(act_ocr.token, ctrl.hotkeys.status)
        self.assertEqual([a.text() for a in ctrl._custom_tray_actions], ["一键复制截图"])

        with patch.object(ctrl, "_start_capture") as mock_start:
            ctrl.hotkey(act_copy.token)
            mock_start.assert_called_once_with("copy")
            mock_start.reset_mock()
            ctrl.hotkey(act_ocr.token)
            mock_start.assert_called_once_with("ocr")

    def test_controller_pin_groups_visibility_restore_and_history_panel(self):
        ctrl = self._make_controller()
        self.assertIsNotNone(ctrl.pin_groups)
        self.assertTrue(ctrl.desktop_tools.more_panel._history_enabled)

        img1 = QImage(60, 40, QImage.Format.Format_ARGB32)
        img1.fill(QColor("#ef4444"))
        img2 = QImage(60, 40, QImage.Format.Format_ARGB32)
        img2.fill(QColor("#22c55e"))

        pin1 = ctrl.pin_image(img1)
        rec1 = ctrl._pin_records[pin1]
        self.assertEqual(ctrl.pin_groups.group_for(rec1.key), DEFAULT_PIN_GROUP)
        self.assertTrue(pin1.isVisible())

        # Create group "工作", switch to it -> pin1 hides automatically; pin2 in "工作" stays visible!
        work_grp = ctrl.pin_groups.create("工作")
        self.assertTrue(ctrl.handle_pin_group_token(f"pin_group_activate:{work_grp.key}"))
        self.assertFalse(pin1.isVisible())

        pin2 = ctrl.pin_image(img2)
        rec2 = ctrl._pin_records[pin2]
        self.assertEqual(ctrl.pin_groups.group_for(rec2.key), work_grp.key)
        self.assertTrue(pin2.isVisible())

        # Cycle back to default group -> pin1 visible, pin2 hidden
        self.assertTrue(ctrl.handle_pin_group_token("pin_group_next"))
        self.assertEqual(ctrl.pin_groups.active_group, DEFAULT_PIN_GROUP)
        self.assertTrue(pin1.isVisible())
        self.assertFalse(pin2.isVisible())

        # Close pin1 in default group, then restore_group_pin restores pin1 with same record key!
        pin1.close()
        self.assertNotIn(pin1, ctrl.pins)
        restored = ctrl.restore_group_pin()
        self.assertIsNotNone(restored)
        self.assertEqual(ctrl._pin_records[restored].key, rec1.key)

        # Open HistoryPanel via desktop_action("history_center") and verify discard signal closes live pin without history
        ctrl.desktop_action("history_center")
        self.assertIsNotNone(ctrl.history_panel)
        self.assertTrue(ctrl.history_panel.isVisible())
        ctrl._on_history_discarded_pins((rec1.key,))
        self.assertEqual(len([p for p in ctrl.pins if ctrl._pin_records[p].key == rec1.key]), 0)
        self.assertNotIn(rec1.key, [c.key for c in ctrl.closed_pins])

    def test_builtin_shortcut_overrides_apply_in_capture_overlay_and_pin_window(self):
        overrides = serialize_builtin_shortcuts(
            {
                "capture.copy": "Alt+I",
                "pin.mark_bar": "M",
            }
        )
        prefs = Settings(
            builtin_shortcut_overrides=overrides,
            pin_confirmation_flags=0,
            pin_default_text_selectable=False,
        )

        # 1) CaptureOverlay: old Ctrl+C no longer commits copy, Alt+I commits copy!
        geo = self.app.primaryScreen().geometry()
        bg = QImage(geo.size(), QImage.Format.Format_ARGB32)
        bg.fill(QColor("#1e293b"))
        mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, bg.width(), bg.height()),
            PixelRect(geo.x(), geo.y(), bg.width(), bg.height()),
            1.0,
        )
        with patch("ui.overlay.cursor_position", return_value=(100, 100)):
            sess = CaptureSession(
                self.app,
                [ScreenFrame(mapping, bg, "synthetic")],
                10_000_000,
                preferences=prefs,
            )
            self.sessions.append(sess)
            sess.selection = PixelRect(40, 40, 200, 150)
            sess.show()
            sess.timer.stop()
            self.app.processEvents()

        completed: list[str] = []
        sess.completed.connect(lambda _img, _sel, act: completed.append(act))
        win = sess.windows[0]
        self.app.sendEvent(win, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_C, Qt.KeyboardModifier.ControlModifier))
        self.assertEqual(completed, [])
        self.app.sendEvent(win, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_I, Qt.KeyboardModifier.AltModifier))
        self.assertEqual(completed, ["copy"])

        # 2) PinWindow: custom "M" toggles markup bar!
        p_img = QImage(120, 90, QImage.Format.Format_ARGB32)
        p_img.fill(QColor("#ffffff"))
        pin = PinWindow(p_img, PixelRect(50, 50, 120, 90), preferences=prefs)
        pin.show()
        self.app.processEvents()
        try:
            self.assertFalse(pin.is_markup_bar_visible())
            self.app.sendEvent(pin, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_M, Qt.KeyboardModifier.NoModifier))
            self.assertTrue(pin.is_markup_bar_visible())
        finally:
            pin.close()
            pin.deleteLater()

    def test_selection_completed_tolerates_minimal_stub_without_interactive_helper(self):
        img = QImage(40, 30, QImage.Format.Format_ARGB32)
        img.fill(QColor("#3388ff"))
        copied = Mock()
        stub = SimpleNamespace(
            session=None,
            last_image=None,
            last_selection=None,
            settings=Settings(capture_pin_copy=False, save_auto_enabled=False),
            _capture_variables={},
            _last_capture_mappings=[],
            clipboard_images=SimpleNamespace(copy_image=copied),
            pin_image=Mock(),
        )
        Controller.selection_completed(stub, img, PixelRect(0, 0, 40, 30), "pin")
        copied.assert_not_called()
        stub.pin_image.assert_called_once()

    def test_builtin_shortcut_overrides_apply_in_long_shot_and_image_editor_and_padding_color_dialog(self):
        from PySide6.QtWidgets import QColorDialog

        overrides = serialize_builtin_shortcuts(
            {
                "long.copy": "Alt+K",
                "long.auto_scroll": "F6",
                "editor.copy": "Alt+J",
                "marks.undo": "Alt+Z",
            }
        )
        prefs = Settings(
            builtin_shortcut_overrides=overrides,
            long_shot_respond_shortcuts=True,
            color_dialog_style=1,
        )
        sample = QImage(80, 60, QImage.Format.Format_ARGB32)
        sample.fill(QColor("#3388ff"))

        # 1) LongScreenshotControlBar: old Ctrl+C ignored, F6 toggles auto_scroll, Alt+K finishes copy
        bar = LongScreenshotControlBar(
            PixelRect(0, 0, 80, 60),
            prefs,
            lambda _r: sample,
            initial_frame=sample,
            use_async_worker=False,
        )
        long_actions: list[str] = []
        bar.completed.connect(lambda _img, act: long_actions.append(act))
        try:
            self.assertFalse(bar._auto_scroll)
            self.app.sendEvent(bar, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_F6, Qt.KeyboardModifier.NoModifier))
            self.assertTrue(bar._auto_scroll)
            self.app.sendEvent(bar, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_C, Qt.KeyboardModifier.ControlModifier))
            self.assertEqual(long_actions, [])
            self.app.sendEvent(bar, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_K, Qt.KeyboardModifier.AltModifier))
            self.assertEqual(long_actions, ["copy"])
        finally:
            bar.close_session()

        # 2) ImageEditWindow: custom marks.undo (Alt+Z) and editor.copy (Alt+J) work; old Ctrl+Z / Ctrl+C suppressed
        editor = ImageEditWindow(sample, prefs)
        edit_actions: list[str] = []
        editor.action_triggered.connect(lambda _img, act: edit_actions.append(act))
        try:
            editor.rotate_current(clockwise=True)
            self.assertEqual((editor.current_image.width(), editor.current_image.height()), (60, 80))
            self.app.sendEvent(editor, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Z, Qt.KeyboardModifier.ControlModifier))
            self.assertEqual((editor.current_image.width(), editor.current_image.height()), (60, 80))
            self.app.sendEvent(editor, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Z, Qt.KeyboardModifier.AltModifier))
            self.assertEqual((editor.current_image.width(), editor.current_image.height()), (80, 60))

            # Padding dialog color picker honors color_dialog_style (1=ModernColorDialog, 0=QColorDialog non-native)
            pad_modern = _PaddingDialog(editor.current_image, prefs.max_capture_pixels, editor)
            dlg_modern = pad_modern._create_color_dialog(QColor("#ffffff"))
            self.assertIsInstance(dlg_modern, ModernColorDialog)
            dlg_modern.deleteLater()
            pad_modern.deleteLater()

            editor_classic = ImageEditWindow(sample, replace(prefs, color_dialog_style=0))
            pad_classic = _PaddingDialog(editor_classic.current_image, prefs.max_capture_pixels, editor_classic)
            dlg_classic = pad_classic._create_color_dialog(QColor("#ffffff"))
            self.assertIsInstance(dlg_classic, QColorDialog)
            self.assertTrue(bool(dlg_classic.options() & QColorDialog.ColorDialogOption.DontUseNativeDialog))
            dlg_classic.deleteLater()
            pad_classic.deleteLater()
            editor_classic.close()
            editor_classic.deleteLater()

            self.app.sendEvent(editor, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_C, Qt.KeyboardModifier.ControlModifier))
            self.assertEqual(edit_actions, [])
            self.app.sendEvent(editor, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_J, Qt.KeyboardModifier.AltModifier))
            self.assertEqual(edit_actions, ["copy_close"])
        finally:
            editor.close()
            editor.deleteLater()


if __name__ == "__main__":
    unittest.main()
