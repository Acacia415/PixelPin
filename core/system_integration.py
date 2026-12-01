"""Clean-room system startup, administrator elevation, and Explorer context menu integration (#140, #141, #143)."""
from __future__ import annotations

import ctypes
from enum import IntEnum
import json
import logging
import os
from pathlib import Path
import subprocess
import sys
import time
from typing import Protocol, Sequence
from uuid import uuid4

from utils.settings import data_directory

log = logging.getLogger("pixelpin.system_integration")


class ExplorerContextMenuMode(IntEnum):
    DISABLED = 0
    IMAGE_FILES_ONLY = 1
    ALL_FILES = 2


VALID_CONTEXT_MENU_MODES = frozenset(int(item) for item in ExplorerContextMenuMode)

# Strictly ordered per 0x14003c730 lines 584-597: 1 -> Image files only, 2 -> All files, 0 -> Disabled
CONTEXT_MENU_CHOICES: tuple[tuple[str, int], ...] = (
    ("仅图像文件", int(ExplorerContextMenuMode.IMAGE_FILES_ONLY)),
    ("所有文件", int(ExplorerContextMenuMode.ALL_FILES)),
    ("禁用", int(ExplorerContextMenuMode.DISABLED)),
)

# Strictly aligned with 0x140094b60 fixed 10 image extensions
CONTEXT_MENU_IMAGE_EXTENSIONS: tuple[str, ...] = (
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
)

CONTEXT_MENU_TITLE = "使用 PixPin 贴图"
RUN_REGISTRY_SUBKEY = r"Software\Microsoft\Windows\CurrentVersion\Run"
RUN_REGISTRY_VALUE_NAME = "PixelPin"
ALL_FILES_SHELL_SUBKEY = r"Software\Classes\*\shell\PixelPin"

ADMIN_DRAG_DROP_WARNING_MESSAGE = (
    "拖放不可用：以管理员模式运行时，无法将文件拖放到悬浮球或工具栏。"
)


def is_current_process_admin() -> bool:
    """Check whether the current Windows process holds administrator privileges."""
    if os.name != "nt":
        return False
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        return False


def _default_main_script() -> Path:
    return Path(__file__).resolve().parents[1] / "main.py"


def _preferred_python_executable(executable: str | None = None) -> str:
    exe_path = Path(executable or sys.executable)
    if exe_path.name.lower() == "python.exe":
        gui_candidate = exe_path.with_name("pythonw.exe")
        if gui_candidate.is_file():
            return str(gui_candidate)
    return str(exe_path)


def build_launch_command(
    *extra_args: str,
    executable: str | None = None,
    script_path: Path | None = None,
) -> str:
    """Build a properly quoted Windows command line for auto-run or Explorer verbs."""
    if getattr(sys, "frozen", False) and executable is None and script_path is None:
        base_parts = [str(Path(sys.executable).resolve())]
    else:
        py_exe = _preferred_python_executable(executable)
        main_py = str((script_path or _default_main_script()).resolve())
        base_parts = [py_exe, main_py]

    quoted_base = subprocess.list2cmdline(base_parts)
    if not extra_args:
        return quoted_base

    formatted_tail: list[str] = []
    for arg in extra_args:
        if arg == "%1":
            formatted_tail.append('"%1"')
        else:
            formatted_tail.append(subprocess.list2cmdline([arg]))
    return f"{quoted_base} {' '.join(formatted_tail)}"


def image_extension_shell_subkey(ext: str) -> str:
    normalized = ext.strip().lower()
    if not normalized.startswith("."):
        normalized = f".{normalized}"
    return rf"Software\Classes\SystemFileAssociations\{normalized}\shell\PixelPin"


def managed_context_menu_root_subkeys() -> tuple[str, ...]:
    return (
        *(image_extension_shell_subkey(ext) for ext in CONTEXT_MENU_IMAGE_EXTENSIONS),
        ALL_FILES_SHELL_SUBKEY,
    )


def build_expected_context_menu_registry(
    mode: int,
    *,
    menu_title: str = CONTEXT_MENU_TITLE,
    icon_path: str = "",
    command: str | None = None,
) -> dict[str, dict[str, str]]:
    """Compute the exact HKCU registry subkey layout for the selected context menu mode."""
    if mode not in VALID_CONTEXT_MENU_MODES:
        raise ValueError(f"未知右键菜单模式：{mode}")
    if mode == int(ExplorerContextMenuMode.DISABLED):
        return {}

    resolved_cmd = command or build_launch_command("--pin-file", "%1")
    resolved_icon = icon_path or _preferred_python_executable()
    if mode == int(ExplorerContextMenuMode.IMAGE_FILES_ONLY):
        roots = [image_extension_shell_subkey(ext) for ext in CONTEXT_MENU_IMAGE_EXTENSIONS]
    else:
        roots = [ALL_FILES_SHELL_SUBKEY]

    layout: dict[str, dict[str, str]] = {}
    for root_key in roots:
        entry = {"": menu_title}
        if resolved_icon:
            entry["Icon"] = resolved_icon
        layout[root_key] = entry
        layout[rf"{root_key}\command"] = {"": resolved_cmd}
    return layout


