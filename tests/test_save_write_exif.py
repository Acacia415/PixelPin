"""Tests for WriteExif (table item #68) across PNG, JPG, WebP, AVIF, save & clipboard flows."""

from __future__ import annotations

from dataclasses import replace
from datetime import datetime, timedelta, timezone
from io import BytesIO
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PIL import Image
from PySide6.QtCore import QEvent, QObject, Signal
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication

from core.image_exif import (
    DEFAULT_EXIF_SOFTWARE,
    build_exif_tiff_bytes,
    supports_image_exif,
)
from core.image_export import encode_image_bytes
from core.save_preview import ExportOptions, prepare_output
from core.save_service import write_save_request
from core.settings_transfer import export_settings, import_settings
from ui.save_dialog import ModernSaveDialog
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class ImageExifCodecTests(unittest.TestCase):
    @staticmethod
    def _sample_qimage(width: int = 64, height: int = 48) -> QImage:
        img = QImage(width, height, QImage.Format.Format_ARGB32)
        img.fill(QColor("#1e88e5"))
        return img

    def test_format_support_and_exif_231_roundtrip_across_all_supported_formats(self):
        for fmt in ("png", "PNG", ".jpg", "jpeg", "webp", "avif"):
            self.assertTrue(supports_image_exif(fmt))
        for unsupported in ("bmp", "tiff", "tif", "pdf", ""):
            self.assertFalse(supports_image_exif(unsupported))

        tz_plus8 = timezone(timedelta(hours=8))
        fixed_dt = datetime(2026, 11, 27, 9, 30, 45, tzinfo=tz_plus8)
        tiff_raw = build_exif_tiff_bytes(64, 48, timestamp=fixed_dt)
        self.assertTrue(tiff_raw.startswith(b"II\x2a\x00\x08\x00\x00\x00"))
        self.assertGreaterEqual(len(tiff_raw), 0x98)

        qimg = self._sample_qimage(64, 48)
        for fmt in ("png", "jpg", "webp", "avif"):
            without_exif = encode_image_bytes(qimg, fmt, 90, write_exif=False)
            with Image.open(BytesIO(without_exif)) as parsed_off:
                self.assertEqual(len(parsed_off.getexif()), 0)

            with_exif = encode_image_bytes(
                qimg,
                fmt,
                90,
                write_exif=True,
                exif_timestamp=fixed_dt,
            )
            with Image.open(BytesIO(with_exif)) as parsed_on:
                exif = parsed_on.getexif()
                self.assertEqual(exif.get(0x0131), DEFAULT_EXIF_SOFTWARE)
                self.assertEqual(exif.get(0x0132), "2026:11:27 09:30:45")
                sub = exif.get_ifd(0x8769)
                self.assertEqual(sub.get(0x9000), b"0231")
                self.assertEqual(sub.get(0x9003), "2026:11:27 09:30:45")
                self.assertEqual(sub.get(0x9004), "2026:11:27 09:30:45")
                self.assertEqual(sub.get(0x9010), "+08:00")
                self.assertEqual(sub.get(0x9011), "+08:00")
                self.assertEqual(sub.get(0x9012), "+08:00")
                self.assertEqual(sub.get(0xA002), 64)
                self.assertEqual(sub.get(0xA003), 48)

        # BMP safely ignores write_exif without error
        bmp_bytes = encode_image_bytes(qimg, "bmp", 100, write_exif=True, exif_timestamp=fixed_dt)
        self.assertTrue(bmp_bytes.startswith(b"BM"))


class WriteExifSettingsAndPipelineTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="save-write-exif-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self.env.start()
        self.widgets = []

    def tearDown(self):
        for w in self.widgets:
            w.close()
            w.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_defaults_validation_settings_checkbox_and_save_clipboard_modern_preview(self):
        defaults = Settings()
        self.assertFalse(defaults.save_write_exif)
        raw = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(
                encoding="utf-8"
            )
        )
        self.assertIs(raw["save_write_exif"], False)

        for invalid in (0, 1, "false", None):
            with self.assertRaises(ValueError):
                replace(defaults, save_write_exif=invalid).validate()

        exported = self.root / "write_exif.json"
        export_settings(replace(defaults, save_write_exif=True), exported)
        imported = import_settings(exported, defaults)
        self.assertTrue(imported.save_write_exif)

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.widgets.append(dialog)
        chk = dialog.extra_controls["save_write_exif"]
        self.assertFalse(chk.isChecked())
        self.assertFalse(chk.font().bold())

        chk.setChecked(True)
        self.app.processEvents()
        self.assertTrue(dialog.candidate().save_write_exif)
        self.assertTrue(chk.font().bold())

        qimg = QImage(80, 50, QImage.Format.Format_ARGB32)
        qimg.fill(QColor("#00897b"))

        # Quick save & clipboard file generation embed EXIF when save_write_exif=True
        cfg_on = Settings(
            capture_directory=str(self.root),
            save_format="jpg",
            save_quality=92,
            save_write_exif=True,
        )
        quick_res = write_save_request(qimg, cfg_on, "quick", self.root)
        with Image.open(quick_res.path) as saved_jpg:
            exif = saved_jpg.getexif()
            self.assertEqual(exif.get(0x0131), DEFAULT_EXIF_SOFTWARE)
            self.assertEqual(exif.get_ifd(0x8769).get(0xA002), 80)
            self.assertEqual(exif.get_ifd(0x8769).get(0xA003), 50)

        clip_path = self.root / "clip_out.png"
        clip_res = write_save_request(
            qimg,
            replace(cfg_on, save_format="png"),
            "clipboard",
            self.root,
            path=clip_path,
        )
        self.assertIsNotNone(clip_res.data)
        self.assertIn(b"eXIf", clip_res.data)
        with Image.open(BytesIO(clip_res.data)) as clip_png:
            self.assertEqual(clip_png.getexif().get(0x0131), DEFAULT_EXIF_SOFTWARE)

        # ModernSaveDialog & prepare_output propagate write_exif into prepared payload
        prepared = prepare_output(
            qimg,
            ExportOptions("webp", 80, 50, 90, write_exif=True),
            lambda: False,
        )
        with Image.open(BytesIO(prepared.payload)) as prep_webp:
            self.assertEqual(prep_webp.getexif().get(0x0131), DEFAULT_EXIF_SOFTWARE)

        class _DummyPreviewService(QObject):
            ready = Signal(object, object, str)

            def submit(self, ticket, source, options):
                from threading import Event

                return Event()

        dummy_svc = _DummyPreviewService()
        modern_dlg = ModernSaveDialog(
            qimg,
            self.root / "demo.png",
            "png",
            cfg_on,
            dummy_svc,
        )
        self.widgets.append(modern_dlg)
        self.assertTrue(modern_dlg._options.write_exif)


if __name__ == "__main__":
    unittest.main()
