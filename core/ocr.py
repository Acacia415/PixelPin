"""Zero-disk in-memory Windows native OCR (Windows.Media.Ocr) for screenshot translation."""
from __future__ import annotations

import base64
from dataclasses import dataclass
import json
import logging
import os
import re
import subprocess
from typing import Sequence

from PySide6.QtCore import QBuffer, QByteArray, QIODevice, Qt
from PySide6.QtGui import QImage

from core.geometry import PixelRect
from utils.settings import data_directory

log = logging.getLogger(__name__)

_CJK_SPACE_RE = re.compile(
    r"(?<=[\u2e80-\u9fff\u3040-\u30ff\uac00-\ud7af\uff01-\uff60])\s+"
    r"(?=[\u2e80-\u9fff\u3040-\u30ff\uac00-\ud7af\uff01-\uff60])"
)

_PS_OCR_SCRIPT = r"""
[Console]::InputEncoding = [System.Text.Encoding]::UTF8
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$ErrorActionPreference = 'Stop'
$payload = [Console]::In.ReadToEnd()
$sep = $payload.IndexOf('|')
if ($sep -lt 0) { throw 'Invalid OCR stdin payload' }
$langHint = $payload.Substring(0, $sep).Trim()
$strictLanguage = $langHint.StartsWith('!')
$langHint = $langHint.TrimStart('!')
$b64 = $payload.Substring($sep + 1).Trim()

Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null = [Windows.Media.Ocr.OcrEngine, Windows.Foundation, ContentType = WindowsRuntime]
$null = [Windows.Graphics.Imaging.BitmapDecoder, Windows.Foundation, ContentType = WindowsRuntime]
$null = [Windows.Graphics.Imaging.BitmapTransform, Windows.Foundation, ContentType = WindowsRuntime]
$null = [Windows.Globalization.Language, Windows.Foundation, ContentType = WindowsRuntime]

$asTaskGeneric = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
    $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'
})[0]
function Await-WinRT($op, [Type]$resultType) {
    $task = $asTaskGeneric.MakeGenericMethod($resultType).Invoke($null, @($op))
    $task.Wait(-1) | Out-Null
    return $task.Result
}

$bytes = [Convert]::FromBase64String($b64)
$mem = New-Object System.IO.MemoryStream(,$bytes)
try {
    $ras = [System.IO.WindowsRuntimeStreamExtensions]::AsRandomAccessStream($mem)
    $decoder = Await-WinRT ([Windows.Graphics.Imaging.BitmapDecoder]::CreateAsync($ras)) ([Windows.Graphics.Imaging.BitmapDecoder])
    $dimensionLimit = [Windows.Media.Ocr.OcrEngine]::MaxImageDimension
    $fitScale = [Math]::Min(1.0, $dimensionLimit / [double][Math]::Max($decoder.PixelWidth, $decoder.PixelHeight))
    if ($fitScale -lt 1.0) {
        $transform = New-Object Windows.Graphics.Imaging.BitmapTransform
        $transform.ScaledWidth = [uint32][Math]::Max(1, [Math]::Floor($decoder.PixelWidth * $fitScale))
        $transform.ScaledHeight = [uint32][Math]::Max(1, [Math]::Floor($decoder.PixelHeight * $fitScale))
        $bitmap = Await-WinRT ($decoder.GetSoftwareBitmapAsync(
            [Windows.Graphics.Imaging.BitmapPixelFormat]::Bgra8,
            [Windows.Graphics.Imaging.BitmapAlphaMode]::Premultiplied,
            $transform,
            [Windows.Graphics.Imaging.ExifOrientationMode]::IgnoreExifOrientation,
            [Windows.Graphics.Imaging.ColorManagementMode]::DoNotColorManage
        )) ([Windows.Graphics.Imaging.SoftwareBitmap])
    } else {
        $bitmap = Await-WinRT ($decoder.GetSoftwareBitmapAsync()) ([Windows.Graphics.Imaging.SoftwareBitmap])
    }

    $engine = $null
    if ($langHint -and $langHint -ne 'auto') {
        foreach ($tag in ($langHint -split ',')) {
            $trimmed = $tag.Trim()
            if (-not $trimmed) { continue }
            try {
                $langObj = New-Object Windows.Globalization.Language($trimmed)
                if ([Windows.Media.Ocr.OcrEngine]::IsLanguageSupported($langObj)) {
                    $engine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromLanguage($langObj)
                    if ($null -ne $engine) { break }
                }
            } catch {}
        }
    }
    if ($null -eq $engine -and $strictLanguage -and $langHint -ne 'auto') {
        throw "未安装所选 OCR 语言组件：$langHint"
    }
    if ($null -eq $engine) {
        foreach ($preferred in @('zh-Hans-CN', 'zh-CN', 'zh-Hant-TW', 'en-US')) {
            try {
                $langObj = New-Object Windows.Globalization.Language($preferred)
                if ([Windows.Media.Ocr.OcrEngine]::IsLanguageSupported($langObj)) {
                    $engine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromLanguage($langObj)
                    if ($null -ne $engine) { break }
                }
            } catch {}
        }
    }
    if ($null -eq $engine) {
        $engine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromUserProfileLanguages()
    }
    if ($null -eq $engine) {
        throw '当前系统未安装可用的 Windows OCR 语言组件'
    }

    $ocrRes = Await-WinRT ($engine.RecognizeAsync($bitmap)) ([Windows.Media.Ocr.OcrResult])
    $lines = @()
    foreach ($line in $ocrRes.Lines) {
        $minX = [double]::PositiveInfinity
        $minY = [double]::PositiveInfinity
        $maxR = 0.0
        $maxB = 0.0
        $words = @()
        foreach ($w in $line.Words) {
            $r = $w.BoundingRect
            $words += [PSCustomObject]@{text=$w.Text; x=$r.X; y=$r.Y; w=$r.Width; h=$r.Height}
            if ($r.X -lt $minX) { $minX = $r.X }
            if ($r.Y -lt $minY) { $minY = $r.Y }
            if (($r.X + $r.Width) -gt $maxR) { $maxR = $r.X + $r.Width }
            if (($r.Y + $r.Height) -gt $maxB) { $maxB = $r.Y + $r.Height }
        }
        if ([double]::IsInfinity($minX)) {
            $minX = 0.0; $minY = 0.0; $maxR = 1.0; $maxB = 1.0
        }
        $lines += [PSCustomObject]@{
            text = $line.Text
            x = [Math]::Round($minX, 1)
            y = [Math]::Round($minY, 1)
            w = [Math]::Max(1.0, [Math]::Round($maxR - $minX, 1))
            h = [Math]::Max(1.0, [Math]::Round($maxB - $minY, 1))
            words = $words
        }
    }
    $out = [PSCustomObject]@{
        lang = $engine.RecognizerLanguage.LanguageTag
        lines = $lines
        width = $bitmap.PixelWidth
        height = $bitmap.PixelHeight
        dimension_limit = $dimensionLimit
        scale_x = $bitmap.PixelWidth / [double]$decoder.PixelWidth
        scale_y = $bitmap.PixelHeight / [double]$decoder.PixelHeight
        languages = @([Windows.Media.Ocr.OcrEngine]::AvailableRecognizerLanguages | ForEach-Object {
            [PSCustomObject]@{tag=$_.LanguageTag; name=$_.DisplayName}
        })
    }
    [Console]::Out.Write(($out | ConvertTo-Json -Compress -Depth 7))
} finally {
    if ($null -ne $bitmap) { $bitmap.Dispose() }
    $mem.Dispose()
}
"""