class SystemIntegrationBackend(Protocol):
    is_admin: bool

    def sync_auto_run(
        self,
        enabled: bool,
        *,
        run_as_admin: bool = False,
        command: str | None = None,
    ) -> None: ...

    def sync_context_menu(
        self,
        mode: int,
        *,
        menu_title: str = CONTEXT_MENU_TITLE,
        icon_path: str = "",
        command: str | None = None,
    ) -> None: ...

    def request_restart_as_admin(
        self,
        extra_args: Sequence[str] = ("--tray",),
    ) -> bool: ...


class InMemorySystemIntegrationBackend:
    """Side-effect-free virtual system integration backend (default when host mutation is disabled)."""

    def __init__(self, *, is_admin: bool = False) -> None:
        self.is_admin = bool(is_admin)
        self.auto_run_enabled: bool = False
        self.auto_run_as_admin: bool = False
        self.auto_run_command: str = ""
        self.context_menu_mode: int = int(ExplorerContextMenuMode.DISABLED)
        self.registered_registry_keys: dict[str, dict[str, str]] = {}
        self.elevated_restart_requests: list[tuple[str, ...]] = []

    def sync_auto_run(
        self,
        enabled: bool,
        *,
        run_as_admin: bool = False,
        command: str | None = None,
    ) -> None:
        self.auto_run_enabled = bool(enabled)
        self.auto_run_as_admin = bool(enabled and run_as_admin and self.is_admin)
        if self.auto_run_enabled:
            self.auto_run_command = command or build_launch_command("--tray")
        else:
            self.auto_run_command = ""

    def sync_context_menu(
        self,
        mode: int,
        *,
        menu_title: str = CONTEXT_MENU_TITLE,
        icon_path: str = "",
        command: str | None = None,
    ) -> None:
        self.context_menu_mode = int(mode)
        self.registered_registry_keys = build_expected_context_menu_registry(
            mode,
            menu_title=menu_title,
            icon_path=icon_path,
            command=command,
        )

    def request_restart_as_admin(
        self,
        extra_args: Sequence[str] = ("--tray",),
    ) -> bool:
        self.elevated_restart_requests.append(tuple(extra_args))
        return True


class WindowsRegistrySystemIntegrationBackend:
    """Opt-in HKCU user-mode registry backend for real desktop sessions."""

    def __init__(
        self,
        *,
        is_admin: bool | None = None,
        allow_host_mutation: bool = False,
    ) -> None:
        if not allow_host_mutation:
            raise PermissionError("宿主系统注册表写入默认关闭，需显式开启 allow_host_mutation")
        self.is_admin = is_current_process_admin() if is_admin is None else bool(is_admin)
        self._allow_host_mutation = True

    def sync_auto_run(
        self,
        enabled: bool,
        *,
        run_as_admin: bool = False,
        command: str | None = None,
    ) -> None:
        import winreg

        resolved_cmd = command or build_launch_command("--tray")
        with winreg.CreateKeyEx(
            winreg.HKEY_CURRENT_USER,
            RUN_REGISTRY_SUBKEY,
            0,
            winreg.KEY_SET_VALUE,
        ) as key:
            if enabled:
                winreg.SetValueEx(
                    key,
                    RUN_REGISTRY_VALUE_NAME,
                    0,
                    winreg.REG_SZ,
                    resolved_cmd,
                )
            else:
                try:
                    winreg.DeleteValue(key, RUN_REGISTRY_VALUE_NAME)
                except FileNotFoundError:
                    pass

    @staticmethod
    def _delete_shell_tree(winreg_mod, shell_subkey: str) -> None:
        for leaf in (rf"{shell_subkey}\command", shell_subkey):
            try:
                winreg_mod.DeleteKey(winreg_mod.HKEY_CURRENT_USER, leaf)
            except FileNotFoundError:
                pass

    def sync_context_menu(
        self,
        mode: int,
        *,
        menu_title: str = CONTEXT_MENU_TITLE,
        icon_path: str = "",
        command: str | None = None,
    ) -> None:
        import winreg

        expected = build_expected_context_menu_registry(
            mode,
            menu_title=menu_title,
            icon_path=icon_path,
            command=command,
        )
        for root_subkey in managed_context_menu_root_subkeys():
            if root_subkey not in expected:
                self._delete_shell_tree(winreg, root_subkey)

        for subkey, values in expected.items():
            with winreg.CreateKeyEx(
                winreg.HKEY_CURRENT_USER,
                subkey,
                0,
                winreg.KEY_SET_VALUE,
            ) as key:
                for value_name, value_data in values.items():
                    winreg.SetValueEx(key, value_name, 0, winreg.REG_SZ, value_data)

    def request_restart_as_admin(
        self,
        extra_args: Sequence[str] = ("--tray",),
    ) -> bool:
        if os.name != "nt":
            return False
        if getattr(sys, "frozen", False):
            target_exe = str(Path(sys.executable).resolve())
            params = subprocess.list2cmdline(list(extra_args))
        else:
            target_exe = _preferred_python_executable()
            params = subprocess.list2cmdline([str(_default_main_script().resolve()), *extra_args])
        rc = ctypes.windll.shell32.ShellExecuteW(None, "runas", target_exe, params, None, 1)
        return int(rc) > 32


