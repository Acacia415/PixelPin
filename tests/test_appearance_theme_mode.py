"""Tests for Appearance/ThemeMode (#147): Light / Dark / Follow System theme switching."""
from __future__ import annotations

import os

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from shiboken6 import isValid
from PySide6.QtCore import QEvent, QRect
from PySide6.QtGui import QColor, QImage, QPainter, QPalette
from PySide6.QtWidgets import QApplication

from core.settings_transfer import export_settings, import_settings
from ui.glass import GlassCard, glass_stylesheet, paint_glass
from ui.settings_panel import SettingsDialog
from ui.theme import (
    THEME_MODE_CHOICES,
    apply_theme,
    build_app_stylesheet,
    resolve_effective_dark_mode,
)
from utils.settings import Settings


class AppearanceThemeModeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        root = Path(__file__).resolve().parents[1] / "work"
        self.temp = tempfile.TemporaryDirectory(dir=root, prefix="appearance-theme-mode-")
        self.env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env_patch.start()
        self.widgets: list = []

    def tearDown(self):
        for widget in self.widgets:
            if isValid(widget):
                widget.close()
                widget.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        # Always restore clean default light theme on shared QApplication
        apply_theme(self.app)
        self.env_patch.stop()
        self.temp.cleanup()

    def test_defaults_validation_and_effective_dark_resolution(self):
        defaults = Settings()
        self.assertEqual(defaults.theme_mode, 0)
        defaults.validate()
        self.assertEqual(
            THEME_MODE_CHOICES,
            (("浅色模式", 0), ("深色模式", 1), ("跟随系统", 2)),
        )

        # Validation rejects invalid values / booleans
        for bad in (-1, 3, 99, True, False, "0"):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                Settings(theme_mode=bad).validate()

        # 0x140094910 resolution rules
        self.assertFalse(resolve_effective_dark_mode(0, system_mode=1))
        self.assertTrue(resolve_effective_dark_mode(1, system_mode=0))
        self.assertFalse(resolve_effective_dark_mode(2, system_mode=0))
        self.assertTrue(resolve_effective_dark_mode(2, system_mode=1))
        # Unknown system state (2) falls back to Light (False)
        self.assertFalse(resolve_effective_dark_mode(2, system_mode=2))

        # Profile export / import roundtrip
        p = Path(self.temp.name) / "theme_mode_profile.json"
        export_settings(Settings(theme_mode=1), p)
        loaded = import_settings(p, Settings())
        self.assertEqual(loaded.theme_mode, 1)

    def test_apply_theme_switches_palette_stylesheet_and_glass_surfaces(self):
        # 1) Default Light (0) preserves white base & #f3f3f3 window
        apply_theme(self.app, theme_mode=0)
        self.assertFalse(bool(self.app.property("effectiveDarkMode")))
        self.assertEqual(self.app.palette().color(QPalette.ColorRole.Window).name(), "#f3f3f3")
        self.assertEqual(self.app.palette().color(QPalette.ColorRole.Base).name(), "#ffffff")

        # 2) Dark (1) switches palette, app stylesheet and glass painting
        apply_theme(self.app, theme_mode=1)
        self.assertTrue(bool(self.app.property("effectiveDarkMode")))
        self.assertEqual(self.app.palette().color(QPalette.ColorRole.Window).name(), "#1e1e20")
        self.assertEqual(self.app.palette().color(QPalette.ColorRole.Base).name(), "#28292c")
        self.assertIn("#1e1e20", build_app_stylesheet(dark=True))
        self.assertIn("#242528", glass_stylesheet(dark=True))

        # Verify dark vs light glass raster pixel luminance
        light_canvas = QImage(80, 60, QImage.Format.Format_ARGB32)
        light_canvas.fill(QColor(0, 0, 0, 0))
        p_light = QPainter(light_canvas)
        paint_glass(p_light, QRect(0, 0, 80, 60), "solid", card=True, dark=False)
        p_light.end()

        dark_canvas = QImage(80, 60, QImage.Format.Format_ARGB32)
        dark_canvas.fill(QColor(0, 0, 0, 0))
        p_dark = QPainter(dark_canvas)
        paint_glass(p_dark, QRect(0, 0, 80, 60), "solid", card=True, dark=True)
        p_dark.end()

        self.assertGreater(light_canvas.pixelColor(40, 30).lightness(), 230)
        self.assertLess(dark_canvas.pixelColor(40, 30).lightness(), 60)

        # 3) Follow system (2) honors mocked AppsUseLightTheme detector
        with patch("ui.theme.detect_system_apps_light_mode", return_value=1):
            apply_theme(self.app, theme_mode=2)
            self.assertTrue(bool(self.app.property("effectiveDarkMode")))
        with patch("ui.theme.detect_system_apps_light_mode", return_value=0):
            apply_theme(self.app, theme_mode=2)
            self.assertFalse(bool(self.app.property("effectiveDarkMode")))

    def test_settings_dialog_theme_mode_combo_live_updates_dialog_and_cards(self):
        dialog = SettingsDialog(Settings(theme_mode=0, settings_nondefault_plain=False))
        self.widgets.append(dialog)
        combo = dialog.extra_controls["theme_mode"]
        self.assertEqual(combo.currentData(), 0)
        self.assertFalse(bool(dialog.dark))

        # Switch to Dark mode (1)
        seen = []
        dialog.settings_changed.connect(seen.append)
        combo.setCurrentIndex(combo.findData(1))
        self.assertEqual(len(seen), 1)
        self.assertEqual(seen[0].theme_mode, 1)
        self.assertTrue(bool(dialog.dark))
        self.assertTrue(combo._settings_label.font().bold())
        self.assertIn("#242528", dialog.styleSheet())
        cards = dialog.findChildren(GlassCard)
        self.assertTrue(all(bool(c.dark) for c in cards))

        # Switch back to Light mode (0)
        combo.setCurrentIndex(combo.findData(0))
        self.assertFalse(bool(dialog.dark))
        self.assertIn("background:white", dialog.styleSheet())

    def test_settings_dialog_refreshes_native_caption_on_theme_switch(self):
        dialog = SettingsDialog(Settings(theme_mode=0, glass_effect="liquid"))
        self.widgets.append(dialog)
        combo = dialog.extra_controls["theme_mode"]
        with patch("ui.glass.apply_native_backdrop") as apply_backdrop:
            dialog.show()
            apply_backdrop.assert_called_with(dialog, "liquid", dark=False, themed_caption=True)
            combo.setCurrentIndex(combo.findData(1))
            apply_backdrop.assert_called_with(dialog, "liquid", dark=True, themed_caption=True)


if __name__ == "__main__":
    unittest.main()
