from __future__ import annotations

from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase

import shiboken6
from PySide6.QtCore import QBuffer, QByteArray, QEvent, QIODevice, QMargins, QMarginsF, QSize
from PySide6.QtGui import QColor, QColorSpace, QImage, QPageLayout, QPageSize
from PySide6.QtPdf import QPdfDocument
from PySide6.QtPrintSupport import QPrinter
from PySide6.QtWidgets import QApplication, QDialogButtonBox

from core.image_edit import (
    StripEditHistory, flip_image, pad_image, render_image_to_printer, rotate_image_90,
)
from core.image_resize import resize_image
from ui.image_edit_window import ImageEditWindow, _PaddingDialog, _ResizeDialog
from utils.settings import Settings


def sample():
    image = QImage(6, 4, QImage.Format.Format_ARGB32)
    image.fill(QColor(20, 30, 40, 120))
    image.setPixelColor(0, 0, QColor("red"))
    image.setPixelColor(5, 0, QColor("green"))
    image.setPixelColor(0, 3, QColor("blue"))
    image.setPixelColor(5, 3, QColor("yellow"))
    image.setDevicePixelRatio(1.5)
    image.setColorSpace(QColorSpace(QColorSpace.NamedColorSpace.SRgb))
    image.setDotsPerMeterX(1000)
    image.setDotsPerMeterY(4000)
    image.setText("Description", "Fixture")
    return image


