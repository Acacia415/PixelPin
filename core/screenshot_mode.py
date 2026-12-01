"""Screenshot capture engine mode mapping and Windows build gating."""
from __future__ import annotations

from enum import IntEnum
import sys


class ScreenshotMode(IntEnum):
    HIGH_COMPATIBILITY = 0
    HIGH_PERFORMANCE = 1
    AUTO = 2


SCREENSHOT_MODE_CHOICES: tuple[tuple[str, int], ...] = (
    ("高兼容性", int(ScreenshotMode.HIGH_COMPATIBILITY)),
    ("高性能 (Beta)", int(ScreenshotMode.HIGH_PERFORMANCE)),
    ("自动", int(ScreenshotMode.AUTO)),
)

MIN_DXGI_WINDOWS_BUILD = 19041
AUTO_SDR_DXGI_WINDOWS_BUILD = 20348


def current_windows_build() -> int:
    get_ver = getattr(sys, "getwindowsversion", None)
    if get_ver is None:
        return 0
    try:
        info = get_ver()
        if info.major > 10:
            return max(int(info.build), AUTO_SDR_DXGI_WINDOWS_BUILD)
        if info.major < 10:
            return 0
        return int(info.build)
    except Exception:
        return 0


def effective_capture_backend(
    mode: int,
    legacy_backend: str = "auto",
    *,
    windows_build: int | None = None,
) -> str:
    if mode == int(ScreenshotMode.AUTO) and legacy_backend in ("qt", "dxcam"):
        return legacy_backend
    build = current_windows_build() if windows_build is None else int(windows_build)
    if mode == int(ScreenshotMode.HIGH_COMPATIBILITY) or build < MIN_DXGI_WINDOWS_BUILD:
        return "qt"
    if mode == int(ScreenshotMode.HIGH_PERFORMANCE):
        return "high_performance"
    return "auto"


def should_use_dxgi_for_output(
    backend: str,
    *,
    windows_build: int | None = None,
    advanced_color: bool = False,
) -> bool:
    if backend == "qt":
        return False
    if backend in ("dxcam", "high_performance"):
        return True
    build = current_windows_build() if windows_build is None else int(windows_build)
    if build < MIN_DXGI_WINDOWS_BUILD:
        return False
    if build < AUTO_SDR_DXGI_WINDOWS_BUILD and not advanced_color:
        return False
    return True
