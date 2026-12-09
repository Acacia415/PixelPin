"""Health acknowledgements shared with the Windows installation transaction."""
from __future__ import annotations

import os
from pathlib import Path
import sys

from utils.storage_policy import is_frozen_app, require_storage_path


def acknowledge_update(version: str) -> None:
    if not is_frozen_app():
        return
    directory = Path(sys.executable).resolve().parent / ".pixelpin-update"
    if not directory.is_dir():
        return
    marker = require_storage_path(directory / "healthy", "更新状态文件")
    temporary = marker.with_suffix(".pending")
    temporary.write_text(version, encoding="ascii")
    os.replace(temporary, marker)


def rolled_back_version() -> str:
    if not is_frozen_app():
        return ""
    path = Path(sys.executable).resolve().parent / ".pixelpin-update-failed"
    try:
        with require_storage_path(path, "更新回退记录").open(encoding="ascii") as stream:
            return stream.read(64).strip()
    except (OSError, ValueError):
        return ""
