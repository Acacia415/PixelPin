"""Tests for A4 toolbar button arrangement: multi-column grouping, + new column, recycle drop & drag placeholder."""
from __future__ import annotations

import os

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from PySide6.QtCore import QByteArray, QEvent, QMimeData, QPoint, QPointF, Qt
from PySide6.QtGui import QColor, QDropEvent, QImage
from PySide6.QtWidgets import QApplication, QLabel, QWidget

from core.annotations import (
    DEFAULT_MARK_TOOLBAR_BUTTONS,
    TOOL_SLOTS,
    format_mark_toolbar_columns,
    parse_mark_toolbar_buttons,
    parse_mark_toolbar_columns,
)
from ui.capture_toolbar import CaptureToolbar
from ui.function_buttons_dialog import DRAG_PLACEHOLDER_STYLESHEET, FunctionButtonsEditorDialog
from ui.mark_buttons_dialog import (
    MIME_MARK_COLUMN,
    MIME_MARK_SLOT,
    MarkButtonsEditorDialog,
)
from ui.pin import PinWindow
from ui.theme import apply_theme


class ToolbarButtonArrangementDragTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self) -> None:
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp-agy"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="toolbar-arrange-")
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self._tmp.name})
        self._env.start()
        self.widgets: list[QWidget] = []

    def tearDown(self) -> None:
        for w in self.widgets:
            w.close()
            w.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self._env.stop()
        self._tmp.cleanup()

    def test_column_parser_formatter_backward_compatibility_and_strict_checks(self) -> None:
        cols = parse_mark_toolbar_columns(DEFAULT_MARK_TOOLBAR_BUTTONS, strict=True)
        self.assertEqual(cols, tuple((s,) for s in TOOL_SLOTS))
        self.assertEqual(format_mark_toolbar_columns(cols), DEFAULT_MARK_TOOLBAR_BUTTONS)

        merged_raw = "geometry+spotlight,pencil,arrow+serial,text,mosaic"
        merged_cols = parse_mark_toolbar_columns(merged_raw, strict=True)
        self.assertEqual(
            merged_cols,
            (("geometry", "spotlight"), ("pencil",), ("arrow", "serial"), ("text",), ("mosaic",)),
        )
        self.assertEqual(format_mark_toolbar_columns(merged_cols), merged_raw)
        self.assertEqual(
            parse_mark_toolbar_buttons(merged_raw, strict=True),
            ("geometry", "spotlight", "pencil", "arrow", "serial", "text", "mosaic"),
        )

        for bad in ("geometry++pencil", "geometry+geometry", "geometry+unknown", "geometry,,arrow"):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                parse_mark_toolbar_columns(bad, strict=True)

    def test_mark_buttons_multi_column_drop_merge_split_and_recycle(self) -> None:
        dlg = MarkButtonsEditorDialog(DEFAULT_MARK_TOOLBAR_BUTTONS)
        self.widgets.append(dlg)
        self.assertEqual(len(dlg.columns()), len(TOOL_SLOTS))
        self.assertIsNotNone(dlg.findChild(QWidget, "ColumnsContainer"))
        self.assertIsNotNone(dlg.findChild(QWidget, "NewEditItemColumn"))
        self.assertIsNotNone(dlg.findChild(QWidget, "PlusIconLabel"))
        self.assertIsNotNone(dlg.findChild(QWidget, "RecycleColumn"))

        # Simulate dropping 'spotlight' onto column 0 ('geometry') to form a stacked column
        col0 = dlg._column_widgets[0]
        mime_slot = QMimeData()
        mime_slot.setData(MIME_MARK_SLOT, QByteArray(b"spotlight"))
        drop_merge = QDropEvent(
            QPointF(20, 60),
            Qt.DropAction.MoveAction,
            mime_slot,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        col0.dropEvent(drop_merge)
        self.assertEqual(dlg.columns()[0], ("geometry", "spotlight"))
        self.assertIn("geometry+spotlight", dlg.value())

        # Simulate dropping 'spotlight' onto NewEditItemColumn ('+') to split it out as a standalone column at right
        new_col = dlg._new_column_widget
        assert new_col is not None
        drop_split = QDropEvent(
            QPointF(20, 40),
            Qt.DropAction.MoveAction,
            mime_slot,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        new_col.dropEvent(drop_split)
        self.assertEqual(dlg.columns()[0], ("geometry",))
        self.assertEqual(dlg.columns()[-1], ("spotlight",))

        # Simulate column swap via MIME_MARK_COLUMN drop
        mime_col = QMimeData()
        mime_col.setData(MIME_MARK_COLUMN, QByteArray(b"2"))
        drop_col = QDropEvent(
            QPointF(10, 10),
            Qt.DropAction.MoveAction,
            mime_col,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        dlg._column_widgets[0].dropEvent(drop_col)
        self.assertEqual(dlg.columns()[0], ("arrow",))

        # Simulate dropping 'eraser' into RecycleColumn
        recycle_card = dlg.findChild(QWidget, "RecycleColumn")
        assert recycle_card is not None
        mime_eraser = QMimeData()
        mime_eraser.setData(MIME_MARK_SLOT, QByteArray(b"eraser"))
        drop_recycle = QDropEvent(
            QPointF(30, 20),
            Qt.DropAction.MoveAction,
            mime_eraser,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        recycle_card.dropEvent(drop_recycle)
        self.assertIn("eraser", dlg.recycled_slots())
        self.assertNotIn("eraser", dlg.active_slots())

        dlg.restore_defaults()
        self.assertEqual(dlg.value(), DEFAULT_MARK_TOOLBAR_BUTTONS)

    def test_capture_and_pin_toolbars_cycle_merged_column_slots(self) -> None:
        host = QWidget()
        self.widgets.append(host)
        tb = CaptureToolbar(host)
        tb.set_visible_tool_slots("serial+eraser,geometry")
        self.assertEqual(tb.tool_columns, (("serial", "eraser"), ("geometry",)))
        self.assertFalse(tb.tool_buttons["serial"].isHidden())
        self.assertTrue(tb.tool_buttons["eraser"].isHidden())
        # 'serial' normally has_caret=False, but in a merged column it gains a caret!
        self.assertTrue(tb.tool_buttons["serial"].has_caret)

        selected_tools: list[object] = []
        tb.tool_selected.connect(selected_tools.append)
        tb._on_submode_cycled("serial")
        self.assertEqual(selected_tools[-1], "eraser")
        self.assertFalse(tb.tool_buttons["eraser"].isHidden())
        self.assertTrue(tb.tool_buttons["serial"].isHidden())

        # Also verify PinMarkupToolbar supports the exact same merged column behavior
        from core.geometry import PixelRect

        from ui.pin_markup_toolbar import PinMarkupToolbar

        img = QImage(120, 80, QImage.Format.Format_ARGB32)
        img.fill(QColor("#ffffff"))
        pin = PinWindow(img, PixelRect(40, 40, 120, 80))
        self.widgets.append(pin)
        pm = PinMarkupToolbar(pin)
        self.widgets.append(pm)
        pm.set_visible_tool_slots("serial+spotlight,arrow")
        self.assertEqual(pm.tool_columns, (("serial", "spotlight"), ("arrow",)))
        self.assertTrue(pm.tool_buttons["serial"].has_caret)
        pm._on_submode_cycled("serial")
        self.assertFalse(pm.tool_buttons["spotlight"].isHidden())

    def test_function_buttons_handle_action_icons_and_drag_placeholder_lifecycle(self) -> None:
        dlg = FunctionButtonsEditorDialog()
        self.widgets.append(dlg)
        dlg.setAttribute(Qt.WidgetAttribute.WA_DontShowOnScreen)
        dlg.show()
        self.app.processEvents()

        first_row = dlg._row_widgets[0]
        self.assertEqual(first_row.handle_icon.cursor().shape(), Qt.CursorShape.SizeAllCursor)
        self.assertIsNotNone(first_row.findChild(QLabel, "ActionIcon"))
        self.assertFalse(first_row.action_icon.pixmap().isNull())

        # The original row remains visible and keeps its drag handle alive.
        start_gp = first_row.mapToGlobal(QPoint(10, 10))
        dlg._on_row_drag_started(first_row, start_gp)
        self.assertIs(dlg._dragged_row, first_row)
        self.assertIn(DRAG_PLACEHOLDER_STYLESHEET, first_row.styleSheet())
        self.assertTrue(first_row.isVisible())
        dlg._on_row_drag_finished(first_row)
        self.assertIs(dlg._row_widgets[0], first_row)
        self.assertTrue(first_row.isVisible())

        # Move below row 3 -> shifts placeholder index and finishes at new order
        third_gp = dlg._row_widgets[3].mapToGlobal(QPoint(10, dlg._row_widgets[3].height() + 6))
        dlg._on_row_drag_started(first_row, start_gp)
        dlg._on_row_drag_moved(first_row, third_gp)
        self.assertGreater(dlg._drag_placeholder_index, 0)
        moved_action = first_row.action
        dlg._on_row_drag_finished(first_row)
        self.assertIsNone(dlg._dragged_row)
        self.assertNotEqual(dlg.entries()[0][0], moved_action)
        self.assertIn(first_row, dlg._row_widgets)
        self.assertTrue(all(row.isVisible() for row in dlg._row_widgets))


if __name__ == "__main__":
    unittest.main()
