"""Real image metadata output and offscreen native-handoff boundaries."""
from __future__ import annotations

from contextlib import contextmanager
from datetime import datetime, timezone
from io import BytesIO
from pathlib import Path
import struct
import tempfile
from threading import Event
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from PIL import Image
from PySide6.QtCore import QEvent, QObject, QRect, Signal
from PySide6.QtGui import QColor, QColorSpace, QImage
from PySide6.QtWidgets import QApplication
from shiboken6 import isValid

from core.image_export import encode_image_bytes, export_image
from core.native_save_dialog import pick_save_path, validate_save_selection
from core.save_preview import prepare_output
from ui.save_dialog import ModernSaveDialog, _initial_save_geometry
from utils.settings import Settings


class _PreviewService(QObject):
    ready = Signal(object, object, str)

    def submit(self, *_):
        return Event()


class SaveMetadataTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        work_temp = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_temp.mkdir(parents=True, exist_ok=True)
        self.tmp = tempfile.TemporaryDirectory(dir=work_temp, prefix="save-metadata-")
        self.root = Path(self.tmp.name)
        self.windows = []
        self.image = QImage(18, 12, QImage.Format.Format_RGBA8888)
        self.image.fill(QColor("#c04375a6"))
        self.image.setDotsPerMeterX(3000)
        self.image.setDotsPerMeterY(3600)
        self.image.setDevicePixelRatio(2)
        self.image.setColorSpace(QColorSpace(QColorSpace.NamedColorSpace.DisplayP3))
        self.profile = bytes(self.image.colorSpace().iccProfile())

    def tearDown(self):
        for window in self.windows:
            if isValid(window):
                window.close()
                window.deleteLater()
        self.app.processEvents()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.tmp.cleanup()

    def make_dialog(self, format_name):
        dialog = ModernSaveDialog(
            self.image, self.root / f"example.{format_name}", format_name,
            Settings(save_write_exif=True), _PreviewService(),
        )
        self.windows.append(dialog)
        dialog.directory.setText(str(self.root))
        return dialog

    def test_dpi_is_format_specific_and_original_image_is_untouched(self):
        png = encode_image_bytes(self.image, "png", write_exif=True)
        start = png.index(b"pHYs") + 4
        self.assertEqual(struct.unpack_from(">IIB", png, start), (6000, 6000, 1))
        for suffix in ("jpg", "bmp"):
            with self.subTest(suffix=suffix), Image.open(
                BytesIO(encode_image_bytes(self.image, suffix))
            ) as result:
                self.assertAlmostEqual(result.info["dpi"][0], 152.4, places=1)
                self.assertAlmostEqual(result.info["dpi"][1], 182.88, places=1)
        with Image.open(BytesIO(encode_image_bytes(self.image, "tif"))) as result:
            self.assertEqual(result.info["dpi"], (300, 300))
            self.assertEqual(result.tag_v2[259], 5)  # TIFF LZW compression
            self.assertEqual(result.info["icc_profile"], self.profile)
            self.assertEqual(result.convert("RGBA").getpixel((0, 0)), (67, 117, 166, 192))
        self.assertEqual((self.image.dotsPerMeterX(), self.image.dotsPerMeterY()), (3000, 3600))
        self.assertEqual(self.image.devicePixelRatio(), 2)

    def test_icc_is_independent_of_optional_exif(self):
        timestamp = datetime(2026, 11, 29, 9, 0, tzinfo=timezone.utc)
        for fmt in ("png", "jpg", "webp", "avif"):
            for write_exif in (False, True):
                with self.subTest(fmt=fmt, exif=write_exif):
                    path = self.root / f"{fmt}-{write_exif}.{fmt}"
                    export_image(self.image, path, write_exif=write_exif, exif_timestamp=timestamp)
                    with Image.open(path) as result:
                        self.assertEqual(result.info.get("icc_profile"), self.profile)
                        exif = result.getexif()
                        self.assertEqual(exif.get(306), "2026:11:29 09:00:00" if write_exif else None)
                        if write_exif:
                            sub = exif.get_ifd(0x8769)
                            self.assertEqual((sub[0xA002], sub[0xA003]), (18, 12))

    def test_native_format_uses_selected_index_and_preserves_typed_alias(self):
        captured = []
        selected = self.root / "photo.v1.JPEG"

        @contextmanager
        def native(*args):
            yield object(), object()

        def record(_dialog, slot, _message, types=(), args=()):
            captured.append((slot, args))
            if slot == 6:
                args[0]._obj.value = 2

        with (
            patch("core.native_save_dialog._dialog", native),
            patch("core.native_save_dialog._call", record),
            patch("core.native_save_dialog._selected_path", return_value=selected),
        ):
            path, label = pick_save_path(self.root / "seed.png", "png", formats=("png", "jpeg"))
        self.assertEqual(Path(path), selected)
        self.assertIn("*.jpeg", label)
        self.assertIn((5, (1,)), captured)
        self.assertIn((22, ("png",)), captured)
        self.assertEqual(validate_save_selection(self.root / "map.tif", ("tiff",)).name, "map.tif")
        for name in ("map", "map.png", "NUL.tif"):
            with self.assertRaises(ValueError):
                validate_save_selection(self.root / name, ("tiff",))

    def test_modern_window_handoff_cancels_discards_stale_preview_and_commits_current_payload(self):
        dialog = self.make_dialog("tiff")
        prepared = prepare_output(self.image, dialog._options, lambda: False)
        dialog.prepared = prepared
        dialog._show_preview()
        dialog._refresh_actions()
        self.assertIn("300 DPI", dialog.format_note.text())
        selected = self.root / "chosen.tif"
        events = []
        dialog.save_requested.connect(lambda *args: events.append(args))
        with patch("ui.save_dialog.pick_save_path", return_value=("", "")):
            dialog._system_save()
        self.assertEqual(events, [])
        self.assertTrue(dialog.system_button.isEnabled())

        def change_preview(*args, **kwargs):
            self.assertFalse(dialog.system_button.isEnabled())
            dialog.prepared = SimpleNamespace(payload=b"concurrent preview")
            return str(selected), ""

        with patch("ui.save_dialog.pick_save_path", side_effect=change_preview):
            dialog._system_save()
        self.assertEqual(events, [])
        self.assertIn("内容已更新", dialog.status.text())
        dialog.prepared = prepared
        with patch("ui.save_dialog.pick_save_path", return_value=(str(selected), "")):
            dialog._system_save()
        self.assertEqual(events, [(selected, prepared.payload, False)])
        self.assertTrue(dialog.writing)
        dialog.save_failed("fixture")

    def test_modern_dialog_rejected_during_native_selection_produces_no_output(self):
        dialog = self.make_dialog("png")
        dialog.prepared = SimpleNamespace(payload=b"preview")
        dialog._refresh_actions()
        events = []
        dialog.save_requested.connect(lambda *args: events.append(args))
        def close_during_native(*args, **kwargs):
            dialog.reject()
            return str(self.root / "chosen.png"), ""
        with patch("ui.save_dialog.pick_save_path", side_effect=close_during_native):
            dialog._system_save()
        self.assertEqual(events, [])

    def test_modern_window_is_centered_on_available_area_including_negative_coordinates(self):
        for area, expected_size in (
            (QRect(-1920, 36, 1920, 1044), (1200, 800)),
            (QRect(-820, -700, 820, 680), (820, 680)),
        ):
            geometry = _initial_save_geometry(area)
            self.assertEqual(geometry.center(), area.center())
            self.assertEqual(geometry.size().toTuple(), expected_size)
            self.assertTrue(area.contains(geometry))
        dialog = self.make_dialog("png")
        dialog.show_on_cursor_screen()
        self.assertTrue(dialog.screen().availableGeometry().contains(dialog.frameGeometry()))
