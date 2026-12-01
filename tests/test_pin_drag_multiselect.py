"""Tests for Pin outward content drag (#121 `mouseDragContent`) and multi-select group (#122 `mouseMultiSelect`)."""
from __future__ import annotations

import os

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from shiboken6 import isValid

from PySide6.QtCore import QEvent, QPoint, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QMouseEvent, QPixmap, QWheelEvent
from PySide6.QtWidgets import QApplication, QDialog

from core.geometry import PixelRect
from core.mouse_actions import (
    MOD_ALT,
    MOD_CTRL,
    PIN_MOUSE_ACTION_SPECS,
    TRIGGER_LEFT_CLICK,
    TRIGGER_LEFT_DRAG,
    TRIGGER_MIDDLE_DRAG,
)
from core.ocr import OcrLine, OcrResult, OcrWord
from core.pin_multiselect import (
    PinMultiSelectManager,
    build_drag_preview_pixmap,
    load_multi_select_close_dont_ask,
)
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


class PinDragAndMultiSelectTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        root = Path(__file__).resolve().parents[1] / "work"
        self.temp = tempfile.TemporaryDirectory(dir=root, prefix="pin-drag-multi-")
        self.env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env_patch.start()
        self.manager = PinMultiSelectManager()
        self.widgets: list = []

    def tearDown(self):
        self.manager.clear_selection()
        for widget in self.widgets:
            if isValid(widget):
                widget.close()
                widget.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env_patch.stop()
        self.temp.cleanup()

    def _make_pin(
        self,
        w: int = 160,
        h: int = 120,
        pos: tuple[int, int] = (100, 100),
        color: str = "#ffffff",
        **kwargs,
    ) -> PinWindow:
        defaults = {
            "pin_confirmation_flags": 0,
            "pin_default_text_selectable": False,
            "theme_color": "#ff22aa66",
        }
        defaults.update(kwargs)
        img = QImage(w, h, QImage.Format.Format_ARGB32)
        img.fill(QColor(color))
        pin = PinWindow(img, preferences=Settings(**defaults))
        pin.multi_select_manager = self.manager
        pin.move(pos[0], pos[1])
        pin.show()
        self.app.processEvents()
        self.widgets.append(pin)
        return pin

    def _send_mouse(
        self,
        pin: PinWindow,
        event_type: QEvent.Type,
        local_pt: QPointF,
        button: Qt.MouseButton,
        buttons: Qt.MouseButton | None = None,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        if buttons is None:
            buttons = button if event_type != QEvent.Type.MouseButtonRelease else Qt.MouseButton.NoButton
        global_pt = QPointF(pin.mapToGlobal(local_pt.toPoint()))
        ev = QMouseEvent(event_type, local_pt, global_pt, button, buttons, modifiers)
        QApplication.sendEvent(pin, ev)
        self.app.processEvents()

    def _send_wheel(
        self,
        pin: PinWindow,
        local_pt: QPointF,
        steps: int = 1,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        global_pt = QPointF(pin.mapToGlobal(local_pt.toPoint()))
        ev = QWheelEvent(
            local_pt,
            global_pt,
            QPoint(0, 0),
            QPoint(0, steps * 120),
            Qt.MouseButton.NoButton,
            modifiers,
            Qt.ScrollPhase.NoScrollPhase,
            False,
        )
        QApplication.sendEvent(pin, ev)
        self.app.processEvents()

    def test_defaults_and_18_mouse_actions_coexist_without_conflict_in_dialog(self):
        s = Settings()
        self.assertEqual(s.pin_mouse_drag_content, MOD_CTRL | TRIGGER_LEFT_DRAG)
        self.assertEqual(s.pin_mouse_multi_select, MOD_CTRL | TRIGGER_LEFT_CLICK)
        self.assertEqual(len(PIN_MOUSE_ACTION_SPECS), 18)
        s.validate()

        dialog = SettingsDialog(s)
        self.widgets.append(dialog)
        self.assertEqual(len(dialog.mouse_action_selectors), 18)
        for sel in dialog.mouse_action_selectors:
            self.assertIn(sel.state_kind(), ("ok", "none"))

        drag_sel = dialog.extra_controls["pin_mouse_drag_content"]
        multi_sel = dialog.extra_controls["pin_mouse_multi_select"]
        drag_sel.setValue(TRIGGER_MIDDLE_DRAG)
        multi_sel.setValue(MOD_ALT | TRIGGER_LEFT_CLICK)
        cand = dialog.candidate()
        self.assertEqual(cand.pin_mouse_drag_content, TRIGGER_MIDDLE_DRAG)
        self.assertEqual(cand.pin_mouse_multi_select, MOD_ALT | TRIGGER_LEFT_CLICK)
        cand.validate()

    def test_outward_content_drag_preview_scaling_d_drive_url_and_selected_text(self):
        # Verify large image (> 256px) scales down proportionally with 0.8 alpha (`0x1400d9b40`)
        large_img = QImage(640, 320, QImage.Format.Format_ARGB32)
        large_img.fill(QColor(200, 100, 50, 255))
        preview = build_drag_preview_pixmap(large_img)
        self.assertEqual(preview.width(), 256)
        self.assertEqual(preview.height(), 128)
        center_alpha = preview.toImage().pixelColor(128, 64).alpha()
        self.assertGreaterEqual(center_alpha, 195)
        self.assertLessEqual(center_alpha, 215)

        pin = self._make_pin(w=400, h=200)
        captured_drags: list = []
        pin.drag_exec_handler = lambda drag, actions: captured_drags.append((drag, actions))

        # Ctrl + Left Drag beyond threshold triggers QDrag export
        self._send_mouse(
            pin,
            QEvent.Type.MouseButtonPress,
            QPointF(50, 50),
            Qt.MouseButton.LeftButton,
            modifiers=Qt.KeyboardModifier.ControlModifier,
        )
        self._send_mouse(
            pin,
            QEvent.Type.MouseMove,
            QPointF(80, 75),
            Qt.MouseButton.NoButton,
            buttons=Qt.MouseButton.LeftButton,
            modifiers=Qt.KeyboardModifier.ControlModifier,
        )
        self._send_mouse(
            pin,
            QEvent.Type.MouseButtonRelease,
            QPointF(80, 75),
            Qt.MouseButton.LeftButton,
            modifiers=Qt.KeyboardModifier.ControlModifier,
        )

        self.assertEqual(len(captured_drags), 1)
        drag_obj, actions = captured_drags[0]
        self.assertEqual(actions, Qt.DropAction.CopyAction | Qt.DropAction.MoveAction)
        self.assertEqual(drag_obj.pixmap().width(), 256)
        self.assertEqual(drag_obj.pixmap().height(), 128)
        self.assertEqual(drag_obj.hotSpot(), QPoint(128, 64))
        mime = drag_obj.mimeData()
        self.assertTrue(mime.hasImage())
        self.assertTrue(mime.hasUrls())
        local_file = Path(mime.urls()[0].toLocalFile()).resolve()
        self.assertTrue(local_file.exists())
        self.assertEqual(local_file.drive.upper(), "D:")
        # Dragging must NOT toggle multi-select
        self.assertEqual(self.manager.count(), 0)

        # When inline OCR text is selected, outward drag exports selected text
        pin.text_selectable = True
        pin.set_ocr_result(
            OcrResult(
                lines=(
                    OcrLine(
                        text="拖出文字",
                        rect=PixelRect(10, 10, 120, 40),
                        words=(OcrWord("拖出文字", PixelRect(10, 10, 120, 40)),),
                        polygon=((10.0, 10.0), (130.0, 10.0), (130.0, 50.0), (10.0, 50.0)),
                    ),
                )
            )
        )
        self.assertTrue(pin.select_all_ocr_text())
        text_mime = pin.build_drag_mime_data()
        self.assertEqual(text_mime.text(), "拖出文字")

    def test_multi_select_auto_includes_last_active_renders_badge_and_syncs_move_zoom_opacity(self):
        pin_a = self._make_pin(pos=(100, 100))
        pin_b = self._make_pin(pos=(320, 100))
        pin_c = self._make_pin(pos=(540, 100))

        # Plain click on pin_a records it as `last_active_pin`
        self._send_mouse(pin_a, QEvent.Type.MouseButtonPress, QPointF(40, 40), Qt.MouseButton.LeftButton)
        self._send_mouse(pin_a, QEvent.Type.MouseButtonRelease, QPointF(40, 40), Qt.MouseButton.LeftButton)
        self.assertEqual(self.manager.last_active_pin(), pin_a)
        self.assertEqual(self.manager.count(), 0)

        # Ctrl + Left Click on pin_b (without drag) auto-includes pin_a and selects pin_b (`0x1400ae920`)
        self._send_mouse(
            pin_b,
            QEvent.Type.MouseButtonPress,
            QPointF(40, 40),
            Qt.MouseButton.LeftButton,
            modifiers=Qt.KeyboardModifier.ControlModifier,
        )
        self._send_mouse(
            pin_b,
            QEvent.Type.MouseButtonRelease,
            QPointF(40, 40),
            Qt.MouseButton.LeftButton,
            modifiers=Qt.KeyboardModifier.ControlModifier,
        )
        self.assertEqual(self.manager.selected_pins, (pin_a, pin_b))
        self.assertTrue(pin_a.multi_selected)
        self.assertTrue(pin_b.multi_selected)
        self.assertFalse(pin_c.multi_selected)

        # Verify top-right theme-color triangle badge is painted on selected pin
        rendered = QPixmap(pin_a.size())
        rendered.fill(Qt.GlobalColor.transparent)
        pin_a.render(rendered)
        content = pin_a.content_rect()
        top_right_px = rendered.toImage().pixelColor(round(content.right()) - 3, round(content.top()) + 3)
        self.assertEqual(top_right_px.name().lower(), "#22aa66")

        # Dragging pin_a moves pin_b by identical delta while pin_c stays still (`0x1400d9140`)
        start_a, start_b, start_c = QPoint(pin_a.pos()), QPoint(pin_b.pos()), QPoint(pin_c.pos())
        self._send_mouse(pin_a, QEvent.Type.MouseButtonPress, QPointF(50, 50), Qt.MouseButton.LeftButton)
        self._send_mouse(
            pin_a,
            QEvent.Type.MouseMove,
            QPointF(85, 70),
            Qt.MouseButton.NoButton,
            buttons=Qt.MouseButton.LeftButton,
        )
        self._send_mouse(pin_a, QEvent.Type.MouseButtonRelease, QPointF(85, 70), Qt.MouseButton.LeftButton)
        self.assertEqual(pin_a.pos() - start_a, QPoint(35, 20))
        self.assertEqual(pin_b.pos() - start_b, QPoint(35, 20))
        self.assertEqual(pin_c.pos(), start_c)
        # Dragging a selected pin keeps multi-selection intact!
        self.assertEqual(self.manager.selected_pins, (pin_a, pin_b))

        # Wheel zoom and Ctrl+Wheel opacity on pin_a propagate to pin_b (`0x1400b2730` / `0x1400de730`)
        self._send_wheel(pin_a, QPointF(50, 50), steps=2)
        self.assertAlmostEqual(pin_a.zoom, pin_b.zoom, places=3)
        self.assertAlmostEqual(pin_c.zoom, 1.0, places=3)

        self._send_wheel(pin_a, QPointF(50, 50), steps=-2, modifiers=Qt.KeyboardModifier.ControlModifier)
        self.assertAlmostEqual(pin_a.opacity, pin_b.opacity, places=3)
        self.assertAlmostEqual(pin_c.opacity, 1.0, places=3)

        # Plain click without drag on unselected pin_c clears multi-selection (`0x1400dc510` -> `0x1400ae760`)
        self._send_mouse(pin_c, QEvent.Type.MouseButtonPress, QPointF(40, 40), Qt.MouseButton.LeftButton)
        self._send_mouse(pin_c, QEvent.Type.MouseButtonRelease, QPointF(40, 40), Qt.MouseButton.LeftButton)
        self.assertEqual(self.manager.count(), 0)
        self.assertFalse(pin_a.multi_selected)
        self.assertFalse(pin_b.multi_selected)

    def test_multi_select_batch_close_prompt_and_dont_ask_again_persistence(self):
        pin1 = self._make_pin(pos=(100, 100), pin_confirmation_flags=15)
        pin2 = self._make_pin(pos=(300, 100), pin_confirmation_flags=15)
        self.manager.add_pin(pin1)
        self.manager.add_pin(pin2)
        self.assertFalse(load_multi_select_close_dont_ask())

        # Simulate realistic double-click sequence: Press -> Release -> DblClick -> Release
        pt = QPointF(50, 50)
        self._send_mouse(pin1, QEvent.Type.MouseButtonPress, pt, Qt.MouseButton.LeftButton)
        self._send_mouse(pin1, QEvent.Type.MouseButtonRelease, pt, Qt.MouseButton.LeftButton)
        # Single-click release transiently cleared selection, but immediate DblClick restores & prompts batch close
        self._send_mouse(pin1, QEvent.Type.MouseButtonDblClick, pt, Qt.MouseButton.LeftButton)
        self._send_mouse(pin1, QEvent.Type.MouseButtonRelease, pt, Qt.MouseButton.LeftButton)

        self.assertIsNotNone(pin1.confirm_dialog)
        dlg = pin1.confirm_dialog
        dlg.dont_ask_checkbox.setChecked(True)
        dlg.done(QDialog.DialogCode.Accepted)
        self.app.processEvents()
        # Process singleShot(0, _execute_batch_close)
        self.app.processEvents()

        self.assertTrue(load_multi_select_close_dont_ask())
        self.assertTrue(pin1._closed)
        self.assertTrue(pin2._closed)

        # Next multi-select close skips prompt because `MultiSelectCloseConfirm` is persisted
        pin3 = self._make_pin(pos=(100, 260), pin_confirmation_flags=15)
        pin4 = self._make_pin(pos=(300, 260), pin_confirmation_flags=15)
        self.manager.add_pin(pin3)
        self.manager.add_pin(pin4)
        self.assertTrue(pin3.request_close(source="click"))
        self.assertTrue(pin3._closed)
        self.assertTrue(pin4._closed)


if __name__ == "__main__":
    unittest.main()