_SOURCE_LANG_TO_WINRT_TAGS: dict[str, str] = {
    "auto": "zh-Hans-CN,en-US",
    "zh-CHS": "zh-Hans-CN,zh-CN",
    "zh-CHT": "zh-Hant-TW,zh-Hant-HK,zh-Hans-CN",
    "en": "en-US,en-GB,zh-Hans-CN",
    "ja": "ja-JP,ja,zh-Hans-CN",
    "ko": "ko-KR,ko,zh-Hans-CN",
    "fr": "fr-FR,fr,en-US",
    "de": "de-DE,de,en-US",
    "es": "es-ES,es,en-US",
    "ru": "ru-RU,ru,en-US",
}


@dataclass(frozen=True)
class OcrWord:
    text: str
    rect: PixelRect
    polygon: tuple[tuple[float, float], ...] = ()


@dataclass(frozen=True)
class OcrLine:
    text: str
    rect: PixelRect
    words: tuple[OcrWord, ...] = ()
    polygon: tuple[tuple[float, float], ...] = ()


@dataclass(frozen=True)
class OcrResult:
    lines: tuple[OcrLine, ...]
    engine_language: str = ""
    available_languages: tuple[tuple[str, str], ...] = ()
    recognition_size: tuple[int, int] = (0,0)
    dimension_limit: int = 0
    engine_name: str = 'Windows OCR'

    @property
    def full_text(self) -> str:
        return "\n".join(line.text for line in self.lines if line.text.strip())


