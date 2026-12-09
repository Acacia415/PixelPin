from __future__ import annotations

from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path
import tempfile
from threading import Event
import unittest
from unittest.mock import patch

from core.release_update import ReleaseInstaller, check_release, download_release
from core.update_health import acknowledge_update, rolled_back_version


WORK = Path(__file__).resolve().parents[1] / "work" / "temp"


def release(tag, *, preview=False, hostname="github.com"):
    name = f"PixelPin-Setup-{tag[1:]}-x64.exe"
    return {
        "tag_name": tag, "prerelease": preview,
        "assets": [{
            "name": name,
            "browser_download_url": f"https://{hostname}/Acacia415/PixelPin/releases/download/{tag}/{name}",
            "size": 12, "digest": "sha256:" + "a" * 64,
        }],
    }


class ReleaseUpdateTests(unittest.TestCase):
    def test_official_check_requires_newer_version_and_repository_asset(self):
        for data, offered in (
            (release("v1.0.10"), True),
            (release("v1.0.9"), False),
            (release("v1.0.11", hostname="example.org"), False),
        ):
            with self.subTest(tag=data["tag_name"]), patch(
                "core.release_update._open", return_value=BytesIO(json.dumps(data).encode()),
            ) as request:
                self.assertEqual(check_release(0, "1.0.9") is not None, offered)
                self.assertTrue(request.call_args.args[0].endswith("/releases/latest"))

    def test_beta_channel_skips_development_and_an_ignored_version(self):
        versions = [release("v1.0.11-dev.1", preview=True), release("v1.0.10-beta.1", preview=True)]
        for skipped in ("", "1.0.10-beta.1", ("1.0.10-beta.1", "1.0.11")):
            with patch("core.release_update._open", return_value=BytesIO(json.dumps(versions).encode())):
                result = check_release(1, "1.0.9", skipped)
            self.assertEqual(result.version if result else None, None if skipped else "1.0.10-beta.1")

    def test_download_verifies_hash_and_preserves_previous_installer_on_failure(self):
        WORK.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=WORK) as directory:
            root = Path(directory)
            data = b"installer bytes"
            installer = ReleaseInstaller("1.0.10", "test.exe", "unused", len(data), sha256(data).hexdigest())
            progress = []
            with patch("core.release_update._open", return_value=BytesIO(data)):
                path = download_release(installer, root, Event(), progress.append)
            self.assertEqual(progress, [99, 100])
            self.assertEqual(path.read_bytes(), data)
            progress.clear()
            with patch("core.release_update._open", return_value=BytesIO(b"wrong payload!!")):
                with self.assertRaisesRegex(ValueError, "校验失败"):
                    download_release(installer, root, Event(), progress.append)
            self.assertNotIn(100, progress)
            with patch("core.release_update._open", return_value=BytesIO(data)):
                cancel = Event()
                cancel.set()
                with self.assertRaisesRegex(OSError, "取消"):
                    download_release(installer, root, cancel)
            self.assertEqual(path.read_bytes(), data)
            self.assertEqual(list(path.parent.iterdir()), [path])

    def test_startup_health_and_failed_version_are_installation_local(self):
        WORK.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=WORK) as directory:
            root = Path(directory)
            transaction = root / ".pixelpin-update"
            with (
                patch("core.update_health.is_frozen_app", return_value=True),
                patch("core.update_health.sys.executable", str(root / "PixelPin.exe")),
            ):
                acknowledge_update("1.0.10")
                self.assertFalse(transaction.exists())
                transaction.mkdir()
                acknowledge_update("1.0.10")
                self.assertEqual(list(transaction.iterdir()), [transaction / "healthy"])
                self.assertEqual((transaction / "healthy").read_bytes(), b"1.0.10")
                self.assertFalse(rolled_back_version())
                (root / ".pixelpin-update-failed").write_bytes(b"1.0.10")
                self.assertEqual(rolled_back_version(), "1.0.10")