class ImageEditToolsTests(TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        work_temp = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_temp.mkdir(parents=True, exist_ok=True)
        self.tmp = TemporaryDirectory(dir=work_temp, prefix="img-edit-parity-")
        self.root = Path(self.tmp.name)
        self.widgets = []

    def tearDown(self):
        for widget in reversed(self.widgets):
            if shiboken6.isValid(widget):
                widget.close()
                widget.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.tmp.cleanup()

    def test_exact_quarter_turn_and_flip_keep_alpha_and_profile(self):
        image = sample()
        cw = rotate_image_90(image, clockwise=True)
        ccw = rotate_image_90(image, clockwise=False)
        self.assertEqual(cw.size(), QSize(4, 6))
        self.assertEqual(cw.pixelColor(3, 0), QColor("red"))
        self.assertEqual(ccw.pixelColor(0, 5), QColor("red"))
        self.assertEqual(cw.pixelColor(2, 1), QColor(20, 30, 40, 120))
        self.assertEqual((cw.dotsPerMeterX(), cw.dotsPerMeterY()), (4000, 1000))
        h = flip_image(image, horizontal=True)
        v = flip_image(image, horizontal=False)
        self.assertEqual(h.pixelColor(5, 0), QColor("red"))
        self.assertEqual(v.pixelColor(0, 3), QColor("red"))
        for result in (cw, ccw, h, v):
            self.assertEqual(result.devicePixelRatio(), 1.5)
            self.assertEqual(result.colorSpace(), image.colorSpace())
            self.assertEqual(result.text("Description"), "Fixture")

    def test_padding_offsets_and_resize_budget(self):
        source = sample()
        border = QColor(90, 80, 70, 60)
        padded = pad_image(source, QMargins(2, 1, 3, 4), border)
        self.assertEqual(padded.size(), QSize(11, 9))
        self.assertEqual(padded.pixelColor(0, 0), border)
        self.assertEqual(padded.pixelColor(2, 1), QColor("red"))
        self.assertEqual(padded.pixelColor(3, 2), source.pixelColor(1, 1))
        self.assertEqual(padded.devicePixelRatio(), source.devicePixelRatio())
        self.assertEqual(padded.colorSpace(), source.colorSpace())
        scaled = resize_image(padded, 22, 18)
        self.assertEqual(scaled.size(), QSize(22, 18))
        self.assertEqual(scaled.text("Description"), "Fixture")
        with self.assertRaises(ValueError):
            resize_image(source, 99999, 99999)
        with self.assertRaises(ValueError):
            pad_image(source, QMargins(-1, 0, 0, 0), border)

    def test_history_is_isolated_and_new_edit_clears_redo(self):
        history = StripEditHistory(sample(), max_steps=2)
        self.assertFalse(history.is_modified)
        returned = history.current
        returned.fill(QColor("black"))
        self.assertEqual(history.current.pixelColor(0, 0), QColor("red"))
        modified = rotate_image_90(history.current, clockwise=True)
        history.commit(modified)
        modified.fill(QColor("black"))
        self.assertEqual(history.current.size(), QSize(4, 6))
        history.undo()
        self.assertFalse(history.is_modified)
        self.assertTrue(history.can_redo)
        history.commit(resize_image(history.current, 12, 8))
        self.assertFalse(history.can_redo)
        history.reset_to_initial()
        self.assertFalse(history.is_modified)
        self.assertEqual(history.undo().size(), QSize(12, 8))

    def test_toolbar_edits_share_canvas_history_and_delivery(self):
        window = ImageEditWindow(sample(), Settings())
        self.widgets.append(window)
        window.transform_buttons["rotate_cw"].click()
        window.transform_buttons["flip_vertical"].click()
        self.assertTrue(window.pad_current(QMargins(1, 2, 3, 4), QColor("white")))
        self.assertTrue(window.resize_current(40, 50))
        self.assertIn("40 × 50", window.size_label.text())
        self.assertTrue(window.undo())
        self.assertEqual(window.current_image.size(), QSize(8, 12))
        self.assertTrue(window.undo())
        self.assertEqual(window.current_image.size(), QSize(4, 6))
        self.assertTrue(window.redo())
        self.assertEqual(window.current_image.size(), QSize(8, 12))
        sent = []
        window.action_triggered.connect(lambda image, token: sent.append((image.size(), token)))
        window.trigger_action("print")
        self.assertEqual(sent, [(QSize(8, 12), "print")])

    def test_resize_forms_use_percent_lock_and_validate_output(self):
        window = ImageEditWindow(sample(), Settings(max_capture_pixels=120))
        self.widgets.append(window)
        dialog = _ResizeDialog(window.current_image, 120, window)
        self.widgets.append(dialog)
        dialog.width_input.setValue(12)
        self.assertEqual(dialog.pixel_size, (12, 8))
        dialog.units.setCurrentIndex(1)
        self.assertEqual(dialog.state.width, 200)
        dialog.height_input.setValue(50)
        self.assertEqual(dialog.pixel_size, (3, 2))
        accepted = dialog.buttons.button(QDialogButtonBox.StandardButton.Ok)
        self.assertTrue(accepted.isEnabled())
        dialog.height_input.setValue(300)
        self.assertFalse(accepted.isEnabled())
        padding = _PaddingDialog(window.current_image, 120, window)
        self.widgets.append(padding)
        accepted = padding.buttons.button(QDialogButtonBox.StandardButton.Ok)
        self.assertFalse(accepted.isEnabled())
        padding.edges[0].setValue(2)
        self.assertTrue(accepted.isEnabled())
        self.assertEqual(padding.margins.left(), 2)

    def test_pdf_margin_placement_with_both_printer_origins(self):
        image = QImage(300, 120, QImage.Format.Format_RGB32)
        image.fill(QColor("red"))
        for full in (False, True):
            with self.subTest(full=full):
                printer = QPrinter()
                printer.setResolution(96)
                printer.setOutputFormat(QPrinter.OutputFormat.PdfFormat)
                output = self.root / f"margins-{int(full)}.pdf"
                printer.setOutputFileName(str(output))
                layout = QPageLayout(QPageSize(QPageSize.PageSizeId.A5), QPageLayout.Orientation.Landscape,
                                     QMarginsF(12, 8, 27, 18), QPageLayout.Unit.Millimeter)
                self.assertTrue(printer.setPageLayout(layout))
                printer.setFullPage(full)
                target = render_image_to_printer(image, printer)
                x, y = round(target.left()), round(target.center().y())
                bounds = layout.fullRectPixels(printer.resolution()).size()
                document = QPdfDocument()
                data = QBuffer()
                data.setData(QByteArray(output.read_bytes()))
                self.assertTrue(data.open(QIODevice.OpenModeFlag.ReadOnly))
                try:
                    document.load(data)
                    self.assertEqual(document.status(), QPdfDocument.Status.Ready)
                    raster = document.render(0, bounds)
                    self.assertGreater(raster.pixelColor(x + 5, y).red(), 200)
                    self.assertLess(raster.pixelColor(x + 5, y).green(), 50)
                    outside = raster.pixelColor(x - 5, y)
                    self.assertTrue(outside.alpha() == 0 or outside.green() > 200)
                finally:
                    document.close()
                    shiboken6.delete(document)
                    data.close()
