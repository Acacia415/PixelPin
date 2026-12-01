"""Offline clean-room unit tests for system integration settings (#140, #141, #143)."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QLockFile
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication

from core.settings_transfer import export_settings, import_settings
from core.system_integration import (
    ADMIN_DRAG_DROP_WARNING_MESSAGE,
    ALL_FILES_SHELL_SUBKEY,
    CONTEXT_MENU_CHOICES,
    CONTEXT_MENU_IMAGE_EXTENSIONS,
    CONTEXT_MENU_TITLE,
    ExplorerContextMenuMode,
    InMemorySystemIntegrationBackend,
    LocalSystemStateStore,
    PinFileIpcQueue,
    WindowsRegistrySystemIntegrationBackend,
    build_launch_command,
    create_default_system_integration_backend,
    image_extension_shell_subkey,
)
from main import Controller, main
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


class SystemIntegrationSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self) -> None:
        base_temp = Path(__file__).resolve().parents[1] / "work" / "temp"
        base_temp.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=str(base_temp), prefix="sys-int-")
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

    def test_defaults_and_validation(self) -> None:
        s = Settings()
        self.assertFalse(s.run_after_boot)
        self.assertFalse(s.run_as_admin)
        self.assertEqual(s.explorer_context_menu_mode, 1)
        s.validate()

        defaults_path = Path(__file__).resolve().parents[1] / "config" / "defaults.json"
        raw_defaults = json.loads(defaults_path.read_text(encoding="utf-8"))
        self.assertIs(raw_defaults["run_after_boot"], False)
        self.assertIs(raw_defaults["run_as_admin"], False)
        self.assertEqual(raw_defaults["explorer_context_menu_mode"], 1)

        for bad_mode in (-1, 3, 99, True, "1"):
            with self.subTest(mode=bad_mode), self.assertRaises(ValueError):
                replace(s, explorer_context_menu_mode=bad_mode).validate()

        for field_name in ("run_after_boot", "run_as_admin"):
            for bad_bool in (0, 1, "false", None):
                with self.subTest(field=field_name, val=bad_bool), self.assertRaises(ValueError):
                    replace(s, **{field_name: bad_bool}).validate()

    def test_context_menu_modes_and_exact_ten_image_extensions(self) -> None:
        self.assertEqual(
            CONTEXT_MENU_CHOICES,
            (("仅图像文件", 1), ("所有文件", 2), ("禁用", 0)),
        )
        self.assertEqual(
            CONTEXT_MENU_IMAGE_EXTENSIONS,
            (
                ".jpg",
                ".jpeg",
                ".png",
                ".gif",
                ".bmp",
                ".webp",
                ".ico",
                ".tiff",
                ".tif",
                ".apng",
            ),
        )
        backend = InMemorySystemIntegrationBackend(is_admin=False)
        backend.sync_context_menu(int(ExplorerContextMenuMode.IMAGE_FILES_ONLY))
        self.assertEqual(len(backend.registered_registry_keys), 20)
        for ext in CONTEXT_MENU_IMAGE_EXTENSIONS:
            subkey = image_extension_shell_subkey(ext)
            self.assertEqual(backend.registered_registry_keys[subkey][""], CONTEXT_MENU_TITLE)
            self.assertIn("--pin-file", backend.registered_registry_keys[rf"{subkey}\command"][""])
            self.assertIn('"%1"', backend.registered_registry_keys[rf"{subkey}\command"][""])
        self.assertNotIn(ALL_FILES_SHELL_SUBKEY, backend.registered_registry_keys)

        backend.sync_context_menu(int(ExplorerContextMenuMode.ALL_FILES))
        self.assertEqual(
            set(backend.registered_registry_keys.keys()),
            {ALL_FILES_SHELL_SUBKEY, rf"{ALL_FILES_SHELL_SUBKEY}\command"},
        )

        backend.sync_context_menu(int(ExplorerContextMenuMode.DISABLED))
        self.assertEqual(backend.registered_registry_keys, {})

    def test_auto_run_command_and_host_mutation_guard(self) -> None:
        cmd = build_launch_command("--tray")
        self.assertIn("main.py", cmd)
        self.assertTrue(cmd.endswith("--tray"))

        default_backend = create_default_system_integration_backend()
        self.assertIsInstance(default_backend, InMemorySystemIntegrationBackend)
        with self.assertRaises(PermissionError):
            WindowsRegistrySystemIntegrationBackend(allow_host_mutation=False)

    def test_settings_transfer_preserves_system_local_fields(self) -> None:
        remote = Settings(
            run_after_boot=True,
            run_as_admin=True,
            explorer_context_menu_mode=2,
            pin_wheel_step=25,
        )
        profile = self.root / "exported-profile.json"
        export_settings(remote, profile)

        local_machine = Settings(
            desktop_toolbar_mode=0,
            run_after_boot=False,
            run_as_admin=False,
            explorer_context_menu_mode=0,
        )
        imported = import_settings(profile, local_machine)
        self.assertEqual(imported.pin_wheel_step, 25)
        self.assertFalse(imported.run_after_boot)
        self.assertFalse(imported.run_as_admin)
        self.assertEqual(imported.explorer_context_menu_mode, 0)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

    def test_settings_dialog_non_admin_vs_admin_controls(self) -> None:
        non_admin_dlg = SettingsDialog(
            Settings(run_as_admin=True, explorer_context_menu_mode=1),
            is_admin=False,
        )
        self.dialogs.append(non_admin_dlg)
        ctrl_widget = non_admin_dlg.run_as_admin_control
        self.assertFalse(ctrl_widget.checkbox.isEnabled())
        self.assertIn("需要以管理员身份运行才能使用此设置", ctrl_widget.checkbox.text())
        self.assertFalse(ctrl_widget.restart_button.isHidden())
        self.assertFalse(non_admin_dlg.candidate().run_as_admin)

        emitted: list[Settings] = []
        non_admin_dlg.settings_changed.connect(emitted.append)
        non_admin_dlg.extra_controls["run_after_boot"].setChecked(True)
        mode_combo = non_admin_dlg.extra_controls["explorer_context_menu_mode"]
        mode_combo.setCurrentIndex(mode_combo.findData(2))
        self.assertTrue(emitted[-1].run_after_boot)
        self.assertEqual(emitted[-1].explorer_context_menu_mode, 2)

        admin_dlg = SettingsDialog(Settings(run_as_admin=False), is_admin=True)
        self.dialogs.append(admin_dlg)
        self.assertTrue(admin_dlg.run_as_admin_control.checkbox.isEnabled())
        self.assertTrue(admin_dlg.run_as_admin_control.restart_button.isHidden())
        admin_emitted: list[Settings] = []
        admin_dlg.settings_changed.connect(admin_emitted.append)
        admin_dlg.run_as_admin_control.checkbox.setChecked(True)
        self.assertTrue(admin_emitted[-1].run_as_admin)

    def test_controller_non_admin_clears_local_admin_flag_and_tray_tooltip(self) -> None:
        store = LocalSystemStateStore(self.root)
        store.set_run_as_admin(True)
        self.assertTrue(store.get_run_as_admin())

        ctrl, backend = self._make_controller(
            Settings(run_after_boot=True, run_as_admin=True),
            is_admin=False,
        )
        self.assertFalse(ctrl.settings.run_as_admin)
        self.assertFalse(store.get_run_as_admin())
        self.assertTrue(backend.auto_run_enabled)
        self.assertFalse(backend.auto_run_as_admin)
        self.assertNotIn("管理员权限", ctrl.tray.toolTip())

        admin_ctrl, admin_backend = self._make_controller(
            Settings(run_after_boot=True, run_as_admin=True),
            is_admin=True,
        )
        self.assertTrue(admin_ctrl.settings.run_as_admin)
        self.assertTrue(admin_backend.auto_run_as_admin)
        self.assertIn("管理员权限", admin_ctrl.tray.toolTip())

    def test_controller_admin_uipi_drag_drop_warning_once(self) -> None:
        ctrl, _ = self._make_controller(
            Settings(desktop_toolbar_mode=0, run_as_admin=False),
            is_admin=True,
        )
        seen_warnings: list[str] = []
        orig_notify = ctrl.notify

        def _record_notify(msg: str, error: bool = False) -> None:
            if msg == ADMIN_DRAG_DROP_WARNING_MESSAGE:
                seen_warnings.append(msg)
            orig_notify(msg, error)

        with patch.object(ctrl, "notify", side_effect=_record_notify):
            ctrl.apply_settings(replace(ctrl.settings, run_as_admin=True))
            self.assertEqual(ctrl.last_message, ADMIN_DRAG_DROP_WARNING_MESSAGE)
            self.assertTrue(ctrl.system_state.is_admin_drag_drop_warned())
            self.assertEqual(len(seen_warnings), 1)

            ctrl.apply_settings(replace(ctrl.settings, run_as_admin=False))
            ctrl.apply_settings(replace(ctrl.settings, run_as_admin=True))
            self.assertEqual(len(seen_warnings), 1)
            self.assertNotEqual(ctrl.last_message, ADMIN_DRAG_DROP_WARNING_MESSAGE)

    def test_restart_as_admin_and_startup_reopen_system_category(self) -> None:
        ctrl, backend = self._make_controller(Settings(), is_admin=False)
        ctrl.open_settings(category="外观")
        self.assertIsNotNone(ctrl.settings_dialog)
        self.dialogs.append(ctrl.settings_dialog)

        ctrl.settings_dialog.run_as_admin_control.restart_button.click()
        self.assertEqual(backend.elevated_restart_requests, [("--tray",)])
        self.assertTrue(ctrl.exit_pending)
        self.assertTrue(ctrl.system_state.get_run_as_admin())
        ctrl.shutdown()

        restarted_ctrl, _ = self._make_controller(Settings(), is_admin=True)
        opened = restarted_ctrl.consume_startup_configuration_request()
        self.assertTrue(opened)
        self.assertIsNotNone(restarted_ctrl.settings_dialog)
        self.dialogs.append(restarted_ctrl.settings_dialog)
        current_nav = restarted_ctrl.settings_dialog.navigation.currentItem()
        self.assertIsNotNone(current_nav)
        self.assertEqual(current_nav.text(), "系统")
        self.assertEqual(restarted_ctrl.system_state.pop_open_configuration_after_start(), "")

    def test_pin_files_and_single_instance_ipc_forwarding(self) -> None:
        img_file = self.root / "sample.png"
        sample_img = QImage(36, 24, QImage.Format.Format_ARGB32)
        sample_img.fill(QColor("#ff3388ff"))
        self.assertTrue(sample_img.save(str(img_file), "PNG"))

        txt_file = self.root / "readme.txt"
        txt_file.write_text("Clean-room file pin card check", encoding="utf-8")

        ctrl, _ = self._make_controller(Settings(pin_repeat_action=3))
        pins = ctrl.pin_files([img_file, txt_file, self.root / "missing.png"])
        self.assertEqual(len(pins), 2)
        self.assertEqual(len(ctrl.pins), 2)

        lock = QLockFile(str(self.root / "pixelpin.lock"))
        self.assertTrue(lock.tryLock(100))
        try:
            img2_file = self.root / "second.png"
            img2 = QImage(28, 28, QImage.Format.Format_ARGB32)
            img2.fill(QColor("#ff4caf50"))
            self.assertTrue(img2.save(str(img2_file), "PNG"))

            rc = main(["--pin-file", str(img2_file)])
            self.assertEqual(rc, 0)
            ctrl._poll_pin_file_ipc()
            self.assertEqual(len(ctrl.pins), 3)
            self.assertEqual(PinFileIpcQueue(self.root).drain_pin_files(), [])
        finally:
            lock.unlock()


if __name__ == "__main__":
    unittest.main()
