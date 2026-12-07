"""Tests for system translation settings (ledger items #132, #134, #135)."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, Signal
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication, QMessageBox

from core.geometry import PixelRect, ScreenMapping
from core.ocr import OcrLine, OcrResult
from core.settings_transfer import export_settings, import_settings
from core.translator import resolve_effective_target_lang, translate_screenshot
from main import Controller
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from ui.translate_window import TranslateWindow
from utils.settings import VALID_TRANSLATE_MODES, Settings


class _StubCaptureService(QObject):
    ready = Signal(object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def set_hdr_filter(self, *_a, **_kw):
        pass

    def refresh_mode(self, *_a, **_kw):
        pass

    def shutdown(self):
        pass


class _StubHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def configure(self, cap, pin, tr="", disabled=False):
        return {
            "capture": {"key": cap, "registered": not disabled, "disabled": disabled},
            "pin": {"key": pin, "registered": not disabled, "disabled": disabled},
        }

    def unregister_all(self):
        pass

    def shutdown(self):
        pass


class _StubTranslateRunner(QObject):
    completed = Signal(int, object, object)
    ocr_ready = Signal(int, object)
    failed = Signal(int, str)
    verified = Signal(int, str, float)

    def __init__(self, *_a, **_kw):
        super().__init__()
        self.seq = 0
        self.calls = []
        self.closed = False

    def start(self, image, settings, cached=None):
        self.seq += 1
        self.calls.append((image.copy(), replace(settings), cached))
        return self.seq

    def shutdown(self, wait=False):
        self.closed = True


class SystemTranslatePureTests(unittest.TestCase):
    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="sys-translate-")
        self.root = Path(self.temp.name).resolve()
        self.image = QImage(120, 60, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#ffffff"))

    def tearDown(self):
        self.temp.cleanup()

    def test_defaults_validation_and_profile_roundtrip(self):
        defaults_json = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(defaults_json["translate_target_lang"], "zh-CHS")
        self.assertEqual(defaults_json["translate_mode"], 2)
        self.assertIs(defaults_json["translate_enable_fallback"], True)
        self.assertEqual(defaults_json["translate_fallback_lang"], "en")

        s = Settings()
        self.assertEqual(s.translate_mode, 2)
        self.assertIs(s.translate_enable_fallback, True)
        self.assertEqual(VALID_TRANSLATE_MODES, (1, 2))

        for mode in (1, 2):
            replace(s, translate_mode=mode).validate()

        for bad_mode in (0, 3, True, "2"):
            with self.subTest(bad_mode=bad_mode):
                with self.assertRaises(ValueError):
                    replace(s, translate_mode=bad_mode).validate()

        for bad_flag in (1, 0, "true", None):
            with self.subTest(bad_flag=bad_flag):
                with self.assertRaises(ValueError):
                    replace(s, translate_enable_fallback=bad_flag).validate()

        profile = self.root / "profile.json"
        export_settings(
            replace(
                s,
                translate_target_lang="ja",
                translate_mode=1,
                translate_enable_fallback=False,
                translate_fallback_lang="fr",
            ),
            profile,
        )
        imported = import_settings(profile, Settings())
        self.assertEqual(imported.translate_target_lang, "ja")
        self.assertEqual(imported.translate_mode, 1)
        self.assertIs(imported.translate_enable_fallback, False)
        self.assertEqual(imported.translate_fallback_lang, "fr")

    def test_enable_fallback_gates_same_language_switching(self):
        self.assertEqual(
            resolve_effective_target_lang("你好世界", "auto", "zh-CHS", "ja", enable_fallback=True),
            "ja",
        )
        self.assertEqual(
            resolve_effective_target_lang("你好世界", "auto", "zh-CHS", "ja", enable_fallback=False),
            "zh-CHS",
        )

        ocr = OcrResult((OcrLine("你好", PixelRect(4, 4, 40, 18)),))

        def http(_req, _timeout):
            return json.dumps({"choices": [{"message": {"content": '{"translations":["你好"]}'}}]}).encode()

        outcome_off, _ = translate_screenshot(
            self.image,
            Settings(translate_target_lang="zh-CHS", translate_fallback_lang="en", translate_enable_fallback=False),
            ocr_fn=lambda *_a: ocr,
            http_open=http,
        )
        self.assertEqual(outcome_off.target_lang, "zh-CHS")

        outcome_on, _ = translate_screenshot(
            self.image,
            Settings(translate_target_lang="zh-CHS", translate_fallback_lang="ja", translate_enable_fallback=True),
            ocr_fn=lambda *_a: ocr,
            http_open=http,
        )
        self.assertEqual(outcome_on.target_lang, "ja")


class SystemTranslateUiAndControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="sys-translate-ui-")
        self.root = Path(self.temp.name).resolve()
        geo = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            "DISPLAY1",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        self.patches = [
            patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)}),
            patch("main.CaptureService", _StubCaptureService),
            patch("main.HotkeyManager", _StubHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
            patch("ui.inplace_translation.AsyncTranslateRunner", _StubTranslateRunner),
            patch("ui.translate_window.AsyncTranslateRunner", _StubTranslateRunner),
        ]
        for p in self.patches:
            p.start()
        self.controller = Controller(
            self.app,
            Settings(capture_directory=str(self.root), element_detection=0, pin_confirmation_flags=0),
        )
        self.dialogs: list[SettingsDialog] = []

    def tearDown(self):
        for dlg in self.dialogs:
            dlg.close()
            dlg.deleteLater()
        if self.controller.settings_dialog is not None:
            self.controller.settings_dialog.close_for_shutdown()
        for win in list(self.controller.translate_windows):
            win.close()
        for pin in list(self.controller.pins):
            pin.close_as_replaced_source(destroy=True)
        self.controller.shutdown()
        try:
            self.app.aboutToQuit.disconnect(self.controller.shutdown)
        except (RuntimeError, TypeError):
            pass
        self.controller.deleteLater()
        apply_theme(self.app)
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        for p in reversed(self.patches):
            p.stop()
        self.temp.cleanup()

    def test_settings_dialog_translation_mode_and_fallback_enablement_controls(self):
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dlg)
        seen: list[Settings] = []
        dlg.settings_changed.connect(seen.append)

        mode_combo = dlg.extra_controls["translate_mode"]
        self.assertEqual(
            [(mode_combo.itemText(i), mode_combo.itemData(i)) for i in range(mode_combo.count())],
            [("图片转文字", 1), ("图片转图片", 2)],
        )
        self.assertEqual(mode_combo.currentData(), 2)
        self.assertTrue(dlg.enable_fallback.isChecked())
        self.assertTrue(dlg.fallback_lang.isEnabled())

        # Uncheck enable_fallback -> disables fallback_lang combobox & marks label bold
        dlg.enable_fallback.setChecked(False)
        self.app.processEvents()
        self.assertFalse(dlg.fallback_lang.isEnabled())
        self.assertIs(seen[-1].translate_enable_fallback, False)
        self.assertTrue(dlg.fallback_lang._settings_label.font().bold())

        # Switch translation mode to Image to Text (1)
        mode_combo.setCurrentIndex(mode_combo.findData(1))
        self.app.processEvents()
        self.assertEqual(seen[-1].translate_mode, 1)

        # Restore defaults -> mode=2, enable_fallback=True
        with patch("ui.settings_panel.QMessageBox.question", return_value=QMessageBox.StandardButton.Yes):
            dlg.restore_defaults()
        self.assertEqual(dlg.candidate().translate_mode, 2)
        self.assertIs(dlg.candidate().translate_enable_fallback, True)
        self.assertTrue(dlg.fallback_lang.isEnabled())

    def test_controller_dispatches_image_to_image_by_default_and_image_to_text_when_selected(self):
        img = QImage(140, 80, QImage.Format.Format_ARGB32)
        img.fill(QColor("#263238"))

        # Default translate_mode == 2 -> creates in-place PinWindow without opening TranslateWindow
        with patch.object(PinWindow, "maybe_start_default_ocr") as default_ocr:
            res_pin = self.controller.show_translation(img, origin_rect=PixelRect(30, 40, 140, 80))
            default_ocr.assert_not_called()
            self.controller.pin_image(img)
            default_ocr.assert_called_once()
        self.app.processEvents()
        self.assertIsInstance(res_pin, PinWindow)
        self.assertEqual(len(self.controller.translate_windows), 0)
        self.assertIsNotNone(res_pin.translation)
        source = OcrResult((OcrLine("Source text", PixelRect(2, 2, 75, 20)),))
        res_pin.translation._runner.ocr_ready.emit(0, source)
        self.assertIsNone(res_pin.ocr_result)
        res_pin.translation._runner.ocr_ready.emit(1, source)
        self.assertIs(res_pin.ocr_result, source)
        self.assertTrue(res_pin.translation.is_translating)

        # Switch translate_mode == 1 -> opens TranslateWindow (Image to Text) and syncs live setting updates
        self.controller.apply_settings(replace(self.controller.settings, translate_mode=1, translate_target_lang="ja"))
        res_win = self.controller.show_translation(img)
        self.app.processEvents()
        self.assertIsInstance(res_win, TranslateWindow)
        self.assertEqual(len(self.controller.translate_windows), 1)
        self.assertEqual(res_win.target.currentData(), "ja")

        self.controller.apply_settings(replace(self.controller.settings, translate_target_lang="ko"))
        self.assertEqual(res_win.target.currentData(), "ko")

        res_win.close()
        self.app.processEvents()
        self.assertEqual(len(self.controller.translate_windows), 0)


if __name__ == "__main__":
    unittest.main()