def normalize_ocr_line_text(text: str) -> str:
    """Collapse spurious intra-CJK spaces inserted by Windows OCR while preserving Latin word spacing."""
    cleaned = " ".join((text or "").strip().split())
    if not cleaned:
        return ""
    return _CJK_SPACE_RE.sub("", cleaned)


def encode_qimage_png_bytes(image: QImage) -> bytes:
    """Serialize QImage to PNG bytes strictly in memory with zero disk files."""
    if image.isNull():
        raise ValueError("无法对空图像执行编码")
    array = QByteArray()
    buffer = QBuffer(array)
    buffer.open(QIODevice.OpenModeFlag.WriteOnly)
    try:
        if not image.save(buffer, "PNG"):
            raise RuntimeError("内存 PNG 编码失败")
    finally:
        buffer.close()
    return bytes(array.data())


def _isolated_subprocess_env() -> dict[str, str]:
    env = dict(os.environ)
    temp_root = data_directory().parent / "work" / "temp"
    temp_root.mkdir(parents=True, exist_ok=True)
    env["TEMP"] = str(temp_root)
    env["TMP"] = str(temp_root)
    return env


def recognize_image_ocr(image: QImage, source_lang: str = "auto", timeout_seconds: float = 15.0,
                        *, normalize_text: bool = True, strict_language: bool = False) -> OcrResult:
    """Recognize text lines & physical bounding boxes from a QImage purely in memory."""
    if image.isNull() or image.width() < 2 or image.height() < 2:
        return OcrResult(lines=())
    if os.name != "nt":
        raise RuntimeError("Windows 原生 OCR 仅支持 Windows 10/11")

    orig_w, orig_h = image.width(), image.height()
    scale = 1.0
    working = image.convertToFormat(QImage.Format.Format_RGB32)
    if min(orig_w, orig_h) < 460 and (orig_w * orig_h) <= 1_600_000:
        scale = 2.0
        working = working.scaled(
            orig_w * 2,
            orig_h * 2,
            Qt.AspectRatioMode.IgnoreAspectRatio,
            Qt.TransformationMode.SmoothTransformation,
        )

    png_b64 = base64.b64encode(encode_qimage_png_bytes(working)).decode("ascii")
    lang_hint = _SOURCE_LANG_TO_WINRT_TAGS.get(source_lang)
    if lang_hint is None:
        if not re.fullmatch(r"[A-Za-z]{2,3}(?:-[A-Za-z0-9]{2,8})*", source_lang):
            raise ValueError("无效的 OCR 语言标记")
        lang_hint = source_lang
    if strict_language and source_lang != 'auto':
        lang_hint = {'zh-CHS':'zh-Hans-CN','zh-CHT':'zh-Hant-TW'}.get(source_lang,source_lang)
    stdin_payload = f"{'!' if strict_language and source_lang != 'auto' else ''}{lang_hint}|{png_b64}"

    creation_flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    completed = subprocess.run(
        [
            "powershell.exe",
            "-NoLogo",
            "-NoProfile",
            "-NonInteractive",
            "-ExecutionPolicy",
            "Bypass",
            "-Command",
            _PS_OCR_SCRIPT,
        ],
        input=stdin_payload,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout_seconds,
        env=_isolated_subprocess_env(),
        creationflags=creation_flags,
    )
    if completed.returncode != 0:
        if '未安装所选 OCR 语言组件' in (completed.stderr or ''):
            raise RuntimeError(f'未安装所选识别语言：{source_lang}。请选择已安装的语言。')
        detail = (completed.stderr or completed.stdout or "未知错误").strip().splitlines()
        msg = detail[-1] if detail else "OCR 进程异常退出"
        raise RuntimeError(f"本地文字识别失败：{msg}")

    raw_out = (completed.stdout or "").strip()
    if not raw_out:
        return OcrResult(lines=())
    parsed = json.loads(raw_out)
    raw_lines: Sequence[dict] = parsed.get("lines") or []
    if isinstance(raw_lines, dict):
        raw_lines = [raw_lines]

    scale_x = scale*float(parsed.get('scale_x',1.0))
    scale_y = scale*float(parsed.get('scale_y',1.0))
    if scale_x <= 0 or scale_y <= 0:
        raise RuntimeError('OCR 返回了无效的图像比例')

    def physical_rect(entry):
        rx = max(0, min(orig_w - 1, round(float(entry.get("x", 0.0)) / scale_x)))
        ry = max(0, min(orig_h - 1, round(float(entry.get("y", 0.0)) / scale_y)))
        rw = max(1, min(orig_w - rx, round(float(entry.get("w", 1.0)) / scale_x)))
        rh = max(1, min(orig_h - ry, round(float(entry.get("h", 1.0)) / scale_y)))
        return PixelRect(rx, ry, rw, rh)

    lines: list[OcrLine] = []
    for entry in raw_lines:
        raw_text = str(entry.get("text", ""))
        text = normalize_ocr_line_text(raw_text) if normalize_text else raw_text
        if not text.strip():
            continue
        raw_words = entry.get('words') or []
        if isinstance(raw_words, dict):
            raw_words = [raw_words]
        words = tuple(OcrWord(str(word.get('text', '')), physical_rect(word)) for word in raw_words)
        lines.append(OcrLine(text=text, rect=physical_rect(entry), words=words))

    languages = parsed.get('languages') or []
    if isinstance(languages, dict):
        languages = [languages]
    return OcrResult(lines=tuple(lines), engine_language=str(parsed.get("lang", "")),
                     available_languages=tuple((str(item['tag']),str(item.get('name',item['tag'])))
                                               for item in languages),
                     recognition_size=(int(parsed.get('width',0)),int(parsed.get('height',0))),
                     dimension_limit=int(parsed.get('dimension_limit',0)))