def create_default_system_integration_backend(
    *,
    is_admin: bool | None = None,
    allow_host_mutation: bool | None = None,
) -> SystemIntegrationBackend:
    """Create the default backend.

    Installed frozen builds write to HKCU by default unless explicitly disabled or
    sandboxed; source/test runs stay side-effect-free unless explicitly enabled.
    """
    from utils.storage_policy import enforced_drive, is_frozen_app

    resolved_admin = is_current_process_admin() if is_admin is None else bool(is_admin)
    if allow_host_mutation is None:
        explicit_enable = os.environ.get("PIXELPIN_ENABLE_HOST_SYSTEM_INTEGRATION")
        explicit_disable = os.environ.get("PIXELPIN_DISABLE_HOST_SYSTEM_INTEGRATION") == "1"
        is_offscreen = os.environ.get("QT_QPA_PLATFORM", "").lower() == "offscreen"
        if os.name != "nt" or explicit_disable or is_offscreen:
            allow_host_mutation = False
        elif explicit_enable is not None:
            allow_host_mutation = explicit_enable == "1"
        else:
            allow_host_mutation = bool(is_frozen_app() and enforced_drive() is None)
    if allow_host_mutation:
        return WindowsRegistrySystemIntegrationBackend(
            is_admin=resolved_admin,
            allow_host_mutation=True,
        )
    return InMemorySystemIntegrationBackend(is_admin=resolved_admin)


def is_windows_auto_run_registered() -> bool:
    """Return True if HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run\\PixelPin is set."""
    if os.name != "nt":
        return False
    try:
        import winreg

        with winreg.OpenKey(
            winreg.HKEY_CURRENT_USER,
            RUN_REGISTRY_SUBKEY,
            0,
            winreg.KEY_QUERY_VALUE,
        ) as key:
            val, _ = winreg.QueryValueEx(key, RUN_REGISTRY_VALUE_NAME)
            return bool(isinstance(val, str) and val.strip())
    except OSError:
        return False


def sync_installer_autorun_setting(enabled: bool, *, sync_registry: bool = True) -> bool:
    """Persist installer's auto-start checkbox selection into settings.json (and optionally HKCU)."""
    from dataclasses import replace as dc_replace
    from utils.settings import Settings
    from utils.storage_policy import bundle_root

    target_bool = bool(enabled)
    settings_path = data_directory() / "settings.json"
    try:
        loaded = Settings.load()
        updated = dc_replace(loaded, run_after_boot=target_bool)
        updated.save()
    except Exception:
        raw_data: dict[str, object] = {}
        defaults_path = bundle_root() / "config" / "defaults.json"
        if defaults_path.is_file():
            try:
                raw_data.update(json.loads(defaults_path.read_text(encoding="utf-8")))
            except (OSError, ValueError):
                pass
        if settings_path.is_file():
            try:
                existing = json.loads(settings_path.read_text(encoding="utf-8"))
                if isinstance(existing, dict):
                    raw_data.update(existing)
            except (OSError, ValueError):
                pass
        raw_data["run_after_boot"] = target_bool
        tmp = settings_path.with_suffix(".json.tmp")
        tmp.write_text(json.dumps(raw_data, ensure_ascii=False, indent=2), encoding="utf-8")
        tmp.replace(settings_path)

    if sync_registry and os.name == "nt":
        backend = WindowsRegistrySystemIntegrationBackend(allow_host_mutation=True)
        backend.sync_auto_run(target_bool)
    return target_bool


