"""Tests for standard Windows installer paths, portable mode, drive policy, and internal workers."""
from __future__ import annotations

import json
import os
from pathlib import Path
import ssl
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import utils.ssl_compat as ssl_compat
from utils.ssl_compat import (
    build_verified_ssl_context,
    ensure_ssl_runtime_ready,
    resolve_certifi_cafile,
    sanitize_ssl_environment,
)
from utils.storage_policy import (
    bundle_root,
    default_data_directory,
    enforced_drive,
    is_storage_path_allowed,
    require_storage_path,
)


class PackagingAndStoragePolicyTests(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.root = Path(self._tmp.name).resolve()

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_unrestricted_mode_allows_standard_windows_drives(self) -> None:
        with patch.dict(os.environ, {"PIXELPIN_ENFORCE_DRIVE": ""}, clear=False):
            self.assertIsNone(enforced_drive())
            self.assertTrue(is_storage_path_allowed(r"C:\Users\Public\Pictures\shot.png"))
            resolved = require_storage_path(r"C:\Users\Public\Pictures\shot.png", "保存路径")
            self.assertEqual(resolved.drive.upper(), "C:")

    def test_sandbox_mode_enforces_configured_drive(self) -> None:
        with patch.dict(os.environ, {"PIXELPIN_ENFORCE_DRIVE": "D:"}, clear=False):
            self.assertEqual(enforced_drive(), "D:")
            self.assertFalse(is_storage_path_allowed(r"C:\Users\Public\Pictures\shot.png"))
            with self.assertRaisesRegex(ValueError, "D 盘"):
                require_storage_path(r"C:\Users\Public\Pictures\shot.png", "保存路径")

    def test_frozen_installed_mode_uses_localappdata_and_portable_flag_uses_exe_dir(self) -> None:
        fake_exe_dir = self.root / "ProgramFiles" / "PixelPin"
        fake_exe_dir.mkdir(parents=True)
        fake_exe = fake_exe_dir / "PixelPin.exe"
        fake_exe.write_bytes(b"MZ")
        fake_local_appdata = self.root / "LocalAppData"
        fake_meipass = fake_exe_dir / "_internal"
        fake_meipass.mkdir()

        env = {
            "PIXELPIN_DATA_DIR": "",
            "LOCALAPPDATA": str(fake_local_appdata),
            "PIXELPIN_ENFORCE_DRIVE": "",
        }
        with (
            patch.dict(os.environ, env, clear=False),
            patch.object(sys, "frozen", True, create=True),
            patch.object(sys, "_MEIPASS", str(fake_meipass), create=True),
            patch.object(sys, "executable", str(fake_exe)),
        ):
            self.assertEqual(bundle_root(), fake_meipass.resolve())
            self.assertEqual(
                default_data_directory(),
                fake_local_appdata / "PixelPin" / "data",
            )
            (fake_exe_dir / "portable.flag").write_text("", encoding="utf-8")
            self.assertEqual(default_data_directory(), fake_exe_dir.resolve() / "data")

    def test_main_internal_detector_worker_flag_dispatches_cleanly(self) -> None:
        repo_root = Path(__file__).resolve().parents[1]
        proc = subprocess.Popen(
            [sys.executable, str(repo_root / "main.py"), "--internal-detector-worker"],
            cwd=str(repo_root),
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
        )
        try:
            assert proc.stdin is not None and proc.stdout is not None
            req = {"command": "probe", "id": 7, "hwnd": 0, "point": [10, 10], "window": [0, 0, 100, 100]}
            proc.stdin.write(json.dumps(req) + "\n")
            proc.stdin.flush()
            line = proc.stdout.readline()
            proc.stdin.close()
            payload = json.loads(line)
            self.assertEqual(payload.get("type"), "probe")
            self.assertEqual(payload.get("id"), 7)
            self.assertEqual(payload.get("backend"), "window")
        finally:
            if proc.stdin and not proc.stdin.closed:
                proc.stdin.close()
            if proc.stdout:
                proc.stdout.close()
            if proc.stderr:
                proc.stderr.close()
            proc.terminate()
            proc.wait(timeout=5)

    def test_ssl_compat_recovers_from_missing_stdlib_pem_and_broken_env_vars(self) -> None:
        missing_file = str(self.root / "missing" / "cert.pem")
        missing_dir = str(self.root / "missing_certs_dir")
        missing_keylog = str(self.root / "missing_parent" / "sslkeys.log")

        orig_new = ssl.SSLContext.__dict__["__new__"]
        orig_ready = ssl_compat._RUNTIME_READY

        def _broken_new(cls, protocol=None, *args, **kwargs):
            raise FileNotFoundError(2, "No such file or directory")

        try:
            ssl_compat._RUNTIME_READY = False
            ssl.SSLContext.__new__ = _broken_new  # type: ignore[method-assign]
            with patch.dict(
                os.environ,
                {
                    "SSL_CERT_FILE": missing_file,
                    "SSL_CERT_DIR": missing_dir,
                    "SSLKEYLOGFILE": missing_keylog,
                },
                clear=False,
            ):
                sanitize_ssl_environment()
                self.assertNotIn("SSL_CERT_FILE", os.environ)
                self.assertNotIn("SSL_CERT_DIR", os.environ)
                self.assertNotIn("SSLKEYLOGFILE", os.environ)

                ensure_ssl_runtime_ready()
                ctx_urllib3 = build_verified_ssl_context(for_urllib3=True)
                ctx_stdlib = build_verified_ssl_context(for_urllib3=False)
                self.assertGreater(ctx_urllib3.cert_store_stats()["x509_ca"], 0)
                self.assertGreater(ctx_stdlib.cert_store_stats()["x509_ca"], 0)
                self.assertIsNotNone(resolve_certifi_cafile())
        finally:
            ssl.SSLContext.__new__ = orig_new  # type: ignore[method-assign]
            ssl_compat._RUNTIME_READY = orig_ready
            ssl_compat.shared_ssl_context.cache_clear()

    def test_pixelpin_spec_bundles_stdlib_pem_certifi_and_ssl_rthook(self) -> None:
        repo_root = Path(__file__).resolve().parents[1]
        spec_text = (repo_root / "packaging" / "pixelpin.spec").read_text(encoding="utf-8")
        rthook_path = repo_root / "packaging" / "rthooks" / "pyi_rth_ssl_certs.py"
        self.assertTrue(rthook_path.is_file())
        self.assertIn("pyi_rth_ssl_certs.py", spec_text)
        self.assertIn('collect_data_files("certifi")', spec_text)
        self.assertIn('glob("*.pem")', spec_text)

    def test_frozen_default_backend_uses_windows_registry_while_sandbox_stays_in_memory(self) -> None:
        from core.system_integration import (
            InMemorySystemIntegrationBackend,
            WindowsRegistrySystemIntegrationBackend,
            create_default_system_integration_backend,
        )

        # Sandbox / offscreen stays in-memory even if frozen
        with (
            patch.object(sys, "frozen", True, create=True),
            patch.dict(os.environ, {"PIXELPIN_ENFORCE_DRIVE": "D:", "QT_QPA_PLATFORM": ""}, clear=False),
        ):
            self.assertIsInstance(
                create_default_system_integration_backend(is_admin=False),
                InMemorySystemIntegrationBackend,
            )

        # Real installed frozen app on Windows uses WindowsRegistrySystemIntegrationBackend
        if os.name == "nt":
            with (
                patch.object(sys, "frozen", True, create=True),
                patch.dict(
                    os.environ,
                    {
                        "PIXELPIN_ENFORCE_DRIVE": "",
                        "QT_QPA_PLATFORM": "",
                        "PIXELPIN_ENABLE_HOST_SYSTEM_INTEGRATION": "",
                        "PIXELPIN_DISABLE_HOST_SYSTEM_INTEGRATION": "",
                    },
                    clear=False,
                ),
            ):
                os.environ.pop("PIXELPIN_ENABLE_HOST_SYSTEM_INTEGRATION", None)
                self.assertIsInstance(
                    create_default_system_integration_backend(is_admin=False),
                    WindowsRegistrySystemIntegrationBackend,
                )

    def test_installer_autorun_cli_syncs_settings_json_preserving_existing_fields(self) -> None:
        repo_root = Path(__file__).resolve().parents[1]
        data_dir = self.root / "user_data"
        data_dir.mkdir(parents=True)
        settings_path = data_dir / "settings.json"
        settings_path.write_text(
            json.dumps({"pin_wheel_step": 35, "ai_model": "gpt-6-luna", "run_after_boot": False}, ensure_ascii=False),
            encoding="utf-8",
        )
        env = dict(os.environ)
        env["PIXELPIN_DATA_DIR"] = str(data_dir)

        res_on = subprocess.run(
            [sys.executable, str(repo_root / "main.py"), "--internal-sync-installer-autorun", "1", "--no-registry"],
            cwd=str(self.root),
            env=env,
            capture_output=True,
            text=True,
            timeout=15,
        )
        self.assertEqual(res_on.returncode, 0, msg=res_on.stderr)
        saved_on = json.loads(settings_path.read_text(encoding="utf-8"))
        self.assertTrue(saved_on["run_after_boot"])
        self.assertEqual(saved_on["pin_wheel_step"], 35)
        self.assertEqual(saved_on["ai_model"], "gpt-6-luna")

        res_off = subprocess.run(
            [sys.executable, str(repo_root / "main.py"), "--internal-sync-installer-autorun", "0", "--no-registry"],
            cwd=str(self.root),
            env=env,
            capture_output=True,
            text=True,
            timeout=15,
        )
        self.assertEqual(res_off.returncode, 0, msg=res_off.stderr)
        saved_off = json.loads(settings_path.read_text(encoding="utf-8"))
        self.assertFalse(saved_off["run_after_boot"])
        self.assertEqual(saved_off["pin_wheel_step"], 35)
        self.assertEqual(saved_off["ai_model"], "gpt-6-luna")


if __name__ == "__main__":
    unittest.main()
