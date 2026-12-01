"""Tests for Pin/ConfirmationFlags (table item #40) secondary confirmation bitmask."""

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
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect, ScreenMapping
from core.pin_confirm import (
    ALL_PIN_CONFIRMATION_MASK,
    CLOSE_CONFIRM_MESSAGE,
    DESTROY_CONFIRM_MESSAGE,
    PIN_CONFIRMATION_CHOICES,
    PinConfirmationFlag,
    clear_confirmation_flag,
    required_pin_confirmation_flag,
    should_prompt_pin_confirmation,
)
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings, data_directory


class PinConfirmationPolicyTests(unittest.TestCase):
    def test_bitmask_choices_mapping_and_single_bit_clearing(self):
        self.assertEqual(ALL_PIN_CONFIRMATION_MASK, 15)
        self.assertEqual(
            PIN_CONFIRMATION_CHOICES,
            (
                ("按键关闭贴图", 1),
                ("按键销毁贴图", 2),
                ("鼠标关闭贴图", 4),
                ("鼠标销毁贴图", 8),
            ),
        )
        self.assertEqual(required_pin_confirmation_flag(destroy=False, source="key"), 1)
        self.assertEqual(required_pin_confirmation_flag(destroy=True, source="key"), 2)
        self.assertEqual(required_pin_confirmation_flag(destroy=False, source="click"), 4)
        self.assertEqual(required_pin_confirmation_flag(destroy=True, source="click"), 8)
        self.assertEqual(required_pin_confirmation_flag(destroy=False, source="direct"), 0)

        self.assertTrue(should_prompt_pin_confirmation(15, PinConfirmationFlag.CLOSE_BY_KEY))
        self.assertFalse(should_prompt_pin_confirmation(14, PinConfirmationFlag.CLOSE_BY_KEY))
        self.assertEqual(clear_confirmation_flag(15, PinConfirmationFlag.CLOSE_BY_MOUSE), 11)
        self.assertEqual(clear_confirmation_flag(11, PinConfirmationFlag.DESTROY_BY_MOUSE), 3)


class PinConfirmationSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-confirm-cfg-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self.env.start()
        self.dialogs = []

    def tearDown(self):
        for dialog in self.dialogs:
            dialog.close()
            dialog.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_defaults_validation_transfer_and_multiselect_combo(self):
        defaults = Settings()
        self.assertEqual(defaults.pin_confirmation_flags, 15)
        raw = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(raw["pin_confirmation_flags"], 15)

        for invalid in (-1, 16, True, "15"):
            with self.assertRaises(ValueError):
                replace(defaults, pin_confirmation_flags=invalid).validate()

        exported = self.root / "pin_confirm.json"
        export_settings(replace(defaults, pin_confirmation_flags=10), exported)
        imported = import_settings(exported, defaults)
        self.assertEqual(imported.pin_confirmation_flags, 10)

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        combo = dialog.extra_controls["pin_confirmation_flags"]
        self.assertEqual(combo.value(), 15)
        self.assertFalse(combo._settings_label.font().bold())

        combo.toggle_row(0)
        self.app.processEvents()
        self.assertEqual(dialog.candidate().pin_confirmation_flags, 14)
        self.assertTrue(combo._settings_label.font().bold())

        dialog.sync_external_options(Settings(pin_confirmation_flags=2, settings_nondefault_plain=False))
        self.assertEqual(combo.value(), 2)