class LocalSystemStateStore:
    """Local device state store aligned with PixLocalStorage keys."""

    def __init__(self, root_dir: Path | None = None) -> None:
        from utils.storage_policy import require_storage_path
        base = require_storage_path(root_dir if root_dir is not None else data_directory(), "本地系统状态")
        base.mkdir(parents=True, exist_ok=True)
        self._path = base / "local_state.json"

    @property
    def path(self) -> Path:
        return self._path

    def _read(self) -> dict[str, object]:
        if not self._path.is_file():
            return {}
        try:
            raw = json.loads(self._path.read_text(encoding="utf-8"))
            return raw if isinstance(raw, dict) else {}
        except (OSError, ValueError):
            return {}

    def _write(self, data: dict[str, object]) -> None:
        tmp = self._path.with_suffix(".json.tmp")
        tmp.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")
        tmp.replace(self._path)

    def get_run_as_admin(self) -> bool:
        return bool(self._read().get("RunAsAdmin", False))

    def set_run_as_admin(self, enabled: bool) -> None:
        data = self._read()
        data["RunAsAdmin"] = bool(enabled)
        self._write(data)

    def clear_run_as_admin(self) -> None:
        data = self._read()
        if "RunAsAdmin" in data:
            data.pop("RunAsAdmin", None)
            self._write(data)

    def set_open_configuration_after_start(self, category: str) -> None:
        data = self._read()
        data["OpenConfigurationAfterStart"] = str(category)
        self._write(data)

    def pop_open_configuration_after_start(self) -> str:
        data = self._read()
        raw = data.pop("OpenConfigurationAfterStart", "")
        if raw:
            self._write(data)
        return str(raw) if isinstance(raw, str) else ""

    def is_admin_drag_drop_warned(self) -> bool:
        return bool(self._read().get("AdminDragDropWarned", False))

    def mark_admin_drag_drop_warned(self) -> None:
        data = self._read()
        data["AdminDragDropWarned"] = True
        self._write(data)

    def is_dev_mode(self) -> bool:
        return bool(self._read().get("DevMode", False))

    def set_dev_mode(self, enabled: bool) -> None:
        data = self._read()
        data["DevMode"] = bool(enabled)
        self._write(data)

    def get_skip_upgrade_version(self) -> str:
        val = self._read().get("SkipUpgradeVersion", "")
        return str(val) if isinstance(val, str) else ""

    def set_skip_upgrade_version(self, version: str) -> None:
        data = self._read()
        data["SkipUpgradeVersion"] = str(version)
        self._write(data)

    def clear_skip_upgrade_version(self) -> None:
        data = self._read()
        if "SkipUpgradeVersion" in data:
            data.pop("SkipUpgradeVersion", None)
            self._write(data)


class PinFileIpcQueue:
    """File-based single-instance IPC inbox for Explorer `--pin-file` requests."""

    def __init__(self, root_dir: Path | None = None) -> None:
        from utils.storage_policy import require_storage_path
        base = require_storage_path(root_dir if root_dir is not None else data_directory(), "IPC 投递目录")
        self._inbox = base / "ipc_inbox"

    @property
    def inbox_dir(self) -> Path:
        return self._inbox

    def enqueue_pin_files(self, paths: Sequence[str | Path]) -> Path:
        normalized = [str(Path(p).resolve()) for p in paths if str(p).strip()]
        if not normalized:
            raise ValueError("未提供可投递的文件路径")
        self._inbox.mkdir(parents=True, exist_ok=True)
        stamp = f"{time.time_ns():020d}-{uuid4().hex[:8]}"
        target = self._inbox / f"pin-{stamp}.json"
        tmp = target.with_suffix(".json.tmp")
        payload = {"action": "pin_files", "paths": normalized}
        tmp.write_text(json.dumps(payload, ensure_ascii=False), encoding="utf-8")
        tmp.replace(target)
        return target

    def drain_pin_files(self) -> list[Path]:
        if not self._inbox.is_dir():
            return []
        collected: list[Path] = []
        for entry in sorted(self._inbox.glob("pin-*.json")):
            try:
                payload = json.loads(entry.read_text(encoding="utf-8"))
                if isinstance(payload, dict) and payload.get("action") == "pin_files":
                    raw_paths = payload.get("paths", [])
                    if isinstance(raw_paths, list):
                        for item in raw_paths:
                            if isinstance(item, str) and item.strip():
                                collected.append(Path(item))
            except (OSError, ValueError) as exc:
                log.warning("Ignoring malformed IPC pin payload %s: %s", entry, exc)
            finally:
                try:
                    entry.unlink(missing_ok=True)
                except OSError:
                    pass
        return collected
