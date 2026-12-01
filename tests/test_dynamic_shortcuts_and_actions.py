"""Synthetic key events, registration mocks and isolated settings editor tests."""
from __future__ import annotations

from dataclasses import replace
import unittest
from unittest.mock import Mock, patch

from PySide6.QtCore import QEvent, Qt
from PySide6.QtGui import QKeyEvent
from PySide6.QtWidgets import QApplication, QMessageBox
from shiboken6 import isValid

from core.builtin_shortcuts import (
    builtin_shortcut_key, match_builtin_shortcut, parse_builtin_shortcuts,
    serialize_builtin_shortcuts,
)
from core.custom_actions import (
    CustomAction, dispatch_custom_action, parse_custom_actions, serialize_custom_actions,
)
from core.hotkeys import Hotkey, HotkeyManager
from ui.settings_panel import SettingsDialog
from ui.shortcut_editor import BuiltinShortcutsEditor, ShortcutKeyEdit
from utils.settings import Settings


class DynamicShortcutTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.widgets = []
        self.action = CustomAction("test", "直接复制选区", "Ctrl+F8", "screenshot", "copy")

    def tearDown(self):
        for widget in self.widgets:
            if isValid(widget):
                widget.close()
                widget.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def test_legacy_defaults_and_dynamic_model_round_trip(self):
        settings = Settings()
        self.assertEqual((settings.capture_hotkey, settings.pin_hotkey, settings.translate_hotkey), ("F1", "F3", ""))
        config = serialize_custom_actions([self.action])
        self.assertEqual(parse_custom_actions(config), (self.action,))
        configured = replace(settings, global_shortcut_actions=config, translate_hotkey="Ctrl+Shift+F6")
        configured.validate()
        callback = Mock()
        self.assertTrue(dispatch_custom_action(self.action.token, configured, {"screenshot": callback}))
        callback.assert_called_once_with("copy")
        self.assertFalse(dispatch_custom_action(self.action.token, replace(configured, shortcuts_disabled=True), {}))
        with self.assertRaises(ValueError):
            parse_custom_actions(serialize_custom_actions([replace(self.action, command="cmd.exe")]))

    def test_native_registration_conflicts_leave_last_good_bindings_untouched(self):
        api = Mock()
        api.RegisterHotKey.return_value = True
        manager = HotkeyManager(self.app)
        with patch("core.hotkeys.user32", api):
            try:
                settings = Settings(
                    global_shortcut_actions=serialize_custom_actions([self.action]),
                    translate_hotkey="F4",
                )
                status = manager.configure_settings(settings)
                self.assertEqual(list(status), ["capture", "pin", "translate", self.action.token])
                self.assertEqual(len(manager.registered), 4)
                before = manager.registered.copy()
                conflicting = replace(self.action, shortcut="F1")
                with self.assertRaisesRegex(ValueError, "冲突"):
                    manager.configure("F1", "F3", actions=serialize_custom_actions([conflicting]))
                self.assertEqual(manager.registered, before)
                api.UnregisterHotKey.assert_not_called()
                for text in ("Esc", "Ctrl+Escape", "Shift+Esc"):
                    with self.assertRaises(ValueError):
                        Hotkey.parse(text)
                focus = Mock()
                custom_id = next(i for i, action in before.items() if action == self.action.token)
                with patch.object(self.app, "focusWidget", return_value=focus):
                    manager.dispatch_registered(custom_id)
                focus.accept_registered_hotkey.assert_called_once_with("Ctrl+F8")
            finally:
                manager.shutdown()

    def test_builtin_contexts_keypad_aliases_and_reserved_escape(self):
        no_mod = Qt.KeyboardModifier.NoModifier
        ctrl = Qt.KeyboardModifier.ControlModifier
        settings = Settings()
        self.assertEqual(match_builtin_shortcut("capture", Qt.Key.Key_Escape, no_mod, settings), "capture.close")
        self.assertEqual(match_builtin_shortcut("capture", Qt.Key.Key_C, ctrl, settings), "capture.copy")
        self.assertEqual(match_builtin_shortcut("pin", Qt.Key.Key_C, ctrl, settings), "pin.copy")
        self.assertEqual(match_builtin_shortcut("capture", Qt.Key.Key_Enter, no_mod, settings), "capture.confirm")
        isolated = replace(settings, shortcuts_mix_keypad=False)
        self.assertIsNone(match_builtin_shortcut("capture", Qt.Key.Key_Enter, no_mod, isolated))
        self.assertEqual(
            match_builtin_shortcut("capture", Qt.Key.Key_Exclam, Qt.KeyboardModifier.ShiftModifier, settings),
            "marks.geometry",
        )
        for bindings in ({"capture.close": ""}, {"capture.copy": "Esc"}, {"marks.undo": "Ctrl+Y"}):
            with self.assertRaises(ValueError):
                parse_builtin_shortcuts(serialize_builtin_shortcuts(bindings))

    def test_conflict_confirmation_clear_and_restore_are_atomic(self):
        editor = BuiltinShortcutsEditor("")
        self.widgets.append(editor)
        changes = []
        editor.valueChanged.connect(lambda: changes.append(editor.value()))
        with patch("ui.shortcut_editor.QMessageBox.question", return_value=QMessageBox.StandardButton.Cancel):
            self.assertFalse(editor.update_binding("marks.undo", "Ctrl+Y"))
        self.assertFalse(changes)
        with patch("ui.shortcut_editor.QMessageBox.question", return_value=QMessageBox.StandardButton.Yes):
            self.assertTrue(editor.update_binding("marks.undo", "Ctrl+Y"))
        modified = Settings(builtin_shortcut_overrides=editor.value())
        self.assertEqual(builtin_shortcut_key("marks.redo", modified), "")
        self.assertEqual(builtin_shortcut_key("marks.undo", modified), "Ctrl+Y")
        self.assertEqual(len(changes), 1)
        editor.restore_defaults()
        self.assertEqual(editor.value(), "")
        self.assertEqual(builtin_shortcut_key("marks.redo", Settings()), "Ctrl+Y")

    def test_settings_bindings_record_and_restore_without_mutating_legacy_values(self):
        dialog = SettingsDialog(
            Settings(), has_hdr_display=False, is_admin=False, dev_mode=False,
        )
        self.widgets.append(dialog)
        actions = dialog.extra_controls["global_shortcut_actions"]
        builtins = dialog.extra_controls["builtin_shortcut_overrides"]
        self.assertTrue(actions._commit([self.action]))
        self.assertTrue(builtins.update_binding("capture.copy", "Alt+I"))
        candidate = dialog.candidate()
        candidate.validate()
        self.assertEqual(parse_custom_actions(candidate.global_shortcut_actions), (self.action,))
        self.assertEqual(builtin_shortcut_key("capture.copy", candidate), "Alt+I")
        self.assertEqual((candidate.capture_hotkey, candidate.pin_hotkey), ("F1", "F3"))
        dialog.load_settings(Settings())
        self.assertEqual(actions.value(), "")
        self.assertEqual(builtins.value(), "")

    def test_key_recording_captures_one_combination_and_reports_reserved_keys(self):
        entry = ShortcutKeyEdit("F1", global_key=True)
        self.widgets.append(entry)
        rejected = []
        entry.rejected.connect(rejected.append)
        entry.keyPressEvent(QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.assertTrue(rejected)
        self.assertEqual(entry.text(), "F1")
        entry.keyPressEvent(QKeyEvent(
            QEvent.Type.KeyPress, Qt.Key.Key_X, Qt.KeyboardModifier.ControlModifier,
        ))
        self.assertEqual(entry.text(), "Ctrl+X")
