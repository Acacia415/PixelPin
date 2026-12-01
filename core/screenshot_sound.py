"""Clean-room procedural camera shutter WAV synthesis and async timing playback."""
from __future__ import annotations

from enum import IntFlag
import io
import math
import os
import struct
from typing import Callable
import wave

from PySide6.QtCore import QTimer


class ScreenshotSoundTiming(IntFlag):
    NONE = 0
    START_SCREENSHOT = 1
    PIN_SCREENSHOT = 2
    SAVED_SUCCESSFULLY = 4
    QUICK_SAVE = 8
    COPY_SCREENSHOT = 16


SCREENSHOT_SOUND_TIMING_CHOICES: tuple[tuple[str, int], ...] = (
    ("开始截图时", int(ScreenshotSoundTiming.START_SCREENSHOT)),
    ("贴图时", int(ScreenshotSoundTiming.PIN_SCREENSHOT)),
    ("复制截图时", int(ScreenshotSoundTiming.COPY_SCREENSHOT)),
    ("保存成功时", int(ScreenshotSoundTiming.SAVED_SUCCESSFULLY)),
    ("快速保存时", int(ScreenshotSoundTiming.QUICK_SAVE)),
)

ALL_SOUND_TIMING_MASK = (
    int(ScreenshotSoundTiming.START_SCREENSHOT)
    | int(ScreenshotSoundTiming.PIN_SCREENSHOT)
    | int(ScreenshotSoundTiming.SAVED_SUCCESSFULLY)
    | int(ScreenshotSoundTiming.QUICK_SAVE)
    | int(ScreenshotSoundTiming.COPY_SCREENSHOT)
)

_SHUTTER_WAV_CACHE: bytes | None = None


def build_shutter_wav_bytes(sample_rate: int = 44100) -> bytes:
    """Synthesize a crisp 75 ms two-curtain mechanical shutter sound in 16-bit mono WAV."""
    global _SHUTTER_WAV_CACHE
    if _SHUTTER_WAV_CACHE is not None and sample_rate == 44100:
        return _SHUTTER_WAV_CACHE

    duration_sec = 0.075
    total_samples = int(sample_rate * duration_sec)
    pcm = bytearray(total_samples * 2)
    two_pi = 2.0 * math.pi
    state = 0x5A17C3E9

    for idx in range(total_samples):
        t = idx / sample_rate
        # Deterministic LCG transient click texture (clean-room, zero external audio assets).
        state = (1664525 * state + 1013904223) & 0xFFFFFFFF
        noise = ((state >> 16) / 32768.0) - 1.0

        sample = 0.0
        if t < 0.022:
            env1 = math.exp(-t / 0.0032)
            tone1 = 0.55 * math.sin(two_pi * 2450.0 * t) + 0.30 * math.sin(two_pi * 4200.0 * t)
            sample += env1 * (tone1 + 0.35 * noise)
        if t >= 0.028:
            dt = t - 0.028
            env2 = math.exp(-dt / 0.0052)
            tone2 = 0.60 * math.sin(two_pi * 1850.0 * dt) + 0.25 * math.sin(two_pi * 3320.0 * dt)
            sample += 0.85 * env2 * (tone2 + 0.25 * noise)

        clamped = max(-1.0, min(1.0, sample * 0.30))
        struct.pack_into("<h", pcm, idx * 2, int(round(clamped * 32767.0)))

    buf = io.BytesIO()
    with wave.open(buf, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(sample_rate)
        wf.writeframes(bytes(pcm))
    wav_bytes = buf.getvalue()
    if sample_rate == 44100:
        _SHUTTER_WAV_CACHE = wav_bytes
    return wav_bytes


def play_shutter_sound_bytes(wav_bytes: bytes | None = None) -> bool:
    if os.name != "nt":
        return False
    try:
        import winsound

        payload = build_shutter_wav_bytes() if wav_bytes is None else wav_bytes
        flags = winsound.SND_MEMORY | winsound.SND_ASYNC | winsound.SND_NODEFAULT
        winsound.PlaySound(payload, flags)
        return True
    except Exception:
        return False


def trigger_screenshot_sound(
    configured_mask: int,
    event_flag: int,
    *,
    player: Callable[[int], None] | None = None,
    platform_name: str | None = None,
) -> bool:
    flag_int = int(event_flag)
    if (int(configured_mask) & flag_int) == 0:
        return False
    if player is not None:
        QTimer.singleShot(0, lambda f=flag_int: player(f))
        return True
    if platform_name == "windows":
        QTimer.singleShot(0, play_shutter_sound_bytes)
        return True
    return False
