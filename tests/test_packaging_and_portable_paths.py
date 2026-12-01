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
        self._tmp = tempfile.TemporaryDirectory()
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
            cwd=str(self.root),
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


if __name__ == "__main__":
    unittest.main()
