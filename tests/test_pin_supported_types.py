"""Tests for `Pin/PinSupportedType` (`0x14062c334`, ledger item #32)."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QMimeData, QObject, QPointF, Qt, QUrl, Signal
from PySide6.QtGui import QColor, QDropEvent, QImage
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect, ScreenMapping
from core.pin_replace import extract_replaceable_image
from core.pin_supported_types import (
    PIN_SUPPORTED_TYPE_CHOICES,
    PinSupportedType,
    is_latex_formula_text,
    parse_clipboard_color,
    resolve_pin_mime_data,
)
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class PinSupportedTypesTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-supported-")
        self.root = Path(self._tmp.name).resolve()
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env.start()
        self.dialogs: list[SettingsDialog] = []

    def tearDown(self):
        for dlg in self.dialogs:
            dlg.close_for_shutdown()
            dlg.deleteLater()
        self.app.processEvents()
        self._env.stop()
        self._tmp.cleanup()

    def test_defaults_validation_and_profile_roundtrip(self):
        defaults_json = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(defaults_json["pin_supported_types"], 31)
        self.assertEqual([v for _, v in PIN_SUPPORTED_TYPE_CHOICES], [1, 2, 4, 8, 16])

        s = Settings()
        s.validate()
        with self.assertRaises(ValueError):
            replace(s, pin_supported_types=-1).validate()
        with self.assertRaises(ValueError):
            replace(s, pin_supported_types=32).validate()
        with self.assertRaises(ValueError):
            replace(s, pin_supported_types=True).validate()

        custom = replace(s, pin_supported_types=int(PinSupportedType.IMAGE | PinSupportedType.TEXT))
        exported = self.root / "pin-supported-profile.json"
        export_settings(custom, exported)
        imported = import_settings(exported, Settings())
        self.assertEqual(imported, custom)

    def test_color_and_latex_detection_rules(self):
        c_hex = parse_clipboard_color("#3388ff")
        self.assertIsNotNone(c_hex)
        self.assertEqual((c_hex.red(), c_hex.green(), c_hex.blue()), (0x33, 0x88, 0xFF))

        c_rgb = parse_clipboard_color("rgba(255, 128, 0, 0.5)")
        self.assertIsNotNone(c_rgb)
        self.assertEqual((c_rgb.red(), c_rgb.green(), c_rgb.blue()), (255, 128, 0))
        self.assertTrue(125 <= c_rgb.alpha() <= 130)

        c_hsl = parse_clipboard_color("hsl(120, 100%, 50%)")
        self.assertIsNotNone(c_hsl)
        self.assertGreater(c_hsl.green(), 240)
        self.assertIsNone(parse_clipboard_color("Hello #3388ff world"))

        self.assertTrue(is_latex_formula_text(r"$$\frac{\alpha + \beta}{\sqrt{x^2 + 1}}$$"))
        self.assertTrue(is_latex_formula_text(r"\sum_{i=1}^{n} x_i = \Omega"))
        self.assertFalse(is_latex_formula_text("$100"))
        self.assertFalse(is_latex_formula_text("Plain note without math"))

    def test_resolve_all_five_types_and_bitmask_filtering(self):
        # 1. Image (bit 1)
        img_src = QImage(48, 36, QImage.Format.Format_ARGB32)
        img_src.fill(QColor("#22c55e"))
        m_img = QMimeData()
        m_img.setImageData(img_src)
        res_img = resolve_pin_mime_data(m_img, int(PinSupportedType.IMAGE))
        self.assertIsNotNone(res_img)
        self.assertEqual(res_img.kind, PinSupportedType.IMAGE)
        self.assertEqual((res_img.image.width(), res_img.image.height()), (48, 36))
        self.assertIsNone(resolve_pin_mime_data(m_img, int(PinSupportedType.TEXT)))

        # 2. File (bit 4): non-image file renders file summary card; image file loads image
        note_file = self.root / "sample_doc.txt"
        note_file.write_text("PixPin clean room file card test", encoding="utf-8")
        m_file = QMimeData()
        m_file.setUrls([QUrl.fromLocalFile(str(note_file))])
        res_file = resolve_pin_mime_data(m_file, int(PinSupportedType.FILE))
        self.assertIsNotNone(res_file)
        self.assertEqual(res_file.kind, PinSupportedType.FILE)
        self.assertFalse(res_file.image.isNull())
        self.assertIsNone(resolve_pin_mime_data(m_file, int(PinSupportedType.IMAGE)))

        # 3. Color (bit 8): when COLOR enabled -> COLOR swatch card; when COLOR disabled & TEXT enabled -> TEXT card!
        m_color = QMimeData()
        m_color.setText("#ef4444")
        res_col = resolve_pin_mime_data(m_color, int(PinSupportedType.COLOR | PinSupportedType.TEXT))
        self.assertIsNotNone(res_col)
        self.assertEqual(res_col.kind, PinSupportedType.COLOR)
        self.assertEqual(res_col.image.pixelColor(40, 40), QColor("#ef4444"))

        res_col_as_text = resolve_pin_mime_data(m_color, int(PinSupportedType.TEXT))
        self.assertIsNotNone(res_col_as_text)
        self.assertEqual(res_col_as_text.kind, PinSupportedType.TEXT)
        self.assertIsNone(resolve_pin_mime_data(m_color, int(PinSupportedType.IMAGE)))

        # 4. Latex Formula (bit 16)
        m_latex = QMimeData()
        m_latex.setText(r"$$E = mc^2 + \frac{\alpha}{\beta}$$")
        res_tex = resolve_pin_mime_data(m_latex, int(PinSupportedType.LATEX_FORMULA))
        self.assertIsNotNone(res_tex)
        self.assertEqual(res_tex.kind, PinSupportedType.LATEX_FORMULA)
        self.assertFalse(res_tex.image.isNull())
        self.assertIsNone(resolve_pin_mime_data(m_latex, int(PinSupportedType.COLOR)))

        # 5. Text (bit 2) & Replaceable extraction honoring mask
        m_txt = QMimeData()
        m_txt.setText("Multi-line clipboard note\nLine 2 for pin card")
        res_txt = resolve_pin_mime_data(m_txt, int(PinSupportedType.TEXT))
        self.assertIsNotNone(res_txt)
        self.assertEqual(res_txt.kind, PinSupportedType.TEXT)
        self.assertIsNotNone(extract_replaceable_image(m_txt, int(PinSupportedType.TEXT)))
        self.assertIsNone(extract_replaceable_image(m_txt, int(PinSupportedType.IMAGE)))

        # 6. Fallback image used ONLY when clipboard is empty and IMAGE bit is enabled
        empty_mime = QMimeData()
        fb = resolve_pin_mime_data(empty_mime, int(PinSupportedType.IMAGE), fallback_image=img_src)
        self.assertIsNotNone(fb)
        self.assertIsNone(resolve_pin_mime_data(m_txt, int(PinSupportedType.IMAGE), fallback_image=img_src))
        self.assertIsNone(resolve_pin_mime_data(empty_mime, int(PinSupportedType.TEXT), fallback_image=img_src))

    def test_settings_dialog_pin_supported_types_flags_combo(self):
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dlg)
        nav_labels = [dlg.navigation.item(i).text() for i in range(dlg.navigation.count())]
        dlg.navigation.setCurrentRow(nav_labels.index("贴图"))

        ctrl = dlg.extra_controls["pin_supported_types"]
        self.assertEqual(ctrl.value(), 31)
        self.assertFalse(ctrl._settings_label.font().bold())

        ctrl.setValue(int(PinSupportedType.IMAGE | PinSupportedType.COLOR))
        dlg.apply_changes()
        self.assertEqual(dlg._applied.pin_supported_types, 9)
        self.assertTrue(ctrl._settings_label.font().bold())


class _StubCaptureService(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def capture(self, backend):
        pass

    def shutdown(self):
        pass


class _StubHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def configure(self, capture, pin, translate="", disabled=False):
        return {}

    def shutdown(self):
        pass


class PinSupportedTypesControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-sup-ctrl-")
        self.root = Path(self._tmp.name).resolve()
        geo = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            "DISPLAY1",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        self._patches = [
            patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)}),
            patch("main.CaptureService", _StubCaptureService),
            patch("main.HotkeyManager", _StubHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
        ]
        for p in self._patches:
            p.start()
        self.controller = Controller(
            self.app,
            Settings(capture_directory=str(self.root), element_detection=0),
        )

    def tearDown(self):
        for pin in list(self.controller.pins):
            pin.set_locked(False, show_tip=False)
            pin.close_as_replaced_source(destroy=True)
        self.controller.shutdown()
        try:
            self.app.aboutToQuit.disconnect(self.controller.shutdown)
        except (RuntimeError, TypeError):
            pass
        self.controller.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        for p in reversed(self._patches):
            p.stop()
        self._tmp.cleanup()

    def test_controller_pin_clipboard_and_drop_replace_respect_bitmask(self):
        # 1) Color clipboard pin works when COLOR is enabled, blocked when only IMAGE enabled
        self.app.clipboard().setText("#2563eb")
        pin_color = self.controller.pin_clipboard()
        self.assertIsNotNone(pin_color)
        self.assertEqual(len(self.controller.pins), 1)
        self.assertEqual(pin_color.image.pixelColor(40, 40), QColor("#2563eb"))

        self.controller.settings = replace(
            self.controller.settings,
            pin_supported_types=int(PinSupportedType.IMAGE),
        )
        for p in self.controller.pins:
            p.set_preferences(self.controller.settings)

        self.app.clipboard().setText("#16a34a")
        self.assertIsNone(self.controller.pin_clipboard())
        self.assertEqual(len(self.controller.pins), 1)

        # 2) Drop text onto existing pin rejected while TEXT disabled, accepted once TEXT enabled
        drop_txt = QMimeData()
        drop_txt.setText("Dropped note onto pin")
        ev_blocked = QDropEvent(
            QPointF(20, 20),
            Qt.DropAction.CopyAction,
            drop_txt,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        pin_color.dropEvent(ev_blocked)
        self.assertFalse(ev_blocked.isAccepted())

        self.controller.settings = replace(
            self.controller.settings,
            pin_supported_types=int(PinSupportedType.IMAGE | PinSupportedType.TEXT),
        )
        pin_color.set_preferences(self.controller.settings)
        ev_allowed = QDropEvent(
            QPointF(20, 20),
            Qt.DropAction.CopyAction,
            drop_txt,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        pin_color.dropEvent(ev_allowed)
        self.assertTrue(ev_allowed.isAccepted())
        self.assertEqual(len(self.controller.pins), 1)
        self.assertIsNot(self.controller.pins[0], pin_color)


if __name__ == "__main__":
    unittest.main()