def available_ocr_languages():
    """Read installed WinRT languages off-thread, without images or downloads."""
    if os.name != 'nt':
        raise RuntimeError('Windows OCR 语言列表仅支持 Windows')
    script = r'''
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null = [Windows.Media.Ocr.OcrEngine, Windows.Foundation, ContentType = WindowsRuntime]
$items = @([Windows.Media.Ocr.OcrEngine]::AvailableRecognizerLanguages | ForEach-Object {
    [PSCustomObject]@{tag=$_.LanguageTag; name=$_.DisplayName}
})
[Console]::Out.Write((ConvertTo-Json -InputObject $items -Compress))
'''
    completed = subprocess.run(['powershell.exe','-NoLogo','-NoProfile','-NonInteractive',
        '-ExecutionPolicy','Bypass','-Command',script],capture_output=True,text=True,
        encoding='utf-8',errors='replace',timeout=10.0,env=_isolated_subprocess_env(),
        creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    if completed.returncode != 0:
        raise RuntimeError('未能读取已安装的 OCR 语言，请稍后重试。')
    entries = json.loads(completed.stdout.strip() or '[]')
    if isinstance(entries,dict):
        entries = [entries]
    return tuple((str(entry['tag']),str(entry.get('name',entry['tag']))) for entry in entries)
