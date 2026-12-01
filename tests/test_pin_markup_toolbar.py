"""Tests for inline Pin markup toolbar, 7-tool drawing, export/hide gating & settings (#78, #118)."""
from __future__ import annotations

import os

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from dataclasses import replace
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from shiboken6 import isValid

from PySide6.QtCore import QEvent, QPoint, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.annotations import (
    EraserRectAnnotation,
    GeometryAnnotation,
    LineAnnotation,
    MosaicAnnotation,
    SerialAnnotation,
    StrokeAnnotation,
    TextAnnotation,
    load_mark_state,
)
from core.mouse_actions import (
    MOD_CTRL,
    PIN_MOUSE_ACTION_SPECS,
    TRIGGER_LEFT_CLICK,
    TRIGGER_NONE,
    TRIGGER_X1_CLICK,
)
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


class PinMarkupToolbarTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        root = Path(__file__).resolve().parents[1] / "work"
        self.temp = tempfile.TemporaryDirectory(dir=root, prefix="pin-markup-toolbar-")
        self.env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env_patch.start()
        self.widgets: list = []
        self.image = QImage(200, 160, QImage.Format.Format_ARGB32)
        self.image.fill(QColor("#ffffff"))
        # Paint a distinct pattern block so mosaic pixelation visibly alters local pixels
        for y in range(100, 140):
            for x in range(100, 140):
                self.image.setPixelColor(
                    x,
                    y,
                    QColor("#111111") if ((x + y) % 2 == 0) else QColor("#ffee00"),
                )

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
        defaults = {
            "pin_confirmation_flags": 0,
            "pin_default_text_selectable": False,
        }
        defaults.update(kwargs)
        pin = PinWindow(self.image.copy(), preferences=Settings(**defaults))
        pin.move(120, 120)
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

    def _drag_on_pin(
        self,
        pin: PinWindow,
        start_local: QPointF,
        end_local: QPointF,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        self._send_mouse(
            pin,
            QEvent.Type.MouseButtonPress,
            start_local,
            Qt.MouseButton.LeftButton,
            modifiers=modifiers,
        )
        mid = QPointF((start_local.x() + end_local.x()) * 0.5, (start_local.y() + end_local.y()) * 0.5)
        self._send_mouse(
            pin,
            QEvent.Type.MouseMove,
            mid,
            Qt.MouseButton.NoButton,
            buttons=Qt.MouseButton.LeftButton,
            modifiers=modifiers,
        )
        self._send_mouse(
            pin,
            QEvent.Type.MouseMove,
            end_local,
            Qt.MouseButton.NoButton,
            buttons=Qt.MouseButton.LeftButton,
            modifiers=modifiers,
        )
        self._send_mouse(
            pin,
            QEvent.Type.MouseButtonRelease,
            end_local,
            Qt.MouseButton.LeftButton,
            modifiers=modifiers,
        )

    def _send_key(
        self,
        pin: PinWindow,
        key: Qt.Key,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        ev = QKeyEvent(QEvent.Type.KeyPress, key, modifiers)
        QApplication.sendEvent(pin, ev)
        self.app.processEvents()

    def test_defaults_and_specs_registration(self):
        s = Settings()
        self.assertFalse(s.mark_remember_last_tool_pin)
        self.assertEqual(s.pin_mouse_mark_bar, TRIGGER_NONE)
        s.validate()
        spec_keys = [row[0] for row in PIN_MOUSE_ACTION_SPECS]
        self.assertIn("pin_mouse_mark_bar", spec_keys)
        self.assertEqual(len(PIN_MOUSE_ACTION_SPECS), 18)

    def test_markup_bar_penetration_mutual_exclusion_and_mouse_action_toggle(self):
        pin = self._make_pin(pin_mouse_mark_bar=TRIGGER_X1_CLICK)
        self.assertFalse(pin.is_markup_bar_visible())

        # Mouse action XButton1 toggles markup toolbar on and off (`0x1400da470` -> `0x1400c3800`)
        self._send_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(50, 50), Qt.MouseButton.XButton1)
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(50, 50), Qt.MouseButton.XButton1)
        self.assertTrue(pin.is_markup_bar_visible())
        self.assertIsNotNone(pin.markup_bar)
        self.assertTrue(pin.markup_bar.isVisible())

        self._send_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(50, 50), Qt.MouseButton.XButton1)
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(50, 50), Qt.MouseButton.XButton1)
        self.assertFalse(pin.is_markup_bar_visible())

        # Enabling click-through closes active markup bar and blocks reopening (`0x1400c3900`)
        self.assertTrue(pin.set_markup_bar_visible(True))
        pin.set_active_mark_tool("geometry")
        pin.set_click_through(True)
        self.assertFalse(pin.is_markup_bar_visible())
        self.assertIsNone(pin.active_mark_tool)
        self.assertFalse(pin.set_markup_bar_visible(True))

        pin.set_click_through(False)
        self.assertTrue(pin.set_markup_bar_visible(True))

    def test_remember_last_tool_in_pin_persists_across_pin_windows(self):
        # When disabled (default), opening markup bar starts with active_mark_tool == None
        pin1 = self._make_pin(mark_remember_last_tool_pin=False)
        pin1.set_markup_bar_visible(True)
        self.assertIsNone(pin1.active_mark_tool)
        pin1.set_active_mark_tool("arrow")
        self.assertIsNone(load_mark_state()["last_pin_tool"])

        # When enabled, selecting a tool persists `last_pin_tool` and restores on next open / next pin
        pin2 = self._make_pin(mark_remember_last_tool_pin=True)
        pin2.set_markup_bar_visible(True)
        self.assertIsNone(pin2.active_mark_tool)
        pin2.set_active_mark_tool("serial")
        self.assertEqual(load_mark_state()["last_pin_tool"], "serial")
        pin2.set_markup_bar_visible(False)

        pin3 = self._make_pin(mark_remember_last_tool_pin=True)
        pin3.set_markup_bar_visible(True)
        self.assertEqual(pin3.active_mark_tool, "serial")

        # If `mark_toolbar_buttons` hides the remembered slot, safely fall back to None
        pin4 = self._make_pin(
            mark_remember_last_tool_pin=True,
            mark_toolbar_buttons="geometry,arrow",
        )
        pin4.set_markup_bar_visible(True)
        self.assertIsNone(pin4.active_mark_tool)

    def test_seven_annotation_tools_undo_esc_and_shift_shortcuts_on_pin(self):
        pin = self._make_pin()
        pin.set_markup_bar_visible(True)
        m = pin.MARGIN

        # 1. Geometry rectangle
        pin.set_active_mark_tool("geometry")
        pin.set_mark_style(replace(pin.mark_style, color="#ef4444", geometry_filled=True))
        self._drag_on_pin(pin, QPointF(m + 10, m + 10), QPointF(m + 40, m + 35))
        self.assertEqual(len(pin.annotations.items), 1)
        self.assertIsInstance(pin.annotations.items[-1], GeometryAnnotation)

        # 2. Pencil stroke
        pin.set_active_mark_tool("pencil")
        self._drag_on_pin(pin, QPointF(m + 50, m + 20), QPointF(m + 90, m + 25))
        self.assertEqual(len(pin.annotations.items), 2)
        self.assertIsInstance(pin.annotations.items[-1], StrokeAnnotation)

        # 3. Arrow
        pin.set_active_mark_tool("arrow")
        self._drag_on_pin(pin, QPointF(m + 20, m + 60), QPointF(m + 80, m + 80))
        self.assertEqual(len(pin.annotations.items), 3)
        self.assertIsInstance(pin.annotations.items[-1], LineAnnotation)

        # 4. Inline Text
        pin.set_active_mark_tool("text")
        self._send_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(m + 15, m + 110), Qt.MouseButton.LeftButton)
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(m + 15, m + 110), Qt.MouseButton.LeftButton)
        self.assertIsNotNone(pin._mark_text_editor)
        pin._mark_text_editor.setText("贴图标注测试")
        self.assertTrue(pin.commit_mark_text_editor())
        self.assertEqual(len(pin.annotations.items), 4)
        self.assertIsInstance(pin.annotations.items[-1], TextAnnotation)

        # 5. Serial badge
        pin.set_active_mark_tool("serial")
        self._drag_on_pin(pin, QPointF(m + 150, m + 40), QPointF(m + 150, m + 40))
        self.assertEqual(len(pin.annotations.items), 5)
        self.assertIsInstance(pin.annotations.items[-1], SerialAnnotation)
        self.assertEqual(pin.annotations.items[-1].number, 1)

        # 6. Mosaic region
        pin.set_active_mark_tool("mosaic")
        self._drag_on_pin(pin, QPointF(m + 102, m + 102), QPointF(m + 135, m + 135))
        self.assertEqual(len(pin.annotations.items), 6)
        self.assertIsInstance(pin.annotations.items[-1], MosaicAnnotation)

        # 7. Rectangular eraser
        pin.set_active_mark_tool("eraser")
        pin.set_mark_style(replace(pin.mark_style, eraser_mode="rect"))
        self._drag_on_pin(pin, QPointF(m + 12, m + 12), QPointF(m + 25, m + 25))
        self.assertEqual(len(pin.annotations.items), 7)
        self.assertIsInstance(pin.annotations.items[-1], EraserRectAnnotation)

        # Ctrl+Z undoes last annotation without closing pin
        self._send_key(pin, Qt.Key.Key_Z, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual(len(pin.annotations.items), 6)

        # Shift+3 switches to arrow tool
        self._send_key(pin, Qt.Key.Key_3, Qt.KeyboardModifier.ShiftModifier)
        self.assertEqual(pin.active_mark_tool, "arrow")

        # Right-click in content exits active tool without opening menu
        self._send_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(m + 40, m + 40), Qt.MouseButton.RightButton)
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(m + 40, m + 40), Qt.MouseButton.RightButton)
        self.assertIsNone(pin.active_mark_tool)
        self.assertTrue(pin.is_markup_bar_visible())

        # Esc step-down: tool -> markup bar -> close pin
        pin.set_active_mark_tool("geometry")
        self._send_key(pin, Qt.Key.Key_Escape)
        self.assertIsNone(pin.active_mark_tool)
        self.assertTrue(pin.is_markup_bar_visible())
        self._send_key(pin, Qt.Key.Key_Escape)
        self.assertFalse(pin.is_markup_bar_visible())
        self.assertFalse(pin._closed)
        self._send_key(pin, Qt.Key.Key_Escape)
        self.assertTrue(pin._closed)

    def test_zoom_mapping_export_compositing_and_hide_annotations(self):
        pin = self._make_pin(pin_export_original=False)
        pin.set_zoom(2.0)
        pin.set_markup_bar_visible(True)
        pin.set_active_mark_tool("geometry")
        pin.set_mark_style(replace(pin.mark_style, color="#ef4444", geometry_filled=True))

        # At 2.0x zoom (offscreen DPR=1.0), local content offset (20, 20).. (60, 60) maps to source (10, 10)..(30, 30)
        m = pin.MARGIN
        self._drag_on_pin(pin, QPointF(m + 20, m + 20), QPointF(m + 60, m + 60))
        self.assertEqual(len(pin.annotations.items), 1)
        geo_item: GeometryAnnotation = pin.annotations.items[0]  # type: ignore[assignment]
        self.assertAlmostEqual(geo_item.rect.x, 10, delta=1)
        self.assertAlmostEqual(geo_item.rect.y, 10, delta=1)

        # Exported displayed image includes the filled red rectangle
        exported = pin.export_image()
        self.assertEqual(exported.pixelColor(20, 20).name(), "#ef4444")

        # Context menu exposes both "标注工具栏" and "隐藏标注" once annotations exist
        menu = pin.build_context_menu()
        titles = [act.text() for act in menu.actions()]
        self.assertIn("标注工具栏", titles)
        self.assertIn("隐藏标注", titles)
        menu.deleteLater()

        # Hiding annotations omits them from displayed export
        pin.set_hide_annotations(True)
        self.assertEqual(pin.export_image().pixelColor(20, 20).name(), "#ffffff")
        pin.set_hide_annotations(False)
        self.assertEqual(pin.export_image().pixelColor(20, 20).name(), "#ef4444")

        # `pin_export_original=True` always exports unmodified original image
        pin.set_preferences(replace(pin.preferences, pin_export_original=True))
        self.assertEqual(pin.export_image().pixelColor(20, 20).name(), "#ffffff")

        # Replacing pin image clears stale annotations
        new_img = QImage(120, 100, QImage.Format.Format_ARGB32)
        new_img.fill(QColor("#00aa55"))
        pin.replace_image(new_img)
        self.assertEqual(len(pin.annotations.items), 0)
        self.assertFalse(pin.hide_annotations)

    def test_settings_dialog_binds_remember_last_pin_tool_and_mouse_mark_bar(self):
        dialog = SettingsDialog(Settings())
        self.widgets.append(dialog)
        self.assertIn("mark_remember_last_tool_pin", dialog.extra_controls)
        self.assertIn("pin_mouse_mark_bar", dialog.extra_controls)

        chk = dialog.extra_controls["mark_remember_last_tool_pin"]
        sel = dialog.extra_controls["pin_mouse_mark_bar"]
        self.assertFalse(chk.isChecked())
        self.assertEqual(sel.value(), TRIGGER_NONE)

        chk.setChecked(True)
        sel.setValue(MOD_CTRL | TRIGGER_LEFT_CLICK)
        cand = dialog.candidate()
        self.assertTrue(cand.mark_remember_last_tool_pin)
        self.assertEqual(cand.pin_mouse_mark_bar, MOD_CTRL | TRIGGER_LEFT_CLICK)
        cand.validate()


if __name__ == "__main__":
    unittest.main()
