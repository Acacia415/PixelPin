"""Tests for Screenshot AdjustmentFunctionButtons (#30) & DisplaySecondaryButton (#31)."""
from __future__ import annotations

import os

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

from shiboken6 import isValid
from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QContextMenuEvent, QImage, QMouseEvent
from PySide6.QtWidgets import QApplication, QComboBox, QStyle, QStyleOptionComboBox, QWidget

from core.capture import ScreenFrame
from core.capture_function_buttons import (
    CAPTURE_FUNCTION_ACTIONS,
    DEFAULT_CAPTURE_FUNCTION_BUTTONS,
    FunctionButtonVisibility,
    format_capture_function_buttons,
    parse_capture_function_buttons,
    partition_capture_function_buttons,
)
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.capture_toolbar import CaptureToolbar
from ui.function_buttons_dialog import FunctionButtonsEditorDialog
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class CaptureFunctionButtonsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        root = Path(__file__).resolve().parents[1] / "work"
        self.temp = tempfile.TemporaryDirectory(dir=root, prefix="capture-fn-buttons-")
        self.env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env_patch.start()
        self.widgets: list = []
        self.sessions: list[CaptureSession] = []

        geo = self.app.primaryScreen().geometry()
        self.image = QImage(geo.size(), QImage.Format.Format_ARGB32)
        self.image.fill(QColor("#234567"))
        self.mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, self.image.width(), self.image.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        for widget in self.widgets:
            if isValid(widget):
                widget.close()
                widget.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env_patch.stop()
        self.temp.cleanup()

    def _make_session(self, **pref_overrides) -> CaptureSession:
        prefs = Settings(**pref_overrides)
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image, "synthetic")],
                10_000_000,
                preferences=prefs,
            )
        self.sessions.append(session)
        session.selection = PixelRect(40, 40, 200, 140)
        session.show()
        session.timer.stop()
        session.show_selection_tools()
        self.app.processEvents()
        return session

    def _click_button(self, btn) -> None:
        pt = QPointF(btn.rect().center())
        gp = QPointF(btn.mapToGlobal(btn.rect().center()))
        press = QMouseEvent(
            QEvent.Type.MouseButtonPress,
            pt,
            gp,
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        release = QMouseEvent(
            QEvent.Type.MouseButtonRelease,
            pt,
            gp,
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.NoButton,
            Qt.KeyboardModifier.NoModifier,
        )
        self.app.sendEvent(btn, press)
        self.app.sendEvent(btn, release)

    def _open_editor_from(self, widget, point=None) -> None:
        if point is None:
            point = widget.rect().center()
        event = QContextMenuEvent(
            QContextMenuEvent.Reason.Mouse, point, widget.mapToGlobal(point),
        )
        self.app.sendEvent(widget, event)

    def test_defaults_strict_validation_and_partitioning(self):
        defaults = Settings()
        self.assertEqual(defaults.capture_function_buttons, DEFAULT_CAPTURE_FUNCTION_BUTTONS)
        self.assertTrue(defaults.capture_display_secondary_buttons)
        defaults.validate()

        always, more, hidden = partition_capture_function_buttons(DEFAULT_CAPTURE_FUNCTION_BUTTONS)
        self.assertEqual(always, ("translate", "long_shot", "record", "pin", "save", "cancel", "copy"))
        self.assertEqual(more, ("ocr", "ocr_doc", "ocr_table", "quick_save", "latex_ocr", "win_pin"))
        self.assertEqual(hidden, ("print", "image_edit"))

        # Missing actions in partial config get appended with default visibility
        partial_parsed = parse_capture_function_buttons("copy:0,pin:2", strict=True)
        self.assertEqual(len(partial_parsed), len(CAPTURE_FUNCTION_ACTIONS))
        self.assertEqual(partial_parsed[0], ("copy", 0))
        self.assertEqual(partial_parsed[1], ("pin", 2))

        # Invalid tokens fail strict validation
        for bad in ("", "unknown_btn:0", "copy:9", "copy:0,copy:1", "copy", "copy:abc"):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                parse_capture_function_buttons(bad, strict=True)
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                Settings(capture_function_buttons=bad).validate()

        # Profile export / import roundtrip
        profile_path = Path(self.temp.name) / "fn_buttons_profile.json"
        custom = Settings(
            capture_function_buttons="copy:0,ocr:0,pin:1,save:2,translate:2,cancel:0,quick_save:1",
            capture_display_secondary_buttons=False,
        )
        export_settings(custom, profile_path)
        restored = import_settings(profile_path, Settings())
        self.assertEqual(restored.capture_function_buttons, custom.capture_function_buttons)
        self.assertFalse(restored.capture_display_secondary_buttons)

    def test_editor_visibility_dropdown_fits_every_label_at_default_and_larger_fonts(self):
        editor = FunctionButtonsEditorDialog()
        self.widgets.append(editor)
        editor.show()
        for font_px in (14, 22):
            with self.subTest(font_px=font_px):
                if font_px != 14:
                    editor.setStyleSheet(
                        editor.styleSheet().replace("font-size:14px", f"font-size:{font_px}px")
                    )
                    editor.move_action("copy", -1)
                self.app.processEvents()
                row = editor._row_widgets[0]
                combo = row.combo
                option = QStyleOptionComboBox()
                combo.initStyleOption(option)
                text_rect = combo.style().subControlRect(
                    QStyle.ComplexControl.CC_ComboBox,
                    option,
                    QStyle.SubControl.SC_ComboBoxEditField,
                    combo,
                )
                longest_label = max(
                    combo.fontMetrics().horizontalAdvance(combo.itemText(i)) for i in range(combo.count())
                )
                self.assertGreaterEqual(text_rect.width(), longest_label)
                self.assertLessEqual(row.width(), editor._rows_view.viewport().width())

    def test_editor_dialog_reordering_visibility_dropdown_and_restore_defaults(self):
        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.widgets.append(dialog)
        cfg_btn = dialog.extra_controls["capture_function_buttons"]
        sec_chk = dialog.extra_controls["capture_display_secondary_buttons"]
        self.assertTrue(sec_chk.isChecked())

        editor: FunctionButtonsEditorDialog = cfg_btn.open_editor()
        self.widgets.append(editor)
        self.assertFalse(editor.restore_button.isEnabled())
        original_rows = {row.action: row for row in editor._row_widgets}

        # Move 'ocr' to top and switch it to Always Show (0)
        self.assertTrue(editor.move_action("ocr", -len(editor.entries())))
        self.assertEqual(editor.entries()[0][0], "ocr")
        self.assertIs(editor._row_widgets[0], original_rows["ocr"])
        ocr_row = editor.findChild(QWidget, "ActionItemWidget_ocr")
        ocr_combo = ocr_row.findChild(QComboBox, "VisibilityCombo")
        ocr_combo.setCurrentIndex(ocr_combo.findData(int(FunctionButtonVisibility.ALWAYS_SHOW)))

        self.assertTrue(editor.restore_button.isEnabled())
        self.assertTrue(cfg_btn._settings_label.font().bold())
        always, _more, _hid = partition_capture_function_buttons(dialog.candidate().capture_function_buttons)
        self.assertEqual(always[0], "ocr")

        # Restore defaults resets order and visibility
        editor.restore_button.click()
        self.assertEqual(dialog.candidate().capture_function_buttons, DEFAULT_CAPTURE_FUNCTION_BUTTONS)
        self.assertFalse(editor.restore_button.isEnabled())

    def test_toolbar_secondary_bar_expansion_action_execution_and_gating(self):
        # 1) Default: 'more' button visible, secondary bar hidden until clicked; clicking 'ocr' commits 'ocr'
        session = self._make_session()
        toolbar: CaptureToolbar = session.windows[0].toolbar
        self.assertFalse(toolbar.more_button.isHidden())
        self.assertTrue(toolbar.secondary_bar.isHidden())
        self.assertEqual(toolbar.always_show_actions, ("translate", "long_shot", "record", "pin", "save", "cancel", "copy"))
        self.assertEqual(toolbar.secondary_actions, ("ocr", "ocr_doc", "ocr_table", "quick_save", "latex_ocr", "win_pin"))

        self._click_button(toolbar.more_button)
        self.assertFalse(toolbar.secondary_bar.isHidden())
        self.assertTrue(toolbar.more_button.active)
        # Secondary bar area must be recognized by contains_local_point so clicks don't leak to overlay
        sec_center = QPointF(toolbar.secondary_bar.geometry().center())
        self.assertTrue(toolbar.contains_local_point(sec_center))

        committed: list[str] = []
        session.completed.connect(lambda _img, _rect, act: committed.append(act))
        self._click_button(toolbar.buttons["ocr"])
        self.assertEqual(committed, ["ocr"])
        self.assertFalse(session.active)

        # 2) Disabling DisplaySecondaryButton hides the 'more' button & secondary panel completely
        session2 = self._make_session(capture_display_secondary_buttons=False)
        tb2: CaptureToolbar = session2.windows[0].toolbar
        self.assertTrue(tb2.more_button.isHidden())
        self.assertTrue(tb2.secondary_bar.isHidden())

        # Live toggle back on + custom order via session.set_function_toolbar_buttons
        session2.set_function_toolbar_buttons(
            "quick_save:0,copy:0,pin:1,save:2,translate:2,long_shot:2,record:2,ocr_doc:2,ocr_table:2,latex_ocr:2,win_pin:2,print:2,image_edit:2,cancel:2,ocr:2",
            display_secondary=True,
        )
        self.assertEqual(tb2.always_show_actions, ("quick_save", "copy"))
        self.assertEqual(tb2.secondary_actions, ("pin",))
        self.assertFalse(tb2.more_button.isHidden())
        self.assertTrue(tb2.buttons["save"].isHidden())

    def test_customizing_from_more_updates_current_selection_and_saved_settings(self):
        session = self._make_session()
        selection = session.selection
        toolbar = session.windows[0].toolbar
        toolbar_width = toolbar.width()
        settings_dialog = SettingsDialog(session.preferences)
        self.widgets.append(settings_dialog)
        controller = SimpleNamespace(
            settings=session.preferences, settings_dialog=settings_dialog, notify=Mock(),
        )
        session.function_buttons_changed.connect(
            lambda raw: Controller.save_capture_function_buttons(controller, raw),
        )

        self._click_button(toolbar.more_button)
        self._open_editor_from(toolbar.buttons["ocr"])
        editor = session.function_buttons_dialog
        self.assertIsNotNone(editor)
        self.assertTrue(session.modal_open)
        self.assertTrue(toolbar.isHidden())
        self.assertTrue(editor.move_action("ocr", -len(editor.entries())))
        self.assertTrue(editor.set_action_visibility("ocr", FunctionButtonVisibility.ALWAYS_SHOW))
        self.assertTrue(editor.set_action_visibility("record", FunctionButtonVisibility.ALWAYS_HIDE))
        self._click_button(editor.close_button)
        self.app.processEvents()

        self.assertIsNone(session.function_buttons_dialog)
        self.assertTrue(session.active)
        self.assertEqual(session.selection, selection)
        self.assertFalse(toolbar.isHidden())
        self.assertEqual(toolbar.always_show_actions[0], "ocr")
        self.assertTrue(toolbar.buttons["record"].isHidden())
        self.assertEqual(toolbar.width(), toolbar_width)
        saved = Settings.load().capture_function_buttons
        self.assertEqual(saved, session.preferences.capture_function_buttons)
        self.assertEqual(settings_dialog.function_buttons.value(), saved)
        controller.notify.assert_not_called()

        committed = []
        session.completed.connect(lambda _image, _rect, action: committed.append(action))
        self._click_button(toolbar.buttons["ocr"])
        self.assertEqual(committed, ["ocr"])

    def test_customization_can_cancel_when_more_is_disabled(self):
        session = self._make_session(capture_display_secondary_buttons=False)
        toolbar = session.windows[0].toolbar
        changed = []
        session.function_buttons_changed.connect(changed.append)
        self.assertTrue(toolbar.more_button.isHidden())
        self._open_editor_from(toolbar.buttons["copy"])
        editor = session.function_buttons_dialog
        self.assertIsNotNone(editor)
        self.assertTrue(editor.set_action_visibility("copy", FunctionButtonVisibility.ALWAYS_HIDE))
        editor.reject()
        self.app.processEvents()

        self.assertTrue(session.active)
        self.assertIsNone(session.function_buttons_dialog)
        self.assertEqual(session.function_buttons_config(), (DEFAULT_CAPTURE_FUNCTION_BUTTONS, False))
        self.assertTrue(toolbar.buttons["copy"].isVisible())
        self.assertFalse(changed)


if __name__ == "__main__":
    unittest.main()
