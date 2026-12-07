"""Tests for Appearance/ThemeMode (#147): Light / Dark / Follow System theme switching."""
from __future__ import annotations

import os

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

import ctypes
from ctypes import wintypes
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

from shiboken6 import isValid
from PySide6.QtCore import QByteArray, QEvent, QRect, Qt
from PySide6.QtGui import QColor, QImage, QPainter, QPalette
from PySide6.QtWidgets import QApplication, QDialog

from core.settings_transfer import export_settings, import_settings
from ui import glass
from ui.glass import GlassCard, glass_stylesheet, paint_glass
from ui.settings_frame import client_resize_hit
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

    def test_legacy_acrylic_resets_native_frame_margins(self):
        widget = SimpleNamespace(winId=lambda: 1, windowFlags=lambda: Qt.WindowType.Dialog)
        for native_backdrop in (False, True):
            with self.subTest(native_backdrop=native_backdrop):
                calls = []

                def extend(_handle, pointer):
                    margins = pointer._obj
                    calls.append((margins.left, margins.right, margins.top, margins.bottom))
                    return 0

                dwm = SimpleNamespace(
                    DwmSetWindowAttribute=Mock(return_value=0 if native_backdrop else -1),
                    DwmExtendFrameIntoClientArea=Mock(side_effect=extend),
                )
                app = SimpleNamespace(platformName=lambda: "windows")
                with (
                    patch.object(glass, "QApplication", SimpleNamespace(instance=lambda: app)),
                    patch("ui.glass.os.name", "nt"),
                    patch("ctypes.WinDLL", return_value=dwm, create=True),
                    patch.object(glass, "_apply_win32_accent_blur", return_value=True) as accent,
                ):
                    self.assertTrue(glass.apply_native_backdrop(widget, "liquid", dark=False))
                if native_backdrop:
                    self.assertEqual(calls, [(-1, -1, -1, -1)])
                    accent.assert_called_once_with(1, False, is_dark=False)
                else:
                    self.assertEqual(calls, [(0, 0, 0, 0)])
                    accent.assert_called_with(1, True, is_dark=False)

    def test_win10_configuration_puts_caption_inside_glass_and_keeps_window_controls(self):
        with patch("ui.settings_panel.needs_client_caption", return_value=True):
            dialog = SettingsDialog(Settings(theme_mode=0, glass_effect="liquid"))
        self.widgets.append(dialog)
        dialog.show()
        caption = dialog._client_caption
        self.assertTrue(dialog.windowFlags() & Qt.WindowType.FramelessWindowHint)
        self.assertEqual(dialog._glass_corner_radius(), 0)
        self.assertEqual(caption.geometry().top(), 0)
        self.assertEqual(caption.width(), dialog.width())
        self.assertLess(caption.geometry().bottom(), dialog.navigation.mapTo(dialog, dialog.navigation.rect().topLeft()).y())
        self.assertEqual(dialog.effect, "liquid")
        self.assertFalse(caption._icon.pixmap().isNull())

        caption.maximize.click()
        self.assertTrue(dialog.isMaximized())
        self.assertEqual(caption.maximize.accessibleName(), "还原")
        caption.maximize.click()
        self.assertFalse(dialog.isMaximized())
        self.assertEqual(caption.maximize.accessibleName(), "最大化")

    def test_client_frame_resize_corners_use_signed_native_pixels(self):
        def screen_to_client(_handle, pointer):
            pointer._obj.x += 2000
            pointer._obj.y += 500
            return 1

        def client_rect(_handle, pointer):
            pointer._obj.right = 800
            pointer._obj.bottom = 600
            return 1

        user32 = SimpleNamespace(ScreenToClient=screen_to_client, GetClientRect=client_rect)
        expectations = (
            (-1999, -499, 13), (-1201, -499, 14),
            (-1999, 99, 16), (-1201, 99, 17),
            (-1999, -300, 10), (-1201, -300, 11),
            (-1800, -499, 12), (-1800, 99, 15),
            (-1800, -300, 0), (-2001, -499, 0),
        )
        with patch("ctypes.windll", SimpleNamespace(user32=user32), create=True):
            for x, y, expected in expectations:
                with self.subTest(x=x, y=y):
                    packed = (x & 0xFFFF) | ((y & 0xFFFF) << 16)
                    self.assertEqual(client_resize_hit(SimpleNamespace(hWnd=1, lParam=packed), 6), expected)

    def test_settings_pauses_and_restores_win10_legacy_glass_through_native_drag(self):
        dialog = SettingsDialog(Settings(theme_mode=0, glass_effect="liquid"))
        self.widgets.append(dialog)
        dialog.native_backdrop_enabled = True
        message = wintypes.MSG(hWnd=1, message=0x0231)
        native_type = QByteArray(b"windows_generic_MSG")
        address = ctypes.addressof(message)
        with (
            patch("ui.glass.os.name", "nt"),
            patch("ui.glass.sys.getwindowsversion", return_value=SimpleNamespace(build=19045), create=True),
            patch.object(QDialog, "nativeEvent", return_value=(False, 0)),
            patch.object(glass, "_apply_win32_accent_blur", return_value=True) as accent,
            patch.object(glass, "apply_native_backdrop", return_value=True) as backdrop,
        ):
            self.assertEqual(dialog.nativeEvent(native_type, address), (False, 0))
            dialog.nativeEvent(native_type, address)
            self.assertTrue(dialog._legacy_blur_paused)
            self.assertEqual(dialog.effect, "liquid")
            accent.assert_called_once_with(1, False, is_dark=False)
            backdrop.assert_not_called()

            message.message = 0x0232
            dialog.nativeEvent(native_type, address)
            self.assertFalse(dialog._legacy_blur_paused)
            backdrop.assert_called_once_with(dialog, "liquid", dark=False, themed_caption=True)

            message.message = 0x0231
            dialog.effect = "solid"
            dialog.nativeEvent(native_type, address)
            self.assertFalse(dialog._legacy_blur_paused)
            self.assertEqual(accent.call_count, 1)


if __name__ == "__main__":
    unittest.main()
