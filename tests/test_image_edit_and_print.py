"""Offline tests for Batch 56 `ImageEditWindow` (Strip Delete), `Print` (`QPrinter`), and #72 `AutoSave` bit 64."""
from __future__ import annotations

import os

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from shiboken6 import isValid
from PySide6.QtCore import QEvent, QRectF
from PySide6.QtGui import QColor, QImage, QPainter
from PySide6.QtPrintSupport import QPrinter
from PySide6.QtWidgets import QApplication

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.image_edit import (
    StripDeleteMode,
    StripEditHistory,
    apply_strip_delete,
    compute_print_target_rect,
    print_qimage,
)
from main import Controller
from ui.image_edit_window import ImageEditWindow
from ui.theme import apply_theme
from utils.settings import Settings


class ImageEditAndPrintTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        root = Path(__file__).resolve().parents[1] / "work"
        self.temp = tempfile.TemporaryDirectory(dir=root, prefix="image-edit-print-test-")
        self.env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env_patch.start()
        self.widgets: list = []
        self.controllers: list[Controller] = []

    def tearDown(self):
        for ctrl in self.controllers:
            ctrl.shutdown()
        for w in self.widgets:
            if isValid(w):
                w.close()
                w.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env_patch.stop()
        self.temp.cleanup()

    def test_horizontal_and_vertical_strip_delete_pixel_stitching_and_dpr_preservation(self):
        # Build a 120x90 3-band horizontal image: Red [0..30), Green [30..60), Blue [60..90)
        h_img = QImage(120, 90, QImage.Format.Format_ARGB32)
        p = QPainter(h_img)
        p.fillRect(0, 0, 120, 30, QColor(220, 38, 38))
        p.fillRect(0, 30, 120, 30, QColor(22, 163, 74))
        p.fillRect(0, 60, 120, 30, QColor(37, 99, 235))
        p.end()

        # Remove middle green band [30..60) -> 120x60 with Red directly touching Blue at y=30
        stitched_h = apply_strip_delete(h_img, QRectF(0, 30, 120, 30), StripDeleteMode.HORIZONTAL)
        self.assertIsNotNone(stitched_h)
        self.assertEqual((stitched_h.width(), stitched_h.height()), (120, 60))
        self.assertEqual(stitched_h.pixelColor(60, 29).red(), 220)
        self.assertEqual(stitched_h.pixelColor(60, 30).blue(), 235)

        # Full-height deletion must safely return None (`0x14007dc50` guard)
        self.assertIsNone(apply_strip_delete(h_img, QRectF(0, 0, 120, 90), StripDeleteMode.HORIZONTAL))

        # High-DPI (dpr=2.0) vertical strip delete: logical width 60 (physical 120px)
        v_img = QImage(120, 60, QImage.Format.Format_ARGB32)
        vp = QPainter(v_img)
        vp.fillRect(0, 0, 40, 60, QColor(220, 38, 38))
        vp.fillRect(40, 0, 40, 60, QColor(22, 163, 74))
        vp.fillRect(80, 0, 40, 60, QColor(37, 99, 235))
        vp.end()
        v_img.setDevicePixelRatio(2.0)

        # Logical [20..40) maps to physical [40..80) green vertical strip
        stitched_v = apply_strip_delete(v_img, QRectF(20, 0, 20, 30), StripDeleteMode.VERTICAL)
        self.assertIsNotNone(stitched_v)
        self.assertEqual(stitched_v.devicePixelRatio(), 2.0)
        self.assertEqual((stitched_v.width(), stitched_v.height()), (80, 60))
        self.assertEqual(stitched_v.pixelColor(39, 30).red(), 220)
        self.assertEqual(stitched_v.pixelColor(40, 30).blue(), 235)
        self.assertIsNone(apply_strip_delete(v_img, QRectF(0, 0, 60, 30), StripDeleteMode.VERTICAL))

    def test_image_edit_window_crop_button_undo_redo_and_actions(self):
        img = QImage(200, 160, QImage.Format.Format_ARGB32)
        img.fill(QColor(255, 255, 255))
        win = ImageEditWindow(img, Settings())
        self.widgets.append(win)
        win.show()
        self.app.processEvents()

        self.assertEqual(win.canvas.crop_button.objectName(), "stripDeleteCropButton")
        self.assertTrue(win.canvas.crop_button.isHidden())

        # Select horizontal strip [40..90) -> floating "裁切" button appears
        win.canvas.set_strip_selection(QRectF(0, 40, 200, 50))
        self.assertFalse(win.canvas.crop_button.isHidden())

        win.canvas.crop_button.click()
        self.assertEqual((win.current_image.width(), win.current_image.height()), (200, 110))
        self.assertTrue(win.undo_btn.isEnabled())
        self.assertIn("200 × 110 px", win.size_label.text())

        # Switch to vertical mode and crop [50..80) -> 170x110
        win.vert_btn.click()
        win.canvas.set_strip_selection(QRectF(50, 0, 30, 110))
        win.canvas.crop_button.click()
        self.assertEqual((win.current_image.width(), win.current_image.height()), (170, 110))

        # Undo twice -> back to 200x160; Redo once -> 200x110
        self.assertTrue(win.undo())
        self.assertEqual((win.current_image.width(), win.current_image.height()), (200, 110))
        self.assertTrue(win.undo())
        self.assertEqual((win.current_image.width(), win.current_image.height()), (200, 160))
        self.assertTrue(win.redo())
        self.assertEqual((win.current_image.width(), win.current_image.height()), (200, 110))

        triggered: list[tuple[tuple[int, int], str]] = []
        win.action_triggered.connect(lambda im, act: triggered.append(((im.width(), im.height()), act)))
        win.action_buttons["copy_close"].click()
        self.assertEqual(triggered, [((200, 110), "copy_close")])

    def test_proportional_printer_rendering_to_pdf_and_offscreen_safety(self):
        # Aspect-ratio fit & centering math
        target = compute_print_target_rect((400, 200), QRectF(10, 20, 800, 1000))
        self.assertAlmostEqual(target.width(), 800.0)
        self.assertAlmostEqual(target.height(), 400.0)
        self.assertAlmostEqual(target.x(), 10.0)
        self.assertAlmostEqual(target.y(), 320.0)

        sample = QImage(300, 180, QImage.Format.Format_ARGB32)
        sample.fill(QColor(37, 99, 235))

        # Under offscreen without custom dialog_runner, print_qimage safely returns False without blocking
        self.assertFalse(print_qimage(sample))

        # With PDF output runner on D-drive, renders a real multi-KB PDF document cleanly
        pdf_out = Path(self.temp.name) / "printed_output.pdf"

        def _pdf_runner(printer: QPrinter, _parent) -> bool:
            printer.setOutputFormat(QPrinter.OutputFormat.PdfFormat)
            printer.setOutputFileName(str(pdf_out))
            return True

        self.assertTrue(print_qimage(sample, dialog_runner=_pdf_runner))
        self.assertTrue(pdf_out.exists() and pdf_out.stat().st_size > 200)

    def test_controller_image_edit_action_auto_save_bit_64_and_print_end_to_end(self):
        auto_dir = Path(self.temp.name) / "auto_saves"
        auto_dir.mkdir(parents=True, exist_ok=True)
        prefs = Settings(
            desktop_toolbar_mode=2,
            capture_function_buttons="image_edit:0,print:0,copy:0,cancel:0",
            save_auto_enabled=True,
            save_auto_types=64,  # Bit 64 ONLY -> triggers specifically on Action 17 (`image_edit`)!
            save_auto_template=str(auto_dir / "auto_$yyyy$.png"),
        )
        ctrl = Controller(self.app, prefs, archive_root=Path(self.temp.name))
        self.controllers.append(ctrl)

        pdf_out = Path(self.temp.name) / "ctrl_print.pdf"

        def _runner(printer: QPrinter, _parent) -> bool:
            printer.setOutputFormat(QPrinter.OutputFormat.PdfFormat)
            printer.setOutputFileName(str(pdf_out))
            return True

        ctrl._print_dialog_runner = _runner

        geo = self.app.primaryScreen().geometry()
        canvas_img = QImage(geo.size(), QImage.Format.Format_ARGB32)
        canvas_img.fill(QColor(22, 163, 74))
        mapping = ScreenMapping(
            self.app.primaryScreen().name(),
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        frame = ScreenFrame(mapping, canvas_img, "synthetic")

        saved_files: list[Path] = []
        ctrl.saves.completed.connect(lambda res: saved_files.append(res.path))

        # 1) Commit `image_edit` -> opens `ImageEditWindow` AND triggers AutoSave bit 64!
        with (
            patch.object(ctrl.service, "capture", side_effect=lambda _b: ctrl.captured([frame], {})),
            patch("ui.overlay.cursor_position", return_value=(80, 80)),
        ):
            ctrl.start_capture()
            self.app.processEvents()
            ctrl.session.selection = PixelRect(10, 10, 160, 120)
            ctrl.session.commit("image_edit")

        deadline = 40
        while deadline > 0 and not saved_files:
            self.app.processEvents()
            QEvent.Type.None_
            import time as _t

            _t.sleep(0.02)
            deadline -= 1

        self.assertEqual(len(ctrl.image_edit_windows), 1)
        self.assertEqual(len(saved_files), 1)
        self.assertTrue(saved_files[0].exists())

        # Trigger "pin" & "print" from ImageEditWindow actions bar -> creates pin and prints PDF
        edit_win = ctrl.image_edit_windows[0]
        edit_win.trigger_action("print")
        self.assertTrue(pdf_out.exists() and pdf_out.stat().st_size > 200)
        edit_win.trigger_action("pin")
        self.app.processEvents()
        self.assertEqual(len(ctrl.pins), 1)

        # Verify migration ledger #72 is now upgraded to "已接入，原版现场待核对"
        ledger_path = Path(__file__).resolve().parents[1] / "docs" / "settings-migration.json"
        ledger = json.loads(ledger_path.read_text(encoding="utf-8"))
        row_72 = next(r for r in ledger["rows"] if r["id"] == 72)
        self.assertTrue(row_72["status"].startswith("已接入"))


if __name__ == "__main__":
    unittest.main()
