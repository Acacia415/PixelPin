"""Local profile fixtures and offscreen import/restore integration."""
from __future__ import annotations

import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from PySide6.QtCore import QEvent
from PySide6.QtWidgets import QApplication
from shiboken6 import isValid

from core.custom_actions import CustomAction, serialize_custom_actions
from core.settings_transfer import (
    export_settings, import_settings, import_with_backup, profile_path,
)
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


class SettingsProtocolTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        work_temp = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_temp.mkdir(parents=True, exist_ok=True)
        self.temporary = tempfile.TemporaryDirectory(dir=work_temp, prefix="pixconf-")
        self.root = Path(self.temporary.name)
        self.windows = []
        self.proxy = '{"type":3,"host":"proxy.test","port":8123,"password":"secret-proxy-fixture"}'
        self.current = Settings(
            desktop_toolbar_mode=0, ai_api_key="local-ai-fixture",
            youdao_app_secret="local-youdao-fixture", network_proxy=self.proxy,
        )

    def tearDown(self):
        for window in self.windows:
            if isValid(window):
                window.close()
                window.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.temporary.cleanup()

    def write_profile(self, name, payload):
        path = self.root / name
        path.write_text(json.dumps(payload, ensure_ascii=False), encoding="utf-8")
        return path

    def test_pixconf_merges_values_available_for_windows_and_resets_only_explicit_item(self):
        path = self.write_profile("part.pixconf", {
            "Screenshot.UIDetection": {"t": 1795000000, "v": 1},
            "Screenshot.ShowInfoBar": {"t": 1795000000, "v": False},
            "Appearance.Theme Color": {"t": 1795000000, "v": str(int("80badd55", 16))},
            "Appearance.ThemeFont": {"v": "Portable fallback"},
            "Appearance.ThemeFont#s.win": {"v": "Windows fixture"},
            "Appearance.ThemeFont#s.mac": {"v": "Ignored on Windows"},
            "SaveQuality": {"t": 1795000000},
            "DesktopToolBar": {"v": 1},
            "Translate.TranslateKey": {"v": {"apiKey": "incoming-secret"}},
            "Action.unknown": {"v": {"script": "ignored fixture"}},
        })
        imported = import_settings(path, self.current)
        self.assertEqual(imported.element_detection, 1)
        self.assertFalse(imported.capture_show_info)
        self.assertEqual(imported.theme_color, "#80badd55")
        self.assertEqual(imported.theme_font, "Windows fixture")
        self.assertEqual(imported.save_quality, Settings().save_quality)
        self.assertEqual(imported.desktop_toolbar_mode, 0)
        self.assertEqual(imported.ai_api_key, self.current.ai_api_key)
        self.assertEqual(imported.network_proxy, self.proxy)

    def test_pixconf_export_contains_typed_nondefault_records_and_no_machine_values(self):
        source = Settings(
            element_detection=1, pin_wheel_step=23, theme_color="#80335577",
            theme_font="Sample Font", shortcuts_mix_keypad=False,
            ai_api_key="private-api-fixture", youdao_app_key="private-app-fixture",
            network_proxy=self.proxy, desktop_toolbar_mode=1,
        )
        path = self.root / "export.pixconf"
        export_settings(source, path)
        raw = path.read_text(encoding="utf-8")
        self.assertNotIn("private", raw)
        self.assertNotIn("secret-proxy-fixture", raw)
        tree = json.loads(raw)
        self.assertNotIn("schema", tree)
        self.assertNotIn("DesktopToolBar", tree)
        self.assertEqual(tree["Screenshot.UIDetection"]["v"], 1)
        self.assertEqual(tree["Appearance.Theme Color"]["v"], str(int("80335577", 16)))
        self.assertEqual(tree["Appearance.ThemeFont#s.win"]["v"], "Sample Font")
        self.assertTrue(all(type(item["t"]) is int for item in tree.values()))
        restored = import_settings(path, self.current)
        self.assertEqual(restored.pin_wheel_step, 23)
        self.assertEqual(restored.theme_color, "#80335577")
        self.assertFalse(restored.shortcuts_mix_keypad)
        self.assertEqual(restored.desktop_toolbar_mode, 0)

    def test_project_json_dynamic_fields_survive_and_import_cannot_replace_secrets(self):
        project = self.root / "project.json"
        actions = serialize_custom_actions([CustomAction("a", "延时", "F8", "delayScreenshot")])
        source = Settings(global_shortcut_actions=actions, network_proxy=self.proxy)
        export_settings(source, project)
        payload = json.loads(project.read_text(encoding="utf-8"))
        self.assertEqual(payload["schema"], "pixelpin-settings")
        self.assertNotIn("secret-proxy-fixture", payload["settings"]["network_proxy"])
        payload["settings"]["ai_api_key"] = "injected-fixture"
        path = self.write_profile("incoming.json", payload)
        restored = import_settings(path, self.current)
        self.assertEqual(restored.global_shortcut_actions, actions)
        self.assertEqual(restored.ai_api_key, "local-ai-fixture")
        self.assertEqual(restored.network_proxy, self.proxy)

    def test_invalid_profiles_leave_backup_intact_and_non_d_drive_is_rejected(self):
        backup = self.root / "backup.json"
        backup.write_bytes(b"prior backup")
        invalid = self.write_profile("invalid.pixconf", {"SaveQuality": {"v": 101}})
        with self.assertRaises(ValueError):
            import_with_backup(invalid, self.current, backup)
        self.assertEqual(backup.read_bytes(), b"prior backup")
        duplicate = self.root / "duplicate.pixconf"
        duplicate.write_text('{"SaveQuality":{"v":80},"SaveQuality":{"v":90}}', encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "重复"):
            import_settings(duplicate, self.current)
        with self.assertRaises(ValueError):
            profile_path(r"C:\profile-must-not-be-opened.pixconf")

    def test_dialog_applies_once_backups_and_restores_without_replacing_local_mode(self):
        dialog = SettingsDialog(self.current, has_hdr_display=False, is_admin=False)
        self.windows.append(dialog)
        backup = self.root / "before-import.json"
        profile = self.write_profile("change.pixconf", {
            "Screenshot.ShowInfoBar": {"v": False},
            "DesktopToolBar": {"v": 1},
        })
        events = []
        dialog.settings_changed.connect(events.append)
        with (
            patch.object(dialog, "_profile_backup_path", return_value=backup),
            patch("ui.settings_panel.QFileDialog.getOpenFileName", return_value=(str(profile), "PixPin")),
        ):
            dialog.import_profile()
            self.assertTrue(backup.is_file())
            self.assertEqual(len(events), 1)
            self.assertFalse(dialog.candidate().capture_show_info)
            self.assertEqual(dialog.candidate().desktop_toolbar_mode, 0)
            self.assertNotIn("local-ai-fixture", backup.read_text(encoding="utf-8"))
            dialog.restore_import_profile()
        self.assertEqual(len(events), 2)
        self.assertTrue(dialog.candidate().capture_show_info)
        self.assertEqual(dialog.candidate().ai_api_key, "local-ai-fixture")
