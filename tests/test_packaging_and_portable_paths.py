"""Tests for standard Windows installer paths, portable mode, drive policy, and internal workers."""
from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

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


if __name__ == "__main__":
    unittest.main()
