"""Select verified local CPU OCR for Chinese/English, with existing WinRT support."""
import base64
import math
import subprocess
from PySide6.QtCore import QThread
from core.geometry import PixelRect
from core.ocr import (
    OcrLine,
    OcrWord,
    OcrResult,
    encode_qimage_png_bytes,
    normalize_ocr_line_text,
    recognize_image_ocr,
    available_ocr_languages,
)
from core.ocr_languages import build_language_catalog_status, discover_custom_ocr_models
from core.ocr_model_store import LOCAL_LANGUAGES, local_available, supports_local
from core.local_ocr_client import client


def available_local_languages():
    local_ready = local_available()
    custom_models = discover_custom_ocr_models()
    try:
        installed = available_ocr_languages()
    except (RuntimeError, subprocess.SubprocessError, OSError):
        if not local_ready and not custom_models:
            raise
        installed = ()
    ordered: dict[str, tuple[str, str]] = {}
    if local_ready:
        for tag, name in LOCAL_LANGUAGES:
            ordered[tag.casefold()] = (tag, name)
    for tag, name, _ in custom_models:
        ordered.setdefault(tag.casefold(), (tag, name))
    for tag, name in installed:
        key = tag.casefold()
        canonical_tag = ordered[key][0] if key in ordered else tag
        ordered[key] = (canonical_tag, name)
    return tuple(ordered.values())


def language_component_catalog():
    local_ready = local_available()
    custom_models = discover_custom_ocr_models()
    try:
        installed = available_ocr_languages()
    except (RuntimeError, subprocess.SubprocessError, OSError):
        installed = ()
    return build_language_catalog_status(
        installed,
        local_ready=local_ready,
        local_pairs=LOCAL_LANGUAGES,
        custom_models=custom_models,
    )


def recognize_text(
    image,
    source_lang='auto',
    timeout_seconds=30.0,
    *,
    normalize_text=True,
    strict_language=False,
):
    if image.isNull() or image.width() < 2 or image.height() < 2:
        return OcrResult(())
    if not local_available() or not supports_local(source_lang):
        return recognize_image_ocr(
            image,
            source_lang,
            min(timeout_seconds, 15),
            normalize_text=normalize_text,
            strict_language=strict_language,
        )
    thread = QThread.currentThread()
    response = client().request(
        {'png': base64.b64encode(encode_qimage_png_bytes(image)).decode('ascii')},
        timeout=timeout_seconds,
        cancelled=thread.isInterruptionRequested,
    )

    def vertices(points):
        polygon = tuple(tuple(float(value) for value in point) for point in points)
        if (
            len(polygon) < 3
            or any(len(point) != 2 for point in polygon)
            or not all(math.isfinite(value) for point in polygon for value in point)
        ):
            raise ValueError('文字识别返回了无效坐标')
        return polygon

    def rectangle(polygon):
        xs, ys = zip(*polygon)
        x = max(0, min(image.width() - 1, math.floor(min(xs))))
        y = max(0, min(image.height() - 1, math.floor(min(ys))))
        right = max(x + 1, min(image.width(), math.ceil(max(xs))))
        bottom = max(y + 1, min(image.height(), math.ceil(max(ys))))
        return PixelRect(x, y, right - x, bottom - y)

    lines = []
    for row in response['lines']:
        text = normalize_ocr_line_text(row['text']) if normalize_text else row['text']
        words = []
        for word in row['words']:
            polygon = vertices(word['polygon'])
            words.append(OcrWord(word['text'], rectangle(polygon), polygon))
        polygon = vertices(row['polygon'])
        lines.append(OcrLine(text, rectangle(polygon), tuple(words), polygon))
    language = 'en-US' if source_lang.casefold().startswith('en') else 'zh-Hans-CN'
    return OcrResult(
        tuple(lines),
        language,
        LOCAL_LANGUAGES,
        (image.width(), image.height()),
        0,
        'RapidOCR PP-OCRv6 (CPU)',
    )


def prewarm_local_ocr():
    if local_available():
        client().prewarm()
