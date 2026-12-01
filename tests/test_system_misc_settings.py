"""Offline clean-room unit tests for system language, update config, and local crash diagnostics (#125, #144, #146)."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtWidgets import QApplication

from core.ocr_languages import FOLLOW_SOFTWARE, resolve_ocr_language_for_settings
from core.settings_transfer import export_settings, import_settings
from core.system_integration import (
    ALL_FILES_SHELL_SUBKEY,
    InMemorySystemIntegrationBackend,
    LocalSystemStateStore,
)
from core.system_misc import (
    APP_LANGUAGE_CHOICES,
    APP_VERSION,
    UPGRADE_MODE_CHOICES,
    LocalCrashDiagnosticsRecorder,
    LocalUpdateCoordinator,
    localized_context_menu_title,
    resolve_effective_app_language,
)
from main import Controller
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


class SystemMiscSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self) -> None:
        base_temp = Path(__file__).resolve().parents[1] / "work" / "temp"
        base_temp.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=str(base_temp), prefix="sys-misc-")
        self.root = Path(self._tmp.name)
        self._env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env_patch.start()
        self.controllers: list[Controller] = []
        self.dialogs: list[SettingsDialog] = []

    def tearDown(self) -> None:
        for dialog in reversed(self.dialogs):
            dialog.close_for_shutdown()
        for controller in reversed(self.controllers):
            controller.shutdown()
        self.app.processEvents()
        self._env_patch.stop()
        self._tmp.cleanup()

    def _make_controller(
        self,
        settings: Settings | None = None,
        *,
        is_admin: bool = False,
    ) -> tuple[Controller, InMemorySystemIntegrationBackend]:
        backend = InMemorySystemIntegrationBackend(is_admin=is_admin)
        ctrl = Controller(
            self.app,
            settings or Settings(),
            archive_root=self.root,
            system_backend=backend,
            is_admin=is_admin,
        )
        self.controllers.append(ctrl)
        return ctrl, backend

    def test_defaults_validation_and_profile_roundtrip(self) -> None:
        s = Settings()
        self.assertEqual(s.app_language, "auto")
        self.assertEqual(s.upgrade_mode, 1)
        self.assertEqual(s.upgrade_type, 0)
        self.assertFalse(s.upload_crash_information)
        s.validate()

        defaults_path = Path(__file__).resolve().parents[1] / "config" / "defaults.json"
        raw_defaults = json.loads(defaults_path.read_text(encoding="utf-8"))
        self.assertEqual(raw_defaults["app_language"], "auto")
        self.assertEqual(raw_defaults["upgrade_mode"], 1)
        self.assertEqual(raw_defaults["upgrade_type"], 0)
        self.assertIs(raw_defaults["upload_crash_information"], False)

        for bad_lang in ("", "unknown-lang", 123):
            with self.subTest(lang=bad_lang), self.assertRaises(ValueError):
                replace(s, app_language=bad_lang).validate()

        for bad_mode in (-1, 3, True, "1"):
            with self.subTest(mode=bad_mode), self.assertRaises(ValueError):
                replace(s, upgrade_mode=bad_mode).validate()

        for bad_type in (-1, 3, False, "0"):
            with self.subTest(upgrade_type=bad_type), self.assertRaises(ValueError):
                replace(s, upgrade_type=bad_type).validate()

        for bad_crash in (0, 1, "false", None):
            with self.subTest(crash=bad_crash), self.assertRaises(ValueError):
                replace(s, upload_crash_information=bad_crash).validate()

        exported = self.root / "misc-profile.json"
        custom = replace(
            s,
            app_language="en-us",
            upgrade_mode=2,
            upgrade_type=1,
            upload_crash_information=True,
        )
        export_settings(custom, exported)
        restored = import_settings(exported, Settings())
        self.assertEqual(restored.app_language, "en-us")
        self.assertEqual(restored.upgrade_mode, 2)
        self.assertEqual(restored.upgrade_type, 1)
        self.assertTrue(restored.upload_crash_information)

    def test_language_resolution_ocr_follow_and_controller_sync(self) -> None:
        self.assertEqual(APP_LANGUAGE_CHOICES[0], ("跟随系统", "auto"))
        self.assertEqual(resolve_effective_app_language("auto", system_locale="en_US"), "en-us")
        self.assertEqual(resolve_effective_app_language("auto", system_locale="zh_TW"), "zh-cht")
        self.assertEqual(resolve_effective_app_language("auto", system_locale="ja_JP"), "ja-jp")
        self.assertEqual(resolve_effective_app_language("auto"), "zh-cn")

        self.assertEqual(
            resolve_ocr_language_for_settings(Settings(app_language="auto", ocr_language=FOLLOW_SOFTWARE)),
            "zh-Hans-CN",
        )
        self.assertEqual(
            resolve_ocr_language_for_settings(Settings(app_language="en-us", ocr_language=FOLLOW_SOFTWARE)),
            "en-US",
        )
        self.assertEqual(
            resolve_ocr_language_for_settings(Settings(app_language="zh-cht", ocr_language=FOLLOW_SOFTWARE)),
            "zh-Hant-TW",
        )
        self.assertEqual(
            resolve_ocr_language_for_settings(Settings(app_language="en-us", ocr_language="ja-JP")),
            "ja-JP",
        )

        ctrl, backend = self._make_controller(
            Settings(app_language="zh-cn", explorer_context_menu_mode=2),
            is_admin=True,
        )
        self.assertEqual(ctrl.capture_action.text(), "截图")
        self.assertEqual(backend.registered_registry_keys[ALL_FILES_SHELL_SUBKEY][""], "使用 PixPin 贴图")

        ctrl.apply_settings(replace(ctrl.settings, app_language="en-us"))
        self.assertEqual(self.app.property("appLanguage"), "en-us")
        self.assertEqual(ctrl.capture_action.text(), "Capture")
        self.assertEqual(ctrl.quit_action.text(), "Quit")
        self.assertIn("Administrator rights", ctrl.tray.toolTip())
        self.assertEqual(
            backend.registered_registry_keys[ALL_FILES_SHELL_SUBKEY][""],
            localized_context_menu_title("en-us"),
        )

        ctrl.apply_settings(replace(ctrl.settings, app_language="zh-cht"))
        self.assertEqual(ctrl.capture_action.text(), "截圖")
        self.assertEqual(backend.registered_registry_keys[ALL_FILES_SHELL_SUBKEY][""], "使用 PixPin 貼圖")

        # Restore default Chinese locale property for sibling tests
        ctrl.apply_settings(replace(ctrl.settings, app_language="auto"))

    def test_upgrade_config_widget_dev_mode_and_local_update_check(self) -> None:
        self.assertEqual(
            UPGRADE_MODE_CHOICES,
            (("自动升级", 1), ("更新弹窗", 2), ("不检查", 0)),
        )
        normal_dlg = SettingsDialog(Settings(), dev_mode=False)
        self.dialogs.append(normal_dlg)
        self.assertEqual(normal_dlg.upgrade_config.type_combo.count(), 2)
        self.assertEqual(normal_dlg.upgrade_config.check_button.text(), "检查更新")

        dev_dlg = SettingsDialog(Settings(), dev_mode=True)
        self.dialogs.append(dev_dlg)
        self.assertEqual(dev_dlg.upgrade_config.type_combo.count(), 3)
        self.assertEqual(dev_dlg.upgrade_config.type_combo.itemData(2), 2)

        state = LocalSystemStateStore(self.root)
        state.set_dev_mode(True)
        state.set_skip_upgrade_version("1.2.0-beta.1")
        manifest = self.root / "release_manifest.json"
        manifest.write_text(
            json.dumps({"channels": {"0": APP_VERSION, "1": "1.2.0-beta.1", "2": "1.3.0-dev.1"}}),
            encoding="utf-8",
        )

        ctrl, _ = self._make_controller(Settings(upgrade_mode=1, upgrade_type=0))
        ctrl.open_settings(category="系统")
        self.assertIsNotNone(ctrl.settings_dialog)
        self.dialogs.append(ctrl.settings_dialog)
        self.assertEqual(ctrl.settings_dialog.upgrade_config.type_combo.count(), 3)

        res_official = ctrl.check_for_updates()
        self.assertFalse(res_official.has_update)
        self.assertEqual(ctrl.settings_dialog.upgrade_config.check_button.text(), "检查更新")

        # Switching channel from 0 -> 1 clears SkipUpgradeVersion per 0x140043a50
        type_combo = ctrl.settings_dialog.upgrade_config.type_combo
        type_combo.setCurrentIndex(type_combo.findData(1))
        self.assertEqual(ctrl.settings.upgrade_type, 1)
        self.assertEqual(state.get_skip_upgrade_version(), "")

        res_beta = ctrl.check_for_updates()
        self.assertTrue(res_beta.has_update)
        self.assertEqual(ctrl.settings_dialog.upgrade_config.check_button.text(), "发现新版本")

        # Standalone coordinator respects SkipUpgradeVersion when not cleared
        coord = LocalUpdateCoordinator(self.root, state_store=state)
        state.set_skip_upgrade_version("1.2.0-beta.1")
        skipped_res = coord.check_for_updates(1)
        self.assertFalse(skipped_res.has_update)

    def test_local_crash_diagnostics_recorder_gating_scrubbing_and_trimming(self) -> None:
        recorder = LocalCrashDiagnosticsRecorder(self.root, enabled=False, max_reports=3)
        try:
            raise RuntimeError("Failed with key sk-1234567890abcdef and http://alice:topsecret@127.0.0.1:8080")
        except RuntimeError as exc:
            disabled_path = recorder.record_exception(type(exc), exc, exc.__traceback__)
            self.assertIsNone(disabled_path)
            self.assertFalse(recorder.crash_dir.exists())

            recorder.enabled = True
            written = []
            for idx in range(5):
                report_path = recorder.record_exception(
                    type(exc),
                    exc,
                    exc.__traceback__,
                    extra_context={
                        "step": idx,
                        "ai_api_key": "sk-raw-secret-value",
                        "youdao_app_secret": "yd-secret",
                        "proxy_note": "socks5://bob:my_pass@127.0.0.1:1080",
                    },
                )
                self.assertIsNotNone(report_path)
                written.append(report_path)

        remaining = list(recorder.crash_dir.glob("crash-*.json"))
        self.assertEqual(len(remaining), 3)

        latest_text = remaining[-1].read_text(encoding="utf-8")
        self.assertNotIn("sk-1234567890abcdef", latest_text)
        self.assertNotIn("topsecret", latest_text)
        self.assertNotIn("sk-raw-secret-value", latest_text)
        self.assertNotIn("yd-secret", latest_text)
        self.assertNotIn("my_pass", latest_text)
        self.assertIn("<REDACTED>", latest_text)

        ctrl, _ = self._make_controller(
            Settings(upload_crash_information=False, ai_api_key="sk-controller-secret")
        )
        try:
            raise ValueError("Controller test boom")
        except ValueError as err:
            self.assertIsNone(ctrl.record_unhandled_exception(type(err), err, err.__traceback__))
            ctrl.apply_settings(replace(ctrl.settings, upload_crash_information=True))
            crash_file = ctrl.record_unhandled_exception(type(err), err, err.__traceback__)
            self.assertIsNotNone(crash_file)
            crash_json = crash_file.read_text(encoding="utf-8")
            self.assertNotIn("sk-controller-secret", crash_json)


if __name__ == "__main__":
    unittest.main()
