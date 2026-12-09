"""Check and download verified Windows installers from the PixelPin release repository."""
from __future__ import annotations

from dataclasses import dataclass
from hashlib import sha256
import json
import os
from pathlib import Path
import re
from tempfile import NamedTemporaryFile
from time import monotonic
from urllib.request import HTTPSHandler, HTTPRedirectHandler, Request, build_opener
from urllib.parse import urlsplit

from PySide6.QtCore import QObject, QRunnable, Signal

from core.system_misc import _parse_version_key
from utils.ssl_compat import shared_ssl_context
from utils.storage_policy import require_storage_path

_REPO = "Acacia415/PixelPin"
_API = f"https://api.github.com/repos/{_REPO}/releases"
_HOSTS = {"api.github.com", "github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com"}
_TAG = re.compile(r"v(\d+\.\d+\.\d+(?:-[A-Za-z0-9.-]+)?)\Z")
_MAX_INSTALLER_BYTES = 512 * 1024 * 1024


@dataclass(frozen=True)
class ReleaseInstaller:
    version: str
    name: str
    url: str
    size: int
    digest: str


class _ReleaseRedirects(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        url = urlsplit(newurl)
        if url.scheme != "https" or url.hostname not in _HOSTS or url.username is not None:
            raise ValueError("GitHub 更新跳转到不受支持的地址。")
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def _open(url: str):
    opener = build_opener(HTTPSHandler(context=shared_ssl_context()), _ReleaseRedirects())
    return opener.open(Request(url, headers={"User-Agent": "PixelPin-Updater"}), timeout=10)


def _installer(release: dict) -> ReleaseInstaller | None:
    tag = release.get("tag_name")
    match = _TAG.fullmatch(tag) if isinstance(tag, str) else None
    if not match or release.get("draft"):
        return None
    version = match[1]
    name = f"PixelPin-Setup-{version}-x64.exe"
    url = f"https://github.com/{_REPO}/releases/download/{tag}/{name}"
    for asset in release.get("assets", ()):
        if asset.get("name") != name or asset.get("browser_download_url") != url:
            continue
        digest = asset.get("digest")
        size = asset.get("size")
        if type(size) is int and 0 < size <= _MAX_INSTALLER_BYTES and isinstance(digest, str):
            if re.fullmatch(r"sha256:[0-9a-fA-F]{64}", digest):
                return ReleaseInstaller(version, name, url, size, digest[7:].lower())
    return None


def check_release(channel: int, current_version: str, skipped: str | tuple[str, ...] = "") -> ReleaseInstaller | None:
    with _open(f"{_API}/latest" if channel == 0 else f"{_API}?per_page=20") as response:
        data = json.loads(response.read(2 * 1024 * 1024 + 1))
    releases = [data] if channel == 0 else data
    if not isinstance(releases, list):
        raise ValueError("GitHub 返回了无效的发布信息。")
    candidates = []
    for release in releases:
        if not isinstance(release, dict) or bool(release.get("prerelease")) != (channel != 0):
            continue
        installer = _installer(release)
        if installer is None or _parse_version_key(installer.version) <= _parse_version_key(current_version):
            continue
        suffix = installer.version.partition("-")[2].lower()
        if channel and suffix.startswith(("dev", "nightly", "alpha")) != (channel == 2):
            continue
        candidates.append(installer)
    best = max(candidates, key=lambda item: _parse_version_key(item.version), default=None)
    skipped_versions = (skipped,) if isinstance(skipped, str) else skipped
    return best if best is not None and best.version not in skipped_versions else None


def download_release(installer: ReleaseInstaller, data_root: Path, cancel, progress=None) -> Path:
    path = require_storage_path(data_root / "updates" / installer.name, "更新安装包")
    path.parent.mkdir(parents=True, exist_ok=True)
    deadline = monotonic() + 900
    temporary = None
    try:
        with _open(installer.url) as response, NamedTemporaryFile(
            dir=path.parent, suffix=".part", delete=False,
        ) as stream:
            temporary = Path(stream.name)
            digest = sha256()
            received = 0
            reported = 0
            while True:
                if cancel.is_set() or monotonic() > deadline:
                    raise OSError("更新下载已取消或超时。")
                chunk = response.read(256 * 1024)
                if not chunk:
                    break
                received += len(chunk)
                if received > installer.size:
                    raise ValueError("安装包大小与发布信息不符。")
                digest.update(chunk)
                stream.write(chunk)
                percent = min(99, received * 100 // installer.size)
                if progress is not None and percent != reported:
                    progress(percent)
                    reported = percent
        if received != installer.size or digest.hexdigest() != installer.digest:
            raise ValueError("安装包校验失败，请重新下载。")
        os.replace(temporary, path)
        if progress is not None:
            progress(100)
        return path
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


class _ReleaseSignals(QObject):
    finished = Signal(object, str)
    progress = Signal(int)


class ReleaseJob(QRunnable):
    def __init__(self, operation):
        super().__init__()
        self.operation = operation
        self.signals = _ReleaseSignals()

    def run(self):
        try:
            result = self.operation(self.signals.progress.emit)
        except (OSError, ValueError, TypeError, AttributeError) as exc:
            self.signals.finished.emit(None, str(exc))
        else:
            self.signals.finished.emit(result, "")
