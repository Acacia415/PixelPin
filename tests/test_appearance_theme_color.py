"""Tests for Appearance/Theme Color (table item #149) global accent propagation."""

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
from PySide6.QtGui import QColor, QImage, QPalette
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.glass import glass_stylesheet
from ui.settings_panel import SettingsDialog
from ui.theme import DEFAULT_THEME_COLOR, apply_theme, derive_accent_tokens
from utils.settings import Settings


class ThemeColorPureTests(unittest.TestCase):
    def test_default_color_and_derived_tokens(self):
        self.assertEqual(DEFAULT_THEME_COLOR, "#ff3388ff")
        tokens = derive_accent_tokens("#ff00a86b")
        self.assertEqual(tokens["accent"], "#00a86b")
        self.assertTrue(tokens["hover_bg"].startswith("#"))
        self.assertTrue(tokens["selected_bg"].startswith("#"))
        self.assertTrue(tokens["primary_hover"].startswith("#"))
        sheet = glass_stylesheet("#ff00a86b")
        self.assertIn("#00a86b", sheet)
        self.assertNotIn("#3388ff", sheet)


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


class ThemeColorSettingsAndControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="theme-color-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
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
        ]
        for p in self.patches:
            p.start()
        self.controller = Controller(
            self.app,
            Settings(capture_directory=str(self.root), element_detection=0, pin_confirmation_flags=0),
        )
        self.dialogs = []

    def tearDown(self):
        for dlg in self.dialogs:
            dlg.close()
            dlg.deleteLater()
        if self.controller.settings_dialog is not None:
            self.controller.settings_dialog.close_for_shutdown()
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

    def test_defaults_validation_transfer_and_live_accent_propagation(self):
        defaults = Settings()
        self.assertEqual(defaults.theme_color, "#ff3388ff")
        raw = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(
                encoding="utf-8"
            )
        )
        self.assertEqual(raw["theme_color"], "#ff3388ff")

        for invalid in ("#3388ff", "red", 123, ""):
            with self.assertRaises(ValueError):
                replace(defaults, theme_color=invalid).validate()

        exported = self.root / "theme_color.json"
        export_settings(replace(defaults, theme_color="#ff9c27b0"), exported)
        imported = import_settings(exported, defaults)
        self.assertEqual(imported.theme_color, "#ff9c27b0")

        self.controller.open_settings()
        self.app.processEvents()
        dlg = self.controller.settings_dialog
        self.assertIsNotNone(dlg)
        selector = dlg.extra_controls["theme_color"]
        self.assertEqual(selector.value(), "#ff3388ff")

        img = QImage(80, 60, QImage.Format.Format_ARGB32)
        img.fill(QColor("#37474f"))
        pin = self.controller.pin_image(img)
        self.app.processEvents()

        # Change theme color in Appearance page -> updates QApplication Highlight palette, stylesheet & open dialog
        selector.setValue("#ffe91e63")
        self.app.processEvents()

        self.assertEqual(self.controller.settings.theme_color, "#ffe91e63")
        self.assertEqual(
            self.app.palette().color(QPalette.ColorRole.Highlight).name().lower(),
            "#e91e63",
        )
        self.assertIn("#e91e63", self.app.styleSheet().lower())
        self.assertIn("#e91e63", dlg.styleSheet().lower())
        with patch.object(pin, "isActiveWindow", return_value=True):
            self.assertEqual(pin._shadow_color().name().lower(), "#e91e63")


if __name__ == "__main__":
    unittest.main()
