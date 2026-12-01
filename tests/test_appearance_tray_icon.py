"""Tests for Appearance/TrayIcon and Appearance/TrayIcon.color (ledger item #153)."""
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
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.settings_panel import SettingsDialog
from ui.theme import DEFAULT_TRAY_ICON_COLOR, VALID_TRAY_ICON_MODES, apply_theme, build_tray_icon
from utils.settings import Settings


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


class TrayIconPureAndSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="tray-icon-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"

    def tearDown(self):
        self.temp.cleanup()

    def test_defaults_validation_and_system_local_transfer_protection(self):
        defaults_json = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(defaults_json["tray_icon_mode"], "src")
        self.assertEqual(defaults_json["tray_icon_color"], "#ffffffff")
        s = Settings()
        self.assertEqual(s.tray_icon_mode, "src")
        self.assertEqual(s.tray_icon_color, DEFAULT_TRAY_ICON_COLOR)
        self.assertEqual(VALID_TRAY_ICON_MODES, ("auto", "src", "color", "hide"))

        for valid_mode in (*VALID_TRAY_ICON_MODES, str(self.root / "custom.png")):
            replace(s, tray_icon_mode=valid_mode).validate()

        for bad_mode in ("", "   ", 123, r"C:\custom_tray.png"):
            with self.subTest(bad_mode=bad_mode):
                with self.assertRaises(ValueError):
                    replace(s, tray_icon_mode=bad_mode).validate()

        for bad_color in ("#ffffff", "white", "", 123):
            with self.subTest(bad_color=bad_color):
                with self.assertRaises(ValueError):
                    replace(s, tray_icon_color=bad_color).validate()

        # setFlagSystemLocal: importing a profile with tray_icon_mode="hide" must not hide local tray
        profile_path = self.root / "profile.json"
        export_settings(replace(s, tray_icon_mode="hide", tray_icon_color="#ff00e676"), profile_path)
        local = Settings(tray_icon_mode="auto")
        imported = import_settings(profile_path, local)
        self.assertEqual(imported.tray_icon_mode, "auto")
        self.assertEqual(imported.tray_icon_color, "#ff00e676")

    def test_build_tray_icon_modes_custom_path_and_disabled_shortcut_badge(self):
        # hide -> null QIcon
        self.assertTrue(build_tray_icon("hide").isNull())

        # auto on light taskbar (0) -> black glyph at center, transparent corner
        light_img = build_tray_icon("auto", system_light_state=0).pixmap(64, 64).toImage()
        self.assertEqual(light_img.pixelColor(2, 2).alpha(), 0)
        center_light = light_img.pixelColor(32, 32)
        self.assertEqual((center_light.red(), center_light.green(), center_light.blue()), (0, 0, 0))
        self.assertGreater(center_light.alpha(), 200)

        # auto on dark taskbar (1) -> white glyph at center
        dark_img = build_tray_icon("auto", system_light_state=1).pixmap(64, 64).toImage()
        center_dark = dark_img.pixelColor(32, 32)
        self.assertEqual((center_dark.red(), center_dark.green(), center_dark.blue()), (255, 255, 255))
        self.assertGreater(center_dark.alpha(), 200)

        # color -> custom tinted glyph
        tinted_img = build_tray_icon("color", "#ff00bfa5").pixmap(64, 64).toImage()
        center_tinted = tinted_img.pixelColor(32, 32)
        self.assertEqual((center_tinted.red(), center_tinted.green(), center_tinted.blue()), (0, 191, 165))
        self.assertEqual(tinted_img.pixelColor(2, 2).alpha(), 0)

        # src -> transparent custom contoured icon (`01_透明异形版`)
        src_img = build_tray_icon("src", accent_color="#ffe91e63").pixmap(64, 64).toImage()
        self.assertEqual(src_img.pixelColor(0, 0).alpha(), 0)
        opaque_count = sum(
            1 for y in range(64) for x in range(64) if src_img.pixelColor(x, y).alpha() > 180
        )
        self.assertGreater(opaque_count, 400)

        # custom D: image file
        custom_file = self.root / "custom_tray.png"
        src_custom = QImage(32, 32, QImage.Format.Format_ARGB32)
        src_custom.fill(QColor("#ff7c4dff"))
        src_custom.save(str(custom_file), "PNG")
        loaded_img = build_tray_icon(str(custom_file)).pixmap(64, 64).toImage()
        self.assertEqual(loaded_img.pixelColor(32, 32).name().lower(), "#7c4dff")

        # shortcuts_disabled overlays bottom-right warning badge
        normal_q = build_tray_icon("auto", system_light_state=1, shortcuts_disabled=False).pixmap(64, 64).toImage()
        disabled_q = build_tray_icon("auto", system_light_state=1, shortcuts_disabled=True).pixmap(64, 64).toImage()
        red_pixels_normal = sum(
            1
            for y in range(32, 64)
            for x in range(32, 64)
            if normal_q.pixelColor(x, y).red() > 200 and normal_q.pixelColor(x, y).green() < 90
        )
        red_pixels_disabled = sum(
            1
            for y in range(32, 64)
            for x in range(32, 64)
            if disabled_q.pixelColor(x, y).red() > 200 and disabled_q.pixelColor(x, y).green() < 90
        )
        self.assertEqual(red_pixels_normal, 0)
        self.assertGreater(red_pixels_disabled, 40)


class TrayIconDialogAndControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="tray-icon-ctrl-")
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

    def test_dialog_radios_color_enablement_and_hide_confirmation(self):
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dlg)
        seen: list[Settings] = []
        dlg.settings_changed.connect(seen.append)

        selector = dlg.tray_icon
        self.assertTrue(selector.src_radio.isChecked())
        self.assertFalse(selector.color_button.isEnabled())
        self.assertFalse(selector._settings_label.font().bold())

        # Select color mode -> enables color button & bolds label
        selector.color_radio.click()
        self.app.processEvents()
        self.assertEqual(seen[-1].tray_icon_mode, "color")
        self.assertTrue(selector.color_button.isEnabled())
        self.assertTrue(selector._settings_label.font().bold())

        selector.color_button.setValue("#ffff5722")
        self.app.processEvents()
        self.assertEqual(seen[-1].tray_icon_color, "#ffff5722")

        # Click hide -> decline confirmation -> stays on "color"
        with patch("ui.color_mode_selector.QMessageBox.warning", return_value=QMessageBox.StandardButton.No) as warn:
            selector.hide_radio.click()
            self.app.processEvents()
        warn.assert_called_once()
        self.assertEqual(selector.value(), "color")
        self.assertTrue(selector.color_radio.isChecked())
        self.assertFalse(selector.hide_radio.isChecked())
        self.assertEqual(dlg.candidate().tray_icon_mode, "color")

        # Click hide -> accept confirmation -> switches to "hide"
        with patch("ui.color_mode_selector.QMessageBox.warning", return_value=QMessageBox.StandardButton.Yes):
            selector.hide_radio.click()
            self.app.processEvents()
        self.assertEqual(selector.value(), "hide")
        self.assertTrue(selector.hide_radio.isChecked())
        self.assertEqual(seen[-1].tray_icon_mode, "hide")

        # Restore defaults -> returns to src + #ffffffff
        with patch("ui.settings_panel.QMessageBox.question", return_value=QMessageBox.StandardButton.Yes):
            dlg.restore_defaults()
        self.assertEqual(dlg.candidate().tray_icon_mode, "src")
        self.assertEqual(dlg.candidate().tray_icon_color, "#ffffffff")

    def test_controller_applies_tray_visibility_color_and_shortcut_badge(self):
        self.controller.exit_on_settings_close = False
        with patch.object(self.controller.tray, "hide") as mock_hide, patch.object(
            self.controller.tray, "show"
        ) as mock_show:
            self.controller.apply_settings(replace(self.controller.settings, tray_icon_mode="hide"))
            mock_hide.assert_called_once()
            mock_show.assert_not_called()

        with patch.object(self.controller.tray, "show") as mock_show:
            self.controller.apply_settings(
                replace(self.controller.settings, tray_icon_mode="color", tray_icon_color="#ff2979ff")
            )
            mock_show.assert_called_once()
        icon_normal = self.controller.tray.icon().pixmap(64, 64).toImage()
        self.assertEqual(icon_normal.pixelColor(32, 32).name().lower(), "#2979ff")

        # Disabling shortcuts refreshes tray icon with bottom-right badge
        self.controller.set_shortcuts_disabled(True)
        icon_disabled = self.controller.tray.icon().pixmap(64, 64).toImage()
        self.assertNotEqual(icon_normal.pixelColor(48, 48), icon_disabled.pixelColor(48, 48))


if __name__ == "__main__":
    unittest.main()
