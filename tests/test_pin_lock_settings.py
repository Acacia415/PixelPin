"""Tests for Pin/LockType (#35) and Pin/showLockTips (#36) granular lock controls."""

from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QMimeData, QPoint, QPointF, Qt
from PySide6.QtGui import QColor, QDropEvent, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.pin_lock import (
    ALL_PIN_LOCK_MASK,
    LOCKED_TIP_TEXT,
    LOCK_DRAG_TIP_DISTANCE,
    PIN_LOCK_TYPE_CHOICES,
    UNLOCKED_TIP_TEXT,
    PinLockType,
    drag_exceeds_lock_tip_threshold,
    is_pin_lock_prohibited,
    lock_tip_message,
)
from core.settings_transfer import export_settings, import_settings
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class PinLockPolicyTests(unittest.TestCase):
    def test_bitmask_choices_threshold_and_tip_messages(self):
        self.assertEqual(ALL_PIN_LOCK_MASK, 15)
        self.assertEqual(LOCK_DRAG_TIP_DISTANCE, 48.0)
        self.assertEqual(
            PIN_LOCK_TYPE_CHOICES,
            (
                ("禁止移动", 1),
                ("禁止点击关闭", 2),
                ("禁止按键关闭", 4),
                ("禁止接收拖放", 8),
            ),
        )
        self.assertFalse(drag_exceeds_lock_tip_threshold(10.0, 20.0, 58.0, 20.0))
        self.assertTrue(drag_exceeds_lock_tip_threshold(10.0, 20.0, 58.5, 20.0))

        self.assertFalse(is_pin_lock_prohibited(False, 15, PinLockType.DISABLE_MOVE))
        self.assertTrue(is_pin_lock_prohibited(True, 15, PinLockType.DISABLE_MOVE))
        self.assertFalse(is_pin_lock_prohibited(True, 14, PinLockType.DISABLE_MOVE))

        self.assertIsNone(lock_tip_message(True, False))
        self.assertIsNone(lock_tip_message(False, False))
        self.assertEqual(lock_tip_message(True, True), LOCKED_TIP_TEXT)
        self.assertEqual(lock_tip_message(False, True), UNLOCKED_TIP_TEXT)


class PinLockSettingsDialogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-lock-cfg-")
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

    def test_defaults_validation_transfer_and_bold_highlighting(self):
        defaults = Settings()
        self.assertEqual(defaults.pin_lock_type, 15)
        self.assertTrue(defaults.pin_show_lock_tips)
        raw = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(raw["pin_lock_type"], 15)
        self.assertEqual(raw["pin_show_lock_tips"], True)

        for invalid_mask in (-1, 16, True, "15"):
            with self.assertRaises(ValueError):
                replace(defaults, pin_lock_type=invalid_mask).validate()
        for invalid_bool in (0, 1, "true", None):
            with self.assertRaises(ValueError):
                replace(defaults, pin_show_lock_tips=invalid_bool).validate()

        exported = self.root / "pin_lock.json"
        export_settings(replace(defaults, pin_lock_type=6, pin_show_lock_tips=False), exported)
        imported = import_settings(exported, defaults)
        self.assertEqual(imported.pin_lock_type, 6)
        self.assertFalse(imported.pin_show_lock_tips)

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        lock_combo = dialog.extra_controls["pin_lock_type"]
        tips_check = dialog.extra_controls["pin_show_lock_tips"]
        self.assertEqual(lock_combo.value(), 15)
        self.assertTrue(tips_check.isChecked())
        self.assertFalse(lock_combo._settings_label.font().bold())
        self.assertFalse(tips_check.font().bold())

        lock_combo.setValue(5)
        tips_check.setChecked(False)
        self.app.processEvents()
        cand = dialog.candidate()
        self.assertEqual(cand.pin_lock_type, 5)
        self.assertFalse(cand.pin_show_lock_tips)
        self.assertTrue(lock_combo._settings_label.font().bold())
        self.assertTrue(tips_check.font().bold())


class PinWindowLockBehaviorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-lock-win-")
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()
        self.pins: list[PinWindow] = []

    def tearDown(self):
        for pin in list(self.pins):
            pin.close()
            pin.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def _make_pin(self, settings: Settings | None = None, width=220, height=140) -> PinWindow:
        img = QImage(width, height, QImage.Format.Format_ARGB32)
        img.fill(QColor("#283593"))
        pin = PinWindow(img, preferences=settings or Settings())
        pin.move(120, 140)
        pin.show()
        self.pins.append(pin)
        return pin

    def _send_mouse(
        self,
        pin: PinWindow,
        event_type: QEvent.Type,
        local_pt: QPointF,
        button=Qt.MouseButton.LeftButton,
        buttons=Qt.MouseButton.LeftButton,
    ):
        global_pt = QPointF(pin.pos()) + local_pt
        ev = QMouseEvent(
            event_type,
            local_pt,
            global_pt,
            button,
            buttons,
            Qt.KeyboardModifier.NoModifier,
        )
        self.app.sendEvent(pin, ev)

    def _send_key(self, pin: PinWindow, key: Qt.Key, modifiers=Qt.KeyboardModifier.NoModifier):
        self.app.sendEvent(pin, QKeyEvent(QEvent.Type.KeyPress, key, modifiers))

    def test_lock_toggle_tips_and_48px_drag_tip_threshold(self):
        pin = self._make_pin(Settings(pin_lock_type=15, pin_show_lock_tips=True))
        pin.set_locked(True)
        self.assertEqual(pin.last_lock_tip, LOCKED_TIP_TEXT)
        self.assertIsNotNone(pin.lock_tip_toast)
        self.assertTrue(pin.lock_tip_toast.isVisible())

        pin.lock_tip_history.clear()
        # Drag <= 48px does NOT emit lock tip; drag > 48px emits once per drag gesture
        self._send_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(60, 60))
        self._send_mouse(pin, QEvent.Type.MouseMove, QPointF(90, 60))  # 30px
        self.assertEqual(pin.lock_tip_history, [])
        self._send_mouse(pin, QEvent.Type.MouseMove, QPointF(115, 60))  # 55px > 48px
        self.assertEqual(pin.lock_tip_history, [LOCKED_TIP_TEXT])
        self._send_mouse(pin, QEvent.Type.MouseMove, QPointF(140, 60))  # still same drag
        self.assertEqual(pin.lock_tip_history, [LOCKED_TIP_TEXT])
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(140, 60), buttons=Qt.MouseButton.NoButton)

        pin.set_locked(False)
        self.assertEqual(pin.last_lock_tip, UNLOCKED_TIP_TEXT)

        # When showLockTips is disabled, lock/unlock and blocked actions stay silent
        pin.set_preferences(replace(pin.preferences, pin_show_lock_tips=False))
        pin.lock_tip_history.clear()
        pin.set_locked(True)
        self._send_key(pin, Qt.Key.Key_Escape)
        self.assertEqual(pin.lock_tip_history, [])

    def test_granular_move_click_close_key_close_and_drop_flags(self):
        # 1) Unchecking DISABLE_MOVE (mask=14) allows moving while locked
        pin_movable = self._make_pin(Settings(pin_lock_type=14, pin_show_lock_tips=True))
        pin_movable.set_locked(True)
        start_pos = QPoint(pin_movable.pos())
        self._send_key(pin_movable, Qt.Key.Key_Right)
        self.assertEqual(pin_movable.pos(), start_pos + QPoint(1, 0))
        # Esc is still blocked by bit 4
        self._send_key(pin_movable, Qt.Key.Key_Escape)
        self.assertFalse(pin_movable._closed)

        # 2) Unchecking DISABLE_CLOSE_BY_CLICK (mask=13) allows double-click close while locked
        pin_click_closable = self._make_pin(Settings(pin_lock_type=13, pin_confirmation_flags=0))
        pin_click_closable.set_locked(True)
        self._send_key(pin_click_closable, Qt.Key.Key_Escape)
        self.assertFalse(pin_click_closable._closed)
        self._send_mouse(pin_click_closable, QEvent.Type.MouseButtonDblClick, QPointF(70, 70))
        self.assertTrue(pin_click_closable._closed)

        # 3) Unchecking DISABLE_CLOSE_BY_KEY (mask=11) allows Esc close while locked
        pin_key_closable = self._make_pin(Settings(pin_lock_type=11, pin_confirmation_flags=0))
        pin_key_closable.set_locked(True)
        self._send_mouse(pin_key_closable, QEvent.Type.MouseButtonDblClick, QPointF(70, 70))
        self.assertFalse(pin_key_closable._closed)
        self._send_key(pin_key_closable, Qt.Key.Key_Escape)
        self.assertTrue(pin_key_closable._closed)

        # 4) DISABLE_ACCEPT_DRAG (bit 8): blocked when set (mask=15), accepted when cleared (mask=7)
        pin_drop = self._make_pin(Settings(pin_lock_type=15, pin_show_lock_tips=True), width=200, height=120)
        pin_drop.set_locked(True)
        pin_drop.lock_tip_history.clear()

        replacement = QImage(96, 64, QImage.Format.Format_ARGB32)
        replacement.fill(QColor("#00897b"))
        mime = QMimeData()
        mime.setImageData(replacement)

        blocked_drop = QDropEvent(
            QPointF(50, 50),
            Qt.DropAction.CopyAction,
            mime,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        pin_drop.dropEvent(blocked_drop)
        self.assertEqual((pin_drop.image.width(), pin_drop.image.height()), (200, 120))
        self.assertEqual(pin_drop.lock_tip_history, [LOCKED_TIP_TEXT])

        # Clear bit 8 -> drop updates image even while locked
        pin_drop.set_preferences(replace(pin_drop.preferences, pin_lock_type=7))
        allowed_drop = QDropEvent(
            QPointF(50, 50),
            Qt.DropAction.CopyAction,
            mime,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        pin_drop.dropEvent(allowed_drop)
        self.assertEqual((pin_drop.image.width(), pin_drop.image.height()), (96, 64))


if __name__ == "__main__":
    unittest.main()
