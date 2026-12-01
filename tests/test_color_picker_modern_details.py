"""Tests for #155 modern color picker details: slider wheel/knob colors, 5px helper QWindow & HSV units."""
from __future__ import annotations

import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPoint, QPointF, QSize, Qt
from PySide6.QtGui import QColor, QImage, QPainter, QWheelEvent
from PySide6.QtWidgets import QApplication

from ui.color_picker import (
    ModernColorDialog,
    PICK_HELPER_WINDOW_FLAGS,
    PICK_HELPER_WINDOW_SIZE,
)
from utils.settings import data_directory


def _wheel_event(pos: QPointF, angle_y: int, angle_x: int = 0) -> QWheelEvent:
    return QWheelEvent(
        pos,
        pos,
        QPoint(0, 0),
        QPoint(angle_x, angle_y),
        Qt.MouseButton.NoButton,
        Qt.KeyboardModifier.NoModifier,
        Qt.ScrollPhase.NoScrollPhase,
        False,
    )


class ModernColorPickerDetailsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self) -> None:
        work_root = data_directory().parent / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="color-modern-")
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()
        self.widgets: list[ModernColorDialog] = []

    def tearDown(self) -> None:
        for widget in self.widgets:
            widget.close()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def make_picker(self, color: str = "#803388ff", sampler=None) -> ModernColorDialog:
        dlg = ModernColorDialog(QColor(color), sampler=sampler)
        self.widgets.append(dlg)
        return dlg

    def test_slider_size_hint_wheel_step_and_horizontal_ignore(self) -> None:
        dlg = self.make_picker("#80ff0000")
        self.assertEqual(dlg.hue.sizeHint(), QSize(150, 13))
        self.assertEqual(dlg.alpha.sizeHint(), QSize(150, 13))
        self.assertEqual(dlg.state.opacity, 50)
        self.assertAlmostEqual(dlg.state.hue, 0.0, places=4)

        ev_up = _wheel_event(QPointF(40, 6), 120)
        dlg.hue.wheelEvent(ev_up)
        self.assertTrue(ev_up.isAccepted())
        self.assertAlmostEqual(dlg.state.hue, 0.01, places=4)

        ev_alpha_down = _wheel_event(QPointF(40, 6), -120)
        dlg.alpha.wheelEvent(ev_alpha_down)
        self.assertTrue(ev_alpha_down.isAccepted())
        self.assertEqual(dlg.state.opacity, 49)

        ev_horiz = _wheel_event(QPointF(40, 6), 0, angle_x=120)
        dlg.alpha.wheelEvent(ev_horiz)
        self.assertFalse(ev_horiz.isAccepted())
        self.assertEqual(dlg.state.opacity, 49)

    def test_slider_handle_fill_colors_and_paint_smoke(self) -> None:
        dlg = self.make_picker("#800080ff")
        dlg.hue.resize(180, 16)
        dlg.alpha.resize(180, 16)
        hue_fill = dlg.hue.handle_fill_color()
        self.assertEqual(hue_fill, QColor.fromHsvF(dlg.state.hue, 1.0, 1.0))

        dlg.set_opacity(0)
        self.assertEqual(dlg.alpha.handle_fill_color(), QColor(255, 255, 255))
        dlg.set_opacity(100)
        base = dlg.currentColor()
        self.assertEqual(
            dlg.alpha.handle_fill_color(),
            QColor(base.red(), base.green(), base.blue()),
        )
        dlg.set_opacity(50)
        blended = dlg.alpha.handle_fill_color()
        self.assertEqual(blended.alpha(), 255)
        self.assertGreater(blended.red(), base.red())

        # Render both sliders offscreen to ensure rounded clip path and knob strokes succeed cleanly.
        canvas = QImage(180, 16, QImage.Format.Format_ARGB32_Premultiplied)
        canvas.fill(Qt.GlobalColor.transparent)
        dlg.hue.render(canvas)
        dlg.alpha.render(canvas)

    def test_pick_helper_5px_qwindow_samples_before_repositioning_and_hides_on_finish(self) -> None:
        order: list[tuple[str, QPoint]] = []

        def recording_sampler(pt: QPoint) -> QColor:
            # At the moment of sampling, helper window must NOT yet be moved to (pt.x - 2, pt.y - 2)
            order.append(("sample", QPoint(pt)))
            return QColor("#ff123456")

        dlg = self.make_picker("#ffabcdef", sampler=recording_sampler)
        self.assertEqual(dlg._pick_window.size(), PICK_HELPER_WINDOW_SIZE)
        self.assertEqual(dlg._pick_window.flags(), PICK_HELPER_WINDOW_FLAGS)
        self.assertFalse(dlg._pick_window.isVisible())

        orig_set_pos = dlg._pick_window.setPosition

        def tracked_set_pos(pt: QPoint) -> None:
            order.append(("move_helper", QPoint(pt)))
            orig_set_pos(pt)

        with patch.object(dlg, "grabMouse"), patch.object(dlg, "grabKeyboard"), patch.object(
            dlg, "releaseMouse"
        ), patch.object(dlg, "releaseKeyboard"), patch.object(
            dlg._pick_window, "setPosition", side_effect=tracked_set_pos
        ), patch(
            "ui.color_picker.QCursor.pos", return_value=QPoint(300, 400)
        ):
            dlg.start_pick()
            self.assertTrue(dlg._picking)
            self.assertTrue(dlg._pick_window.isVisible())
            self.assertEqual(order[0], ("sample", QPoint(300, 400)))
            self.assertEqual(order[1], ("move_helper", QPoint(298, 398)))

            order.clear()
            with patch("ui.color_picker.QCursor.pos", return_value=QPoint(520, 610)):
                dlg.poll_pick()
            self.assertEqual(order[0], ("sample", QPoint(520, 610)))
            self.assertEqual(order[1], ("move_helper", QPoint(518, 608)))

            dlg.finish_pick(cancel=True)
            self.assertFalse(dlg._picking)
            self.assertFalse(dlg._pick_window.isVisible())
            self.assertEqual(dlg.currentColor().name(), "#abcdef")

    def test_hsv_static_channel_contract_and_button_defaults(self) -> None:
        dlg = self.make_picker("#ff4080c0")
        self.assertFalse(dlg.pick_button.autoDefault())
        self.assertFalse(dlg.pick_button.isDefault())
        self.assertFalse(dlg.cancel.autoDefault())
        self.assertFalse(dlg.cancel.isDefault())
        self.assertTrue(dlg.confirm.autoDefault())
        self.assertTrue(dlg.confirm.isDefault())

        dlg.format.setCurrentIndex(2)
        self.assertEqual([s.maximum() for s in dlg.channels], [360, 100, 100])
        dlg.channels[0].setValue(180)
        dlg.channels[1].setValue(80)
        dlg.channels[2].setValue(90)
        expected = QColor.fromHsv(180, 80, 90)
        self.assertEqual(dlg.currentColor().name(), expected.name())


if __name__ == "__main__":
    unittest.main()
