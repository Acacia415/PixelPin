"""Tests for Pin custom mouse action bitmasks, selector widget, settings panel & runtime dispatch."""
from __future__ import annotations

import os

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

from shiboken6 import isValid

from PySide6.QtCore import QEvent, QPoint, QPointF, Qt
from PySide6.QtGui import QColor, QContextMenuEvent, QImage, QMouseEvent, QWheelEvent
from PySide6.QtWidgets import QApplication

from core.mouse_actions import (
    MOD_ALT,
    MOD_CTRL,
    MOD_SHIFT,
    MOD_WIN,
    PIN_MOUSE_ACTION_SPECS,
    TRIGGER_LEFT_CLICK,
    TRIGGER_LEFT_DOUBLE_CLICK,
    TRIGGER_LEFT_DRAG,
    TRIGGER_MIDDLE_CLICK,
    TRIGGER_MIDDLE_DOUBLE_CLICK,
    TRIGGER_NONE,
    TRIGGER_RIGHT_CLICK,
    TRIGGER_RIGHT_DOUBLE_CLICK,
    TRIGGER_RIGHT_DRAG,
    TRIGGER_WHEEL,
    TRIGGER_X1_CLICK,
    MouseActionKind,
    are_mouse_actions_conflicting,
    conflict_normalized_code,
    format_mouse_action_label,
    validate_mouse_action,
)
from core.geometry import PixelRect
from core.ocr import OcrLine, OcrResult, OcrWord
from ui.mouse_action_selector import MouseActionSelector
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


class PinMouseActionsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        root = Path(__file__).resolve().parents[1] / "work"
        self.temp = tempfile.TemporaryDirectory(dir=root, prefix="pin-mouse-actions-")
        self.env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env_patch.start()
        self.widgets: list = []
        self.image = QImage(200, 160, QImage.Format.Format_ARGB32)
        self.image.fill(QColor("#2c7fb8"))

    def tearDown(self):
        for widget in self.widgets:
            if isValid(widget):
                widget.close()
                widget.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env_patch.stop()
        self.temp.cleanup()

    def _make_pin(self, **kwargs) -> PinWindow:
        defaults = {"pin_confirmation_flags": 0}
        defaults.update(kwargs)
        pin = PinWindow(self.image.copy(), preferences=Settings(**defaults))
        pin.move(100, 100)
        pin.show()
        self.app.processEvents()
        self.widgets.append(pin)
        return pin

    def _send_wheel(
        self,
        pin: PinWindow,
        local_pt: QPointF,
        steps: int = 1,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        global_pt = QPointF(pin.pos()) + local_pt
        ev = QWheelEvent(
            local_pt,
            global_pt,
            QPoint(),
            QPoint(0, steps * 120),
            Qt.MouseButton.NoButton,
            modifiers,
            Qt.ScrollPhase.NoScrollPhase,
            False,
        )
        self.app.sendEvent(pin, ev)

    def _send_mouse(
        self,
        pin: PinWindow,
        event_type: QEvent.Type,
        local_pt: QPointF,
        button: Qt.MouseButton = Qt.MouseButton.LeftButton,
        buttons: Qt.MouseButton | None = None,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        if buttons is None:
            buttons = Qt.MouseButton.NoButton if event_type == QEvent.Type.MouseButtonRelease else button
        global_pt = QPointF(pin.pos()) + local_pt
        ev = QMouseEvent(event_type, local_pt, global_pt, button, buttons, modifiers)
        self.app.sendEvent(pin, ev)

    def test_default_values_and_bitmask_validation_rules(self):
        defaults = Settings()
        expected = {
            "pin_mouse_scale": 0x40,
            "pin_mouse_scale_fine": 0x08000040,
            "pin_mouse_opacity": 0x04000040,
            "pin_mouse_close": 0x2,
            "pin_mouse_copy_and_close": 0x0,
            "pin_mouse_destroy": 0x0,
            "pin_mouse_reset": 0x10,
            "pin_select_roi_region": 0x100,
            "pin_mouse_roi": 0x02000002,
            "pin_move_roi_region": 0x02000080,
            "pin_mouse_copy": 0x0,
            "pin_mouse_copy_text": 0x02000004,
            "pin_mouse_menu": 0x4,
            "pin_mouse_adjust": 0x80,
            "pin_mouse_adjust_ignore_ocr": 0x08000080,
        }
        for key, val in expected.items():
            self.assertEqual(getattr(defaults, key), val, msg=key)
        defaults.validate()

        # Bare left-click without modifiers (value == 1) must be rejected per 0x18000f090 / 0x18000f230
        with self.assertRaises(ValueError):
            validate_mouse_action(TRIGGER_LEFT_CLICK, MouseActionKind.CLICK)
        # Ctrl + Left Click is valid
        validate_mouse_action(MOD_CTRL | TRIGGER_LEFT_CLICK, MouseActionKind.CLICK)
        # Wrong trigger kind or unknown modifier bit must fail
        with self.assertRaises(ValueError):
            validate_mouse_action(TRIGGER_LEFT_DOUBLE_CLICK, MouseActionKind.WHEEL)
        with self.assertRaises(ValueError):
            validate_mouse_action(TRIGGER_LEFT_DRAG, MouseActionKind.CLICK)
        with self.assertRaises(ValueError):
            validate_mouse_action(0x01000000 | TRIGGER_WHEEL, MouseActionKind.WHEEL)
        with self.assertRaises(ValueError):
            Settings(pin_mouse_close=TRIGGER_LEFT_CLICK).validate()

    def test_conflict_normalization_merges_single_and_double_clicks(self):
        # 0x18000f230: 0x1/0x2 -> 0x3, 0x4/0x8 -> 0xc, 0x10/0x20 -> 0x30
        self.assertEqual(
            conflict_normalized_code(MOD_SHIFT | TRIGGER_LEFT_CLICK),
            conflict_normalized_code(MOD_SHIFT | TRIGGER_LEFT_DOUBLE_CLICK),
        )
        self.assertTrue(
            are_mouse_actions_conflicting(
                MOD_SHIFT | TRIGGER_LEFT_CLICK,
                MOD_SHIFT | TRIGGER_LEFT_DOUBLE_CLICK,
            )
        )
        self.assertTrue(
            are_mouse_actions_conflicting(TRIGGER_RIGHT_CLICK, TRIGGER_RIGHT_DOUBLE_CLICK)
        )
        self.assertTrue(
            are_mouse_actions_conflicting(TRIGGER_MIDDLE_CLICK, TRIGGER_MIDDLE_DOUBLE_CLICK)
        )
        # Right click (0x4) and Right drag (0x100) do NOT conflict
        self.assertFalse(are_mouse_actions_conflicting(TRIGGER_RIGHT_CLICK, TRIGGER_RIGHT_DRAG))
        # Disabled (0) actions never conflict
        self.assertFalse(are_mouse_actions_conflicting(TRIGGER_NONE, TRIGGER_NONE))
        self.assertEqual(format_mouse_action_label(MOD_ALT | TRIGGER_WHEEL), "Alt + 滚轮")
        self.assertEqual(
            format_mouse_action_label(MOD_CTRL | MOD_WIN | TRIGGER_RIGHT_DOUBLE_CLICK),
            "Ctrl + Win + 右键双击",
        )

    def test_selector_blocks_bare_left_click_and_tracks_peer_conflicts_in_dialog(self):
        dialog = SettingsDialog(Settings())
        self.widgets.append(dialog)
        nav_labels = [dialog.navigation.item(i).text() for i in range(dialog.navigation.count())]
        self.assertIn("鼠标", nav_labels)
        dialog.navigation.setCurrentRow(nav_labels.index("鼠标"))
        self.assertEqual(len(dialog.mouse_action_selectors), len(PIN_MOUSE_ACTION_SPECS))

        close_sel: MouseActionSelector = dialog.extra_controls["pin_mouse_close"]
        destroy_sel: MouseActionSelector = dialog.extra_controls["pin_mouse_destroy"]
        self.assertEqual(close_sel.value(), TRIGGER_LEFT_DOUBLE_CLICK)
        self.assertEqual(close_sel.state_kind(), "ok")
        self.assertEqual(destroy_sel.state_kind(), "none")

        # Selecting bare left-click marks error and retains previous valid committed value
        left_click_idx = close_sel.trigger_combo.findData(TRIGGER_LEFT_CLICK)
        close_sel.trigger_combo.setCurrentIndex(left_click_idx)
        self.assertEqual(close_sel.state_kind(), "error")
        self.assertEqual(close_sel.value(), TRIGGER_LEFT_DOUBLE_CLICK)
        self.assertEqual(dialog.candidate().pin_mouse_close, TRIGGER_LEFT_DOUBLE_CLICK)

        # Restore close_sel to Left Double Click, then set destroy_sel to Left Double Click -> conflict
        close_sel.setValue(TRIGGER_LEFT_DOUBLE_CLICK)
        destroy_sel.trigger_combo.setCurrentIndex(
            destroy_sel.trigger_combo.findData(TRIGGER_LEFT_DOUBLE_CLICK)
        )
        self.assertEqual(close_sel.state_kind(), "conflict")
        self.assertEqual(destroy_sel.state_kind(), "conflict")

        # Resolve by adding Alt modifier on destroy_sel -> both become ok and emit settings update
        alt_check = next(chk for chk, bit in destroy_sel.modifiers_combo.checks if bit == MOD_ALT)
        alt_check.setChecked(True)
        self.assertEqual(destroy_sel.value(), MOD_ALT | TRIGGER_LEFT_DOUBLE_CLICK)
        self.assertEqual(close_sel.state_kind(), "ok")
        self.assertEqual(destroy_sel.state_kind(), "ok")
        self.assertEqual(dialog.candidate().pin_mouse_destroy, MOD_ALT | TRIGGER_LEFT_DOUBLE_CLICK)

    def test_custom_wheel_bindings_dispatch_opacity_scale_and_fine_scale(self):
        pin = self._make_pin(
            pin_mouse_opacity=TRIGGER_WHEEL,
            pin_mouse_scale=MOD_SHIFT | TRIGGER_WHEEL,
            pin_mouse_scale_fine=MOD_CTRL | MOD_ALT | TRIGGER_WHEEL,
            pin_wheel_opacity_step=20,
            pin_wheel_step=50,
            pin_wheel_fine_step=5,
        )
        # Plain wheel now adjusts opacity
        self._send_wheel(pin, QPointF(60, 60), steps=-1)
        self.assertAlmostEqual(pin.opacity, 0.8)
        self.assertAlmostEqual(pin.zoom, 1.0)

        # Shift + wheel scales by coarse step (50%)
        self._send_wheel(pin, QPointF(60, 60), steps=1, modifiers=Qt.KeyboardModifier.ShiftModifier)
        self.assertAlmostEqual(pin.zoom, 1.5)

        # Ctrl + Alt + wheel scales by fine step (5%)
        self._send_wheel(
            pin,
            QPointF(60, 60),
            steps=1,
            modifiers=Qt.KeyboardModifier.ControlModifier | Qt.KeyboardModifier.AltModifier,
        )
        self.assertAlmostEqual(pin.zoom, 1.55)

    def test_custom_click_and_double_click_actions_dispatch(self):
        copied_images: list[QImage] = []
        copied_texts: list[str] = []
        pin = self._make_pin(
            pin_mouse_copy=TRIGGER_MIDDLE_CLICK,
            pin_mouse_reset=TRIGGER_X1_CLICK,
            pin_mouse_copy_and_close=TRIGGER_RIGHT_DOUBLE_CLICK,
            pin_mouse_copy_text=MOD_SHIFT | TRIGGER_RIGHT_CLICK,
            ocr_confirmation=0,
        )
        pin.copy_handler = copied_images.append
        pin.text_copy_handler = copied_texts.append
        pin.set_ocr_result(
            OcrResult(
                lines=(
                    OcrLine(
                        text="测试贴图文字",
                        rect=PixelRect(20, 20, 120, 30),
                        polygon=((20.0, 20.0), (140.0, 20.0), (140.0, 50.0), (20.0, 50.0)),
                    ),
                )
            )
        )

        # Middle click copies image instead of resetting
        pin.set_zoom(1.5)
        self._send_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(60, 60), Qt.MouseButton.MiddleButton)
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(60, 60), Qt.MouseButton.MiddleButton)
        self.assertEqual(len(copied_images), 1)
        self.assertAlmostEqual(pin.zoom, 1.5)

        # X1 (Back) click resets zoom to 1.0
        self._send_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(60, 60), Qt.MouseButton.BackButton)
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(60, 60), Qt.MouseButton.BackButton)
        self.assertAlmostEqual(pin.zoom, 1.0)

        # Shift + Right click copies recognized text
        self._send_mouse(
            pin,
            QEvent.Type.MouseButtonPress,
            QPointF(60, 60),
            Qt.MouseButton.RightButton,
            modifiers=Qt.KeyboardModifier.ShiftModifier,
        )
        self._send_mouse(
            pin,
            QEvent.Type.MouseButtonRelease,
            QPointF(60, 60),
            Qt.MouseButton.RightButton,
            modifiers=Qt.KeyboardModifier.ShiftModifier,
        )
        self.assertEqual(copied_texts, ["测试贴图文字"])

        # Right double-click copies content and closes pin (recording history)
        self._send_mouse(
            pin,
            QEvent.Type.MouseButtonDblClick,
            QPointF(60, 60),
            Qt.MouseButton.RightButton,
        )
        self.assertTrue(pin._closed)
        self.assertTrue(pin.record_close_history)
        self.assertEqual(len(copied_images), 2)

        # Destroy action closes without recording into history
        pin2 = self._make_pin(pin_mouse_destroy=MOD_ALT | TRIGGER_LEFT_DOUBLE_CLICK)
        self._send_mouse(
            pin2,
            QEvent.Type.MouseButtonDblClick,
            QPointF(50, 50),
            Qt.MouseButton.LeftButton,
            modifiers=Qt.KeyboardModifier.AltModifier,
        )
        self.assertTrue(pin2._closed)
        self.assertFalse(pin2.record_close_history)

    def test_right_click_menu_single_popup_and_right_drag_roi_selection(self):
        pin = self._make_pin()
        with patch.object(pin, "open_context_menu_at", wraps=Mock()) as menu_mock:
            # 1) Plain right click without drag opens menu once and suppresses trailing Mouse contextMenuEvent
            pt = QPointF(50, 50)
            self._send_mouse(pin, QEvent.Type.MouseButtonPress, pt, Qt.MouseButton.RightButton)
            self._send_mouse(pin, QEvent.Type.MouseButtonRelease, pt, Qt.MouseButton.RightButton)
            self.assertEqual(menu_mock.call_count, 1)
            ctx_ev = QContextMenuEvent(
                QContextMenuEvent.Reason.Mouse,
                pt.toPoint(),
                (QPointF(pin.pos()) + pt).toPoint(),
            )
            self.app.sendEvent(pin, ctx_ev)
            self.assertEqual(menu_mock.call_count, 1)

            # 2) Right-button drag selects ROI region into thumbnail mode without popping menu
            start = QPointF(30, 30)
            end = QPointF(120, 100)
            self._send_mouse(pin, QEvent.Type.MouseButtonPress, start, Qt.MouseButton.RightButton)
            self._send_mouse(
                pin,
                QEvent.Type.MouseMove,
                end,
                Qt.MouseButton.NoButton,
                buttons=Qt.MouseButton.RightButton,
            )
            self._send_mouse(pin, QEvent.Type.MouseButtonRelease, end, Qt.MouseButton.RightButton)
            self.assertTrue(pin.thumbnail_mode)
            self.assertEqual(menu_mock.call_count, 1)
            crop_before = pin._thumb_source_rect
            self.assertGreater(crop_before.width(), 40.0)
            self.assertLess(crop_before.width(), float(self.image.width()))

            # 3) Shift + Left drag pans thumbnail source viewport without moving window pos
            win_pos_before = QPoint(pin.pos())
            pan_start = QPointF(40, 40)
            pan_end = QPointF(20, 25)
            self._send_mouse(
                pin,
                QEvent.Type.MouseButtonPress,
                pan_start,
                Qt.MouseButton.LeftButton,
                modifiers=Qt.KeyboardModifier.ShiftModifier,
            )
            self._send_mouse(
                pin,
                QEvent.Type.MouseMove,
                pan_end,
                Qt.MouseButton.NoButton,
                buttons=Qt.MouseButton.LeftButton,
                modifiers=Qt.KeyboardModifier.ShiftModifier,
            )
            self._send_mouse(
                pin,
                QEvent.Type.MouseButtonRelease,
                pan_end,
                Qt.MouseButton.LeftButton,
                modifiers=Qt.KeyboardModifier.ShiftModifier,
            )
            self.assertEqual(pin.pos(), win_pos_before)
            self.assertGreater(pin._thumb_source_rect.x(), crop_before.x())
            self.assertGreater(pin._thumb_source_rect.y(), crop_before.y())

    def test_ignore_ocr_adjustment_drags_pin_over_selectable_text(self):
        pin = self._make_pin(pin_default_text_selectable=True)
        pin.set_ocr_result(
            OcrResult(
                lines=(
                    OcrLine(
                        text="ABCD",
                        rect=PixelRect(10, 10, 170, 110),
                        words=(
                            OcrWord("A", PixelRect(10, 10, 40, 110)),
                            OcrWord("B", PixelRect(50, 10, 40, 110)),
                            OcrWord("C", PixelRect(90, 10, 40, 110)),
                            OcrWord("D", PixelRect(130, 10, 50, 110)),
                        ),
                        polygon=((10.0, 10.0), (180.0, 10.0), (180.0, 120.0), (10.0, 120.0)),
                    ),
                )
            )
        )
        start_pos = QPoint(pin.pos())
        local_on_text = QPointF(60, 60)

        # Plain left-drag on text selects OCR characters and keeps window stationary
        self._send_mouse(pin, QEvent.Type.MouseButtonPress, local_on_text, Qt.MouseButton.LeftButton)
        self._send_mouse(
            pin,
            QEvent.Type.MouseMove,
            QPointF(120, 60),
            Qt.MouseButton.NoButton,
            buttons=Qt.MouseButton.LeftButton,
        )
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(120, 60), Qt.MouseButton.LeftButton)
        self.assertEqual(pin.pos(), start_pos)
        self.assertTrue(bool(pin.selected_ocr_text()))

        # Alt + left-drag (`pin_mouse_adjust_ignore_ocr`) bypasses OCR layer and moves window
        self._send_mouse(
            pin,
            QEvent.Type.MouseButtonPress,
            local_on_text,
            Qt.MouseButton.LeftButton,
            modifiers=Qt.KeyboardModifier.AltModifier,
        )
        self._send_mouse(
            pin,
            QEvent.Type.MouseMove,
            QPointF(95, 85),
            Qt.MouseButton.NoButton,
            buttons=Qt.MouseButton.LeftButton,
            modifiers=Qt.KeyboardModifier.AltModifier,
        )
        self._send_mouse(
            pin,
            QEvent.Type.MouseButtonRelease,
            QPointF(95, 85),
            Qt.MouseButton.LeftButton,
            modifiers=Qt.KeyboardModifier.AltModifier,
        )
        self.assertNotEqual(pin.pos(), start_pos)


if __name__ == "__main__":
    unittest.main()
