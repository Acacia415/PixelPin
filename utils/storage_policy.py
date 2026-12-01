"""Runtime asset/data directory resolution and optional sandbox drive policy."""
from __future__ import annotations

import os
from pathlib import Path
import sys


def is_frozen_app() -> bool:
    """Return True when running from a packaged executable (e.g. PyInstaller)."""
    return bool(getattr(sys, "frozen", False))


def bundle_root() -> Path:
    """Return the root directory containing read-only bundled assets (`config/`, `ui/icons/`)."""
    if is_frozen_app():
        meipass = getattr(sys, "_MEIPASS", None)
        if meipass:
            return Path(meipass).resolve()
        return Path(sys.executable).resolve().parent
    return Path(__file__).resolve().parents[1]


def executable_dir() -> Path:
    """Return the directory containing `PixelPin.exe` (frozen) or repository root (source)."""
    if is_frozen_app():
        return Path(sys.executable).resolve().parent
    return Path(__file__).resolve().parents[1]


def enforced_drive() -> str | None:
    """Return normalized drive prefix (e.g. `'D:'`) when sandbox enforcement is enabled, else `None`."""
    raw = os.environ.get("PIXELPIN_ENFORCE_DRIVE", "").strip()
    if not raw:
        return None
    letter = raw[0].upper()
    if "A" <= letter <= "Z":
        return f"{letter}:"
    return None


def is_storage_path_allowed(path: str | Path, *, require_absolute: bool = False) -> bool:
    """Check whether `path` satisfies any active drive restriction without raising."""
    try:
        raw = Path(path)
        if require_absolute and not raw.is_absolute():
            return False
        req = enforced_drive()
        if req is None:
            return bool(str(raw).strip())
        if raw.drive and raw.drive.upper() != req:
            return False
        resolved = raw.resolve()
        return resolved.drive.upper() == req
    except (OSError, RuntimeError, ValueError):
        return False


def require_storage_path(
    path: str | Path,
    label: str = "保存路径",
    *,
    require_absolute: bool = False,
) -> Path:
    """Resolve `path` and enforce `PIXELPIN_ENFORCE_DRIVE` only when configured."""
    raw = Path(path)
    req = enforced_drive()
    if require_absolute and not raw.is_absolute():
        if req:
            raise ValueError(f"{label}必须位于 {req[0]} 盘")
        raise ValueError(f"{label}必须为绝对路径")
    if req and raw.drive and raw.drive.upper() != req:
        raise ValueError(f"{label}必须位于 {req[0]} 盘")
    resolved = raw.resolve()
    if req and resolved.drive.upper() != req:
        raise ValueError(f"{label}必须位于 {req[0]} 盘")
    if os.name == "nt" and not resolved.drive and not str(resolved).startswith("\\\\"):
        raise ValueError(f"{label}无效")
    return resolved


def default_data_directory() -> Path:
    """Resolve default user data directory for source, portable, or standard Windows install."""
    explicit = os.environ.get("PIXELPIN_DATA_DIR", "").strip()
    if explicit:
        return Path(explicit)
    if is_frozen_app():
        exe_dir = executable_dir()
        if (exe_dir / "portable.flag").is_file() or (exe_dir / "portable.txt").is_file():
            return exe_dir / "data"
        local_appdata = os.environ.get("LOCALAPPDATA", "").strip()
        base = Path(local_appdata) if local_appdata else (Path.home() / "AppData" / "Local")
        return base / "PixelPin" / "data"
    return Path(__file__).resolve().parents[1] / "data"