class _StubCaptureService(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def capture(self, backend):
        pass

    def shutdown(self):
        pass


class _StubHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def configure(self, capture, pin, translate="", disabled=False):
        return {}

    def shutdown(self):
        pass


class PinConfirmationControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = data_directory().parent / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-confirm-ctrl-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        geo = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            "DISPLAY1",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        self.patches = [
            patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)}),
            patch("main.CaptureService", _StubCaptureService),
            patch("main.HotkeyManager", _StubHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
        ]
        for p in self.patches:
            p.start()
        self.controller = Controller(
            self.app,
            Settings(capture_directory=str(self.root), element_detection=0, pin_confirmation_flags=15),
        )

    def tearDown(self):
        if self.controller.settings_dialog is not None:
            self.controller.settings_dialog.close_for_shutdown()
        for pin in list(self.controller.pins):
            pin.set_locked(False, show_tip=False)
            pin.destroy_pin(source="direct")
        self.controller.shutdown()
        try:
            self.app.aboutToQuit.disconnect(self.controller.shutdown)
        except (RuntimeError, TypeError):
            pass
        self.controller.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        for p in reversed(self.patches):
            p.stop()
        self.temp.cleanup()

    def _new_pin(self):
        img = QImage(180, 120, QImage.Format.Format_ARGB32)
        img.fill(QColor("#0277bd"))
        return self.controller.pin_image(img)

    def test_lock_takes_precedence_and_four_flags_clear_individually_with_persistence(self):
        # Open settings dialog to verify live sync when "Don't ask again" clears bits
        self.controller.open_settings()
        self.app.processEvents()
        combo = self.controller.settings_dialog.extra_controls["pin_confirmation_flags"]
        self.assertEqual(combo.value(), 15)

        pin1 = self._new_pin()
        # 1) Locked pin blocks Esc BEFORE opening confirmation dialog
        pin1.set_locked(True)
        self.app.sendEvent(pin1, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.app.processEvents()
        self.assertIsNone(pin1.confirm_dialog)
        pin1.set_locked(False)

        # 2) Bit 1 (Close via key): reject keeps pin open + triggers 200ms cooldown
        self.app.sendEvent(pin1, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.app.processEvents()
        self.assertIsNotNone(pin1.confirm_dialog)
        self.assertEqual(pin1.confirm_dialog.message_label.text(), CLOSE_CONFIRM_MESSAGE)
        pin1.confirm_dialog.no_button.click()
        self.app.processEvents()
        self.assertIsNone(pin1.confirm_dialog)
        self.assertIn(pin1, self.controller.pins)

        # Immediate Esc during 200ms cooldown is ignored
        self.app.sendEvent(pin1, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.app.processEvents()
        self.assertIsNone(pin1.confirm_dialog)

        # Expire cooldown, check "Don't ask again" + Yes -> clears ONLY bit 1 (15 -> 14), records close history
        pin1._confirm_cooldown_until = 0.0
        self.app.sendEvent(pin1, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.app.processEvents()
        self.assertIsNotNone(pin1.confirm_dialog)
        pin1.confirm_dialog.dont_ask_checkbox.setChecked(True)
        pin1.confirm_dialog.yes_button.click()
        self.app.processEvents()

        self.assertEqual(self.controller.pins, [])
        self.assertEqual(len(self.controller.closed_pins), 1)
        self.assertEqual(self.controller.settings.pin_confirmation_flags, 14)
        self.assertEqual(Settings.load().pin_confirmation_flags, 14)
        self.assertEqual(combo.value(), 14)

        # Subsequent Esc closes immediately without dialog because bit 1 is now cleared
        pin2 = self._new_pin()
        self.app.sendEvent(pin2, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier))
        self.app.processEvents()
        self.assertEqual(self.controller.pins, [])
        self.assertEqual(len(self.controller.closed_pins), 2)

        # 3) Bit 4 (Close via mouse double-click) still prompts because bit 4 is set in 14
        pin3 = self._new_pin()
        dbl = QMouseEvent(
            QEvent.Type.MouseButtonDblClick,
            QPointF(50, 50),
            QPointF(pin3.pos()) + QPointF(50, 50),
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        self.app.sendEvent(pin3, dbl)
        self.app.processEvents()
        self.assertIsNotNone(pin3.confirm_dialog)
        self.assertEqual(pin3.confirm_dialog.message_label.text(), CLOSE_CONFIRM_MESSAGE)
        pin3.confirm_dialog.yes_button.click()
        self.app.processEvents()
        self.assertEqual(len(self.controller.closed_pins), 3)

        # 4) Bit 8 (Destroy via mouse context menu) prompts destroy message & does NOT record history
        pin4 = self._new_pin()
        menu = pin4.build_context_menu()
        try:
            destroy_act = [a for a in menu.actions() if a.text() == "销毁"][0]
            destroy_act.trigger()
        finally:
            menu.deleteLater()
        self.app.processEvents()
        self.assertIsNotNone(pin4.confirm_dialog)
        self.assertEqual(pin4.confirm_dialog.message_label.text(), DESTROY_CONFIRM_MESSAGE)
        pin4.confirm_dialog.dont_ask_checkbox.setChecked(True)
        pin4.confirm_dialog.yes_button.click()
        self.app.processEvents()
        self.assertEqual(self.controller.pins, [])
        # Closed history count stays 3 (destroy never enters closed_pins)
        self.assertEqual(len(self.controller.closed_pins), 3)
        # Bit 8 cleared from 14 -> 6 (bits 2 and 4 remain)
        self.assertEqual(self.controller.settings.pin_confirmation_flags, 6)
        self.assertEqual(combo.value(), 6)

        # 5) Bit 2 (Destroy via key) prompts destroy message
        pin5 = self._new_pin()
        pin5.destroy_pin(source="key")
        self.app.processEvents()
        self.assertIsNotNone(pin5.confirm_dialog)
        self.assertEqual(pin5.confirm_dialog.message_label.text(), DESTROY_CONFIRM_MESSAGE)
        pin5.confirm_dialog.yes_button.click()
        self.app.processEvents()
        self.assertEqual(self.controller.pins, [])
        self.assertEqual(len(self.controller.closed_pins), 3)


if __name__ == "__main__":
    unittest.main()
