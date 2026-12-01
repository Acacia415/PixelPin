"""Phase 6 local-first AI recognition toolbox: Table (.xlsx), Document (.docx/.md/.tex/.pdf), Formula (LaTeX/MathML/SVG).

Grounded in `docs/research/ai-toolbox-recognition.md`:
- `0x14006dbb0` / `0x1404b3380`: desktop actions `documentRecognition`, `tableRecognition`, `formulaRecognition`
- `0x140002290`: screenshot secondary actions `OcrDocument`, `OcrTable`, `LatexRecognition` (`0x200`)
- `0x14030ada0` / `0x14031f070`: `PixTableRecDialog` & `PixTableRecWorkbook` native `.xlsx` export
- `0x140323bb0`: `PixMarkdownRecDialog` & `PixMarkdownEdit` Markdown/Preview + `.docx`/`.md`/`.tex`/`.pdf` export
- `0x1400ebd40`: `PinWindowLatex` Copy as LaTeX / Copy as MathML / Save as SVG / Export `.docx`
"""
from __future__ import annotations

import base64
import csv
from dataclasses import dataclass, replace
import html
import io
import json
import math
from pathlib import Path
import re
import statistics
from threading import Event
import time
from typing import Callable, Sequence
import urllib.request
import xml.etree.ElementTree as ET
import zipfile

import cv2
import numpy as np
from PySide6.QtCore import QBuffer, QCoreApplication, QIODevice, QMarginsF, QObject, QThread, Qt, Signal, Slot
from PySide6.QtGui import QImage, QPageLayout, QPageSize, QPdfWriter, QTextDocument

from core.geometry import PixelRect
from core.ocr import OcrLine, OcrResult, OcrWord, encode_qimage_png_bytes
from core.ocr_backend import recognize_text as default_recognize_text
from core.pin_supported_types import _format_formula_display
from core.translator import (
    AiLlmTranslator,
    _CancelledTranslation,
    _StreamingRows,
    _check_cancelled,
    _default_http_open,
    redact_translation_error,
)
from utils.settings import Settings

_OPENXML_MAIN_NS = "http://schemas.openxmlformats.org/spreadsheetml/2006/main"
_OPENXML_WORD_NS = "http://schemas.openxmlformats.org/wordprocessingml/2006/main"
AI_VISION_MAX_SIDE = 1280
AI_VISION_JPEG_QUALITY = 80
_PROGRESS_INTERVAL_SECONDS = 0.045
_PROGRESS_MAX_CHARACTERS = 32000
_PROGRESS_MAX_TABLE_ROWS = 100
_PROGRESS_MAX_TABLE_COLUMNS = 64
_THINK_BLOCK = re.compile(r"<think>.*?</think>", re.IGNORECASE | re.DOTALL)
_TABLE_ARRAY = re.compile(r"^\[\s*")

_LIST_BULLET_RE = re.compile(r"^\s*(?:[-•·▪◦*]\s+|(\d{1,3})[.)、]\s+)(.+)$")
_HEADING_NUMBER_RE = re.compile(
    r"^\s*(?:第[一二三四五六七八九十百零\d]+[章节部分篇]|[一二三四五六七八九十]+[、.]|\d+(?:\.\d+){0,2}\s+\S)"
)
_SENTENCE_END_CHARS = frozenset("。！？；.!?;:：…”)】》")

_UNICODE_TO_LATEX: tuple[tuple[str, str], ...] = (
    ("α", r"\alpha "),
    ("β", r"\beta "),
    ("γ", r"\gamma "),
    ("δ", r"\delta "),
    ("ε", r"\epsilon "),
    ("θ", r"\theta "),
    ("λ", r"\lambda "),
    ("μ", r"\mu "),
    ("π", r"\pi "),
    ("σ", r"\sigma "),
    ("τ", r"\tau "),
    ("φ", r"\phi "),
    ("ω", r"\omega "),
    ("Δ", r"\Delta "),
    ("Γ", r"\Gamma "),
    ("Λ", r"\Lambda "),
    ("Ω", r"\Omega "),
    ("Φ", r"\Phi "),
    ("Π", r"\Pi "),
    ("Σ", r"\Sigma "),
    ("Θ", r"\Theta "),
    ("∞", r"\infty "),
    ("∂", r"\partial "),
    ("∇", r"\nabla "),
    ("∑", r"\sum "),
    ("∏", r"\prod "),
    ("∫", r"\int "),
    ("∮", r"\oint "),
    ("≤", r"\leq "),
    ("≥", r"\geq "),
    ("≠", r"\neq "),
    ("≈", r"\approx "),
    ("≡", r"\equiv "),
    ("±", r"\pm "),
    ("∓", r"\mp "),
    ("×", r"\times "),
    ("·", r"\cdot "),
    ("÷", r"\div "),
    ("→", r"\rightarrow "),
    ("⇒", r"\Rightarrow "),
    ("←", r"\leftarrow "),
    ("⇐", r"\Leftarrow "),
)

_MATHML_SYMBOLS: dict[str, tuple[str, str]] = {
    "alpha": ("mi", "α"),
    "beta": ("mi", "β"),
    "gamma": ("mi", "γ"),
    "delta": ("mi", "δ"),
    "epsilon": ("mi", "ε"),
    "theta": ("mi", "θ"),
    "lambda": ("mi", "λ"),
    "mu": ("mi", "μ"),
    "pi": ("mi", "π"),
    "sigma": ("mi", "σ"),
    "tau": ("mi", "τ"),
    "phi": ("mi", "φ"),
    "omega": ("mi", "ω"),
    "Delta": ("mi", "Δ"),
    "Gamma": ("mi", "Γ"),
    "Lambda": ("mi", "Λ"),
    "Omega": ("mi", "Ω"),
    "Phi": ("mi", "Φ"),
    "Pi": ("mi", "Π"),
    "Sigma": ("mi", "Σ"),
    "Theta": ("mi", "Θ"),
    "infty": ("mi", "∞"),
    "partial": ("mo", "∂"),
    "nabla": ("mo", "∇"),
    "sum": ("mo", "∑"),
    "prod": ("mo", "∏"),
    "int": ("mo", "∫"),
    "oint": ("mo", "∮"),
    "leq": ("mo", "≤"),
    "le": ("mo", "≤"),
    "geq": ("mo", "≥"),
    "ge": ("mo", "≥"),
    "neq": ("mo", "≠"),
    "ne": ("mo", "≠"),
    "approx": ("mo", "≈"),
    "equiv": ("mo", "≡"),
    "sim": ("mo", "∼"),
    "pm": ("mo", "±"),
    "mp": ("mo", "∓"),
    "times": ("mo", "×"),
    "cdot": ("mo", "·"),
    "div": ("mo", "÷"),
    "rightarrow": ("mo", "→"),
    "to": ("mo", "→"),
    "Rightarrow": ("mo", "⇒"),
    "leftarrow": ("mo", "←"),
    "Leftarrow": ("mo", "⇐"),
    "sin": ("mi", "sin"),
    "cos": ("mi", "cos"),
    "tan": ("mi", "tan"),
    "log": ("mi", "log"),
    "ln": ("mi", "ln"),
    "lim": ("mo", "lim"),
    "max": ("mo", "max"),
    "min": ("mo", "min"),
}


@dataclass(frozen=True)
class TableRecognitionOutcome:
    rows: tuple[tuple[str, ...], ...]
    engine_label: str
    used_grid_lines: bool = False
    elapsed_ms: float = 0.0

    @property
    def row_count(self) -> int:
        return len(self.rows)

    @property
    def column_count(self) -> int:
        return max((len(r) for r in self.rows), default=0)


@dataclass(frozen=True)
class DocumentBlock:
    kind: str  # "heading" | "paragraph" | "list_item" | "table"
    text: str = ""
    level: int = 1
    ordered: bool = False
    rows: tuple[tuple[str, ...], ...] = ()


@dataclass(frozen=True)
class DocumentRecognitionOutcome:
    blocks: tuple[DocumentBlock, ...]
    markdown: str
    engine_label: str
    elapsed_ms: float = 0.0


@dataclass(frozen=True)
class FormulaRecognitionOutcome:
    latex: str
    mathml: str
    engine_label: str
    elapsed_ms: float = 0.0


@dataclass(frozen=True)
class _TextToken:
    text: str
    rect: PixelRect

    @property
    def cx(self) -> float:
        return self.rect.x + self.rect.width * 0.5

    @property
    def cy(self) -> float:
        return self.rect.y + self.rect.height * 0.5


def ensure_d_drive_path(output_path: str | Path) -> Path:
    from utils.storage_policy import require_storage_path

    resolved = require_storage_path(output_path, "导出文件路径")
    resolved.parent.mkdir(parents=True, exist_ok=True)
    return resolved


def qimage_to_gray_numpy(image: QImage) -> np.ndarray:
    converted = image.convertToFormat(QImage.Format.Format_RGBA8888)
    w, h = converted.width(), converted.height()
    bpl = converted.bytesPerLine()
    buf = np.frombuffer(converted.constBits(), dtype=np.uint8).reshape((h, bpl))
    rgba = buf[:, : w * 4].reshape((h, w, 4))
    return cv2.cvtColor(rgba, cv2.COLOR_RGBA2GRAY)


def _cluster_1d_positions(positions: Sequence[int], tolerance: int = 6) -> list[int]:
    if not positions:
        return []
    ordered = sorted(int(v) for v in positions)
    clusters: list[list[int]] = [[ordered[0]]]
    for val in ordered[1:]:
        if val - clusters[-1][-1] <= tolerance:
            clusters[-1].append(val)
        else:
            clusters.append([val])
    return [round(sum(group) / len(group)) for group in clusters]


def detect_table_grid_lines(image: QImage) -> tuple[list[int], list[int]]:
    """Extract horizontal (y) and vertical (x) grid line coordinates via morphological filtering."""
    if image.isNull() or image.width() < 24 or image.height() < 24:
        return ([], [])
    gray = qimage_to_gray_numpy(image)
    h, w = gray.shape[:2]
    # Invert so dark strokes on light background (or vice versa via adaptive contrast) become white
    mean_val = float(np.mean(gray))
    if mean_val >= 127.0:
        binary = cv2.adaptiveThreshold(
            gray, 255, cv2.ADAPTIVE_THRESH_MEAN_C, cv2.THRESH_BINARY_INV, 15, 8
        )
    else:
        binary = cv2.adaptiveThreshold(
            255 - gray, 255, cv2.ADAPTIVE_THRESH_MEAN_C, cv2.THRESH_BINARY_INV, 15, 8
        )

    h_len = max(20, w // 12)
    v_len = max(16, h // 10)
    h_kernel = cv2.getStructuringElement(cv2.MORPH_RECT, (h_len, 1))
    v_kernel = cv2.getStructuringElement(cv2.MORPH_RECT, (1, v_len))
    h_mask = cv2.morphologyEx(binary, cv2.MORPH_OPEN, h_kernel)
    v_mask = cv2.morphologyEx(binary, cv2.MORPH_OPEN, v_kernel)

    # Require lines to span at least 28% of table width/height
    y_candidates = np.where(np.count_nonzero(h_mask, axis=1) >= max(20, int(w * 0.28)))[0].tolist()
    x_candidates = np.where(np.count_nonzero(v_mask, axis=0) >= max(16, int(h * 0.28)))[0].tolist()

    y_lines = _cluster_1d_positions(y_candidates, tolerance=max(5, h // 80))
    x_lines = _cluster_1d_positions(x_candidates, tolerance=max(5, w // 80))
    if len(y_lines) >= 2 and len(x_lines) >= 2:
        return (x_lines, y_lines)
    return ([], [])


def _extract_cell_tokens_from_ocr(ocr_result: OcrResult) -> list[_TextToken]:
    tokens: list[_TextToken] = []
    for line in ocr_result.lines:
        raw_line = (line.text or "").strip()
        if not raw_line:
            continue
        words = [w for w in line.words if (w.text or "").strip()]
        if len(words) >= 2:
            ordered_words = sorted(words, key=lambda w: w.rect.x)
            avg_h = statistics.median(max(1, w.rect.height) for w in ordered_words)
            gap_threshold = max(10.0, avg_h * 0.9)
            cur_words: list[OcrWord] = [ordered_words[0]]
            for word in ordered_words[1:]:
                prev = cur_words[-1]
                gap = word.rect.x - prev.rect.right
                if gap >= gap_threshold:
                    merged_rect = PixelRect.union(w.rect for w in cur_words)
                    merged_text = _join_word_pieces(cur_words)
                    if merged_text:
                        tokens.append(_TextToken(merged_text, merged_rect))
                    cur_words = [word]
                else:
                    cur_words.append(word)
            merged_rect = PixelRect.union(w.rect for w in cur_words)
            merged_text = _join_word_pieces(cur_words)
            if merged_text:
                tokens.append(_TextToken(merged_text, merged_rect))
            continue

        parts = [p.strip() for p in re.split(r"\t+|\s{2,}", raw_line) if p.strip()]
        if len(parts) >= 2:
            seg_w = max(1, line.rect.width // len(parts))
            for idx, part in enumerate(parts):
                sub_x = line.rect.x + idx * seg_w
                sub_w = seg_w if idx < len(parts) - 1 else max(1, line.rect.right - sub_x)
                tokens.append(
                    _TextToken(part, PixelRect(sub_x, line.rect.y, max(1, sub_w), max(1, line.rect.height)))
                )
        else:
            tokens.append(_TextToken(raw_line, line.rect))
    return tokens


def _join_word_pieces(words: Sequence[OcrWord]) -> str:
    if not words:
        return ""
    pieces: list[str] = []
    for idx, w in enumerate(words):
        txt = w.text.strip()
        if not txt:
            continue
        if idx > 0 and pieces:
            prev_char = pieces[-1][-1]
            next_char = txt[0]
            if prev_char.isascii() and prev_char.isalnum() and next_char.isascii() and next_char.isalnum():
                pieces.append(" ")
        pieces.append(txt)
    return "".join(pieces).strip()


def _trim_empty_border_cells(grid: list[list[str]]) -> list[list[str]]:
    rows = [list(r) for r in grid if any(c.strip() for c in r)]
    if not rows:
        return []
    col_count = max(len(r) for r in rows)
    for r in rows:
        if len(r) < col_count:
            r.extend([""] * (col_count - len(r)))
    non_empty_cols = [
        c for c in range(col_count) if any(rows[r][c].strip() for r in range(len(rows)))
    ]
    if not non_empty_cols:
        return []
    return [[row[c] for c in non_empty_cols] for row in rows]


def _reconstruct_table_with_grid(
    tokens: Sequence[_TextToken],
    x_lines: Sequence[int],
    y_lines: Sequence[int],
    image_w: int,
    image_h: int,
) -> list[list[str]]:
    xs = list(x_lines)
    ys = list(y_lines)
    if tokens:
        min_tx = min(t.rect.x for t in tokens)
        max_tx = max(t.rect.right for t in tokens)
        min_ty = min(t.rect.y for t in tokens)
        max_ty = max(t.rect.bottom for t in tokens)
        if min_tx < xs[0] - 6:
            xs.insert(0, max(0, min_tx - 2))
        if max_tx > xs[-1] + 6:
            xs.append(min(image_w, max_tx + 2))
        if min_ty < ys[0] - 6:
            ys.insert(0, max(0, min_ty - 2))
        if max_ty > ys[-1] + 6:
            ys.append(min(image_h, max_ty + 2))

    num_rows = max(1, len(ys) - 1)
    num_cols = max(1, len(xs) - 1)
    buckets: list[list[list[_TextToken]]] = [
        [[] for _ in range(num_cols)] for _ in range(num_rows)
    ]

    def _find_interval(val: float, bounds: Sequence[int]) -> int:
        for i in range(len(bounds) - 1):
            if bounds[i] <= val <= bounds[i + 1]:
                return i
        if val < bounds[0]:
            return 0
        return len(bounds) - 2

    for tok in tokens:
        r_idx = _find_interval(tok.cy, ys)
        c_idx = _find_interval(tok.cx, xs)
        buckets[r_idx][c_idx].append(tok)

    matrix: list[list[str]] = []
    for r in range(num_rows):
        row_vals: list[str] = []
        for c in range(num_cols):
            cell_toks = sorted(buckets[r][c], key=lambda t: (round(t.cy / 8.0), t.rect.x))
            row_vals.append(" ".join(t.text for t in cell_toks).strip())
        matrix.append(row_vals)
    return _trim_empty_border_cells(matrix)


def _reconstruct_table_from_coordinates(tokens: Sequence[_TextToken]) -> list[list[str]]:
    if not tokens:
        return []
    median_h = statistics.median(max(1, t.rect.height) for t in tokens)
    ordered_by_y = sorted(tokens, key=lambda t: (t.cy, t.rect.x))
    row_groups: list[list[_TextToken]] = [[ordered_by_y[0]]]
    for tok in ordered_by_y[1:]:
        current_cy = sum(item.cy for item in row_groups[-1]) / len(row_groups[-1])
        if abs(tok.cy - current_cy) <= max(6.0, median_h * 0.58):
            row_groups[-1].append(tok)
        else:
            row_groups.append([tok])

    for group in row_groups:
        group.sort(key=lambda t: t.rect.x)

    # Build horizontal column intervals by merging x-spans across rows
    spans: list[list[float]] = []
    for tok in sorted(tokens, key=lambda t: t.rect.x):
        left, right = float(tok.rect.x), float(tok.rect.right)
        placed = False
        for span in spans:
            overlap = min(right, span[1]) - max(left, span[0])
            min_w = max(1.0, min(right - left, span[1] - span[0]))
            if overlap > min_w * 0.22 or abs(((left + right) * 0.5) - ((span[0] + span[1]) * 0.5)) <= median_h * 0.7:
                span[0] = min(span[0], left)
                span[1] = max(span[1], right)
                placed = True
                break
        if not placed:
            spans.append([left, right])

    spans.sort(key=lambda s: s[0])
    num_cols = max(1, len(spans))
    matrix: list[list[str]] = []
    for group in row_groups:
        cells = [""] * num_cols
        for tok in group:
            best_col = min(
                range(num_cols),
                key=lambda idx: (
                    0.0
                    if spans[idx][0] <= tok.cx <= spans[idx][1]
                    else min(abs(tok.cx - spans[idx][0]), abs(tok.cx - spans[idx][1]))
                ),
            )
            cells[best_col] = f"{cells[best_col]} {tok.text}".strip() if cells[best_col] else tok.text
        matrix.append(cells)
    return _trim_empty_border_cells(matrix)


def _recognition_jpeg(image: QImage) -> bytes:
    if max(image.width(), image.height()) > AI_VISION_MAX_SIDE:
        image = image.scaled(
            AI_VISION_MAX_SIDE, AI_VISION_MAX_SIDE,
            Qt.AspectRatioMode.KeepAspectRatio,
            Qt.TransformationMode.SmoothTransformation,
        )
    buffer = QBuffer()
    buffer.open(QIODevice.OpenModeFlag.WriteOnly)
    if not image.save(buffer, "JPEG", AI_VISION_JPEG_QUALITY):
        raise ValueError("无法编码待识别的截图")
    return bytes(buffer.data())


def _call_optional_vision_llm(
    image: QImage,
    settings: Settings | None,
    system_prompt: str,
    user_prompt: str,
    http_open: Callable[[urllib.request.Request, float], bytes] = _default_http_open,
    *,
    on_delta: Callable[[str], None] | None = None,
    cancelled: Callable[[], bool] | None = None,
) -> tuple[str, str] | None:
    """Use the common Chat Completions transport for the selected vision model."""
    _check_cancelled(cancelled)
    if settings is None or settings.translate_provider not in ("local", "ai") or not settings.ai_use_vision:
        return None
    is_local = settings.translate_provider == "local"
    base_url = "http://127.0.0.1:11434/v1" if is_local else settings.ai_api_base_url.strip()
    model = (settings.local_model if is_local else settings.ai_model).strip()
    api_key = "" if is_local else settings.ai_api_key.strip()
    if not base_url or not model:
        return None
    client = AiLlmTranslator(
        base_url=base_url, api_key=api_key, model=model,
        http_open=http_open, network_proxy=settings.network_proxy, timeout=25.0,
    )
    encoded = base64.b64encode(_recognition_jpeg(image)).decode("ascii")
    messages = [
        {"role": "system", "content": system_prompt},
        {"role": "user", "content": [
            {"type": "text", "text": user_prompt},
            {"type": "image_url", "image_url": {
                "url": f"data:image/jpeg;base64,{encoded}", "detail": "low",
            }},
        ]},
    ]
    content = client._chat_completion(messages, on_delta=on_delta, cancelled=cancelled)
    label = f"本地视觉 · {model}" if is_local else f"AI 视觉 · {model}"
    return _THINK_BLOCK.sub("", content).strip(), label

def recognize_table(
    image: QImage,
    settings: Settings | None = None,
    *,
    ocr_fn: Callable[[QImage, str], OcrResult] | None = None,
    http_open: Callable[[urllib.request.Request, float], bytes] = _default_http_open,
    on_delta: Callable[[str], None] | None = None,
    cancelled: Callable[[], bool] | None = None,
) -> TableRecognitionOutcome:
    """Recognize a 2D table from `image` using local grid-line + OCR clustering (with optional local/custom AI)."""
    if image is None or image.isNull() or image.width() < 2 or image.height() < 2:
        raise ValueError("待识别的表格图像无效")
    started = time.perf_counter()

    try:
        ai_resp = _call_optional_vision_llm(
            image,
            settings,
            "You extract tables from images accurately. Output ONLY a valid JSON 2D array of strings.",
            "Extract the table in this image as a JSON 2D array of strings, e.g. [[\"Col1\",\"Col2\"],[\"A\",\"B\"]].",
            http_open=http_open,
            on_delta=on_delta,
            cancelled=cancelled,
        )
        if ai_resp is not None:
            raw_text, label = ai_resp
            cleaned = re.sub(r"^```(?:json)?\s*|\s*```$", "", raw_text.strip(), flags=re.IGNORECASE)
            parsed = json.loads(cleaned)
            if isinstance(parsed, list) and parsed and all(isinstance(r, list) for r in parsed):
                norm_rows = _trim_empty_border_cells([[str(cell) for cell in r] for r in parsed])
                if norm_rows:
                    elapsed = round((time.perf_counter() - started) * 1000.0, 1)
                    return TableRecognitionOutcome(
                        rows=tuple(tuple(r) for r in norm_rows),
                        engine_label=label,
                        used_grid_lines=False,
                        elapsed_ms=elapsed,
                    )
    except _CancelledTranslation:
        raise
    except Exception:
        pass

    _check_cancelled(cancelled)
    if on_delta is not None:
        on_delta("")
    effective_ocr = ocr_fn or default_recognize_text
    source_lang = getattr(settings, "ocr_language", "auto") if settings is not None else "auto"
    if source_lang == "follow":
        source_lang = "auto"
    ocr_result = effective_ocr(image, source_lang)
    tokens = _extract_cell_tokens_from_ocr(ocr_result)
    x_lines, y_lines = detect_table_grid_lines(image)

    used_grid = False
    if len(x_lines) >= 2 and len(y_lines) >= 2:
        matrix = _reconstruct_table_with_grid(tokens, x_lines, y_lines, image.width(), image.height())
        used_grid = True
        if not matrix and tokens:
            matrix = _reconstruct_table_from_coordinates(tokens)
            used_grid = False
    else:
        matrix = _reconstruct_table_from_coordinates(tokens)

    if not matrix:
        raise RuntimeError("未在选区中识别到有效的表格文本")

    engine_name = getattr(ocr_result, "engine_name", "") or "本地 OCR"
    label = f"{engine_name} + 网格线重建" if used_grid else f"{engine_name} + 坐标列聚类"
    elapsed = round((time.perf_counter() - started) * 1000.0, 1)
    return TableRecognitionOutcome(
        rows=tuple(tuple(r) for r in matrix),
        engine_label=label,
        used_grid_lines=used_grid,
        elapsed_ms=elapsed,
    )


def column_index_to_letter(index_zero_based: int) -> str:
    """Convert 0-based column index (`0 -> 'A'`, `25 -> 'Z'`, `26 -> 'AA'`) for OpenXML cell references."""
    if index_zero_based < 0:
        raise ValueError("列索引不能为负数")
    n = index_zero_based + 1
    chars: list[str] = []
    while n > 0:
        n, rem = divmod(n - 1, 26)
        chars.append(chr(ord("A") + rem))
    return "".join(reversed(chars))


def _column_letter_to_index(letters: str) -> int:
    acc = 0
    for ch in letters.upper():
        if "A" <= ch <= "Z":
            acc = acc * 26 + (ord(ch) - ord("A") + 1)
    return max(0, acc - 1)


def format_table_tsv(rows: Sequence[Sequence[str]]) -> str:
    return "\n".join(
        "\t".join((cell or "").replace("\t", " ").replace("\r", "").replace("\n", " ") for cell in row)
        for row in rows
    )


def format_table_csv(rows: Sequence[Sequence[str]]) -> str:
    buf = io.StringIO()
    writer = csv.writer(buf, lineterminator="\r\n")
    for row in rows:
        writer.writerow([cell or "" for cell in row])
    return buf.getvalue()


def format_table_markdown(rows: Sequence[Sequence[str]]) -> str:
    if not rows:
        return ""
    col_count = max(len(r) for r in rows)
    if col_count == 0:
        return ""

    def _esc(val: str) -> str:
        return (val or "").replace("\r", "").replace("\n", "<br>").replace("|", r"\|").strip()

    padded = [[_esc(r[c] if c < len(r) else "") for c in range(col_count)] for r in rows]
    lines = [
        "| " + " | ".join(padded[0]) + " |",
        "| " + " | ".join(["---"] * col_count) + " |",
    ]
    for body_row in padded[1:]:
        lines.append("| " + " | ".join(body_row) + " |")
    return "\n".join(lines)


def format_table_html(rows: Sequence[Sequence[str]]) -> str:
    if not rows:
        return "<table></table>"
    col_count = max(len(r) for r in rows)
    parts = [
        '<table border="1" cellspacing="0" cellpadding="6" '
        'style="border-collapse:collapse;font-family:\'Microsoft YaHei UI\',sans-serif;font-size:13px;">'
    ]
    for r_idx, row in enumerate(rows):
        tag = "th" if r_idx == 0 else "td"
        bg = "background-color:#f3f4f6;font-weight:600;" if r_idx == 0 else ""
        parts.append("<tr>")
        for c_idx in range(col_count):
            val = html.escape(row[c_idx] if c_idx < len(row) else "").replace("\n", "<br>")
            parts.append(f'<{tag} style="border:1px solid #d1d5db;{bg}">{val}</{tag}>')
        parts.append("</tr>")
    parts.append("</table>")
    return "".join(parts)


def _visual_display_width(text: str) -> int:
    width = 0
    for ch in text or "":
        width += 2 if ord(ch) > 127 else 1
    return width


def export_table_to_xlsx(
    rows: Sequence[Sequence[str]],
    output_path: str | Path,
    *,
    sheet_name: str = "识别表格",
) -> Path:
    """Write a standards-compliant ECMA-376 OpenXML `.xlsx` package using Python stdlib only."""
    target = ensure_d_drive_path(output_path)
    norm_rows = [list(r) for r in rows] if rows else [[""]]
    col_count = max((len(r) for r in norm_rows), default=1) or 1
    for r in norm_rows:
        if len(r) < col_count:
            r.extend([""] * (col_count - len(r)))

    shared_strings: list[str] = []
    shared_index: dict[str, int] = {}
    total_str_refs = 0

    def _intern_string(s: str) -> int:
        nonlocal total_str_refs
        total_str_refs += 1
        existing = shared_index.get(s)
        if existing is not None:
            return existing
        idx = len(shared_strings)
        shared_strings.append(s)
        shared_index[s] = idx
        return idx

    col_widths = [10.0] * col_count
    sheet_rows_xml: list[str] = []
    num_re = re.compile(r"^[+-]?(?:\d+\.?\d*|\.\d+)$")

    for r_idx, row in enumerate(norm_rows, start=1):
        style_id = "1" if r_idx == 1 and len(norm_rows) > 1 else "2"
        cell_xmls: list[str] = []
        for c_idx, raw_val in enumerate(row):
            val = "" if raw_val is None else str(raw_val)
            col_widths[c_idx] = min(60.0, max(col_widths[c_idx], _visual_display_width(val) + 4.0))
            coord = f"{column_index_to_letter(c_idx)}{r_idx}"
            stripped = val.strip()
            # Keep leading-zero identifiers (like "0012") as strings so digits aren't lost
            is_clean_number = (
                bool(stripped)
                and bool(num_re.fullmatch(stripped))
                and not (len(stripped.lstrip("+-")) > 1 and stripped.lstrip("+-").startswith("0") and not stripped.lstrip("+-").startswith("0."))
            )
            if is_clean_number:
                cell_xmls.append(f'<c r="{coord}" s="{style_id}"><v>{stripped}</v></c>')
            elif val != "":
                s_idx = _intern_string(val)
                cell_xmls.append(f'<c r="{coord}" s="{style_id}" t="s"><v>{s_idx}</v></c>')
            else:
                cell_xmls.append(f'<c r="{coord}" s="{style_id}"/>')
        sheet_rows_xml.append(f'<row r="{r_idx}">{"".join(cell_xmls)}</row>')

    last_ref = f"{column_index_to_letter(col_count - 1)}{len(norm_rows)}"
    cols_xml = "".join(
        f'<col min="{i + 1}" max="{i + 1}" width="{w:.1f}" customWidth="1"/>'
        for i, w in enumerate(col_widths)
    )
    safe_sheet = html.escape((sheet_name or "Sheet1")[:31], quote=True)

    content_types = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
        '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
        '<Default Extension="xml" ContentType="application/xml"/>'
        '<Override PartName="/xl/workbook.xml" '
        'ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>'
        '<Override PartName="/xl/worksheets/sheet1.xml" '
        'ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>'
        '<Override PartName="/xl/styles.xml" '
        'ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml"/>'
        '<Override PartName="/xl/sharedStrings.xml" '
        'ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sharedStrings+xml"/>'
        "</Types>"
    )
    root_rels = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
        '<Relationship Id="rId1" '
        'Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" '
        'Target="xl/workbook.xml"/>'
        "</Relationships>"
    )
    workbook_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        f'<workbook xmlns="{_OPENXML_MAIN_NS}" '
        'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">'
        f'<sheets><sheet name="{safe_sheet}" sheetId="1" r:id="rId1"/></sheets>'
        "</workbook>"
    )
    workbook_rels = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
        '<Relationship Id="rId1" '
        'Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" '
        'Target="worksheets/sheet1.xml"/>'
        '<Relationship Id="rId2" '
        'Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" '
        'Target="styles.xml"/>'
        '<Relationship Id="rId3" '
        'Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/sharedStrings" '
        'Target="sharedStrings.xml"/>'
        "</Relationships>"
    )
    styles_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        f'<styleSheet xmlns="{_OPENXML_MAIN_NS}">'
        '<fonts count="2">'
        '<font><sz val="11"/><name val="Microsoft YaHei UI"/></font>'
        '<font><b/><sz val="11"/><name val="Microsoft YaHei UI"/></font>'
        "</fonts>"
        '<fills count="3">'
        '<fill><patternFill patternType="none"/></fill>'
        '<fill><patternFill patternType="gray125"/></fill>'
        '<fill><patternFill patternType="solid"><fgColor rgb="FFF3F4F6"/><bgColor indexed="64"/></patternFill></fill>'
        "</fills>"
        '<borders count="2">'
        "<border><left/><right/><top/><bottom/><diagonal/></border>"
        '<border>'
        '<left style="thin"><color rgb="FFD1D5DB"/></left>'
        '<right style="thin"><color rgb="FFD1D5DB"/></right>'
        '<top style="thin"><color rgb="FFD1D5DB"/></top>'
        '<bottom style="thin"><color rgb="FFD1D5DB"/></bottom>'
        "<diagonal/>"
        "</border>"
        "</borders>"
        '<cellStyleXfs count="1"><xf numFmtId="0" fontId="0" fillId="0" borderId="0"/></cellStyleXfs>'
        '<cellXfs count="3">'
        '<xf numFmtId="0" fontId="0" fillId="0" borderId="0" xfId="0"/>'
        '<xf numFmtId="0" fontId="1" fillId="2" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1">'
        '<alignment vertical="center" wrapText="1"/></xf>'
        '<xf numFmtId="0" fontId="0" fillId="0" borderId="1" xfId="0" applyBorder="1" applyAlignment="1">'
        '<alignment vertical="center" wrapText="1"/></xf>'
        "</cellXfs>"
        "</styleSheet>"
    )
    si_items = "".join(
        f'<si><t xml:space="preserve">{html.escape(s)}</t></si>' for s in shared_strings
    )
    shared_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        f'<sst xmlns="{_OPENXML_MAIN_NS}" count="{total_str_refs}" uniqueCount="{len(shared_strings)}">'
        f"{si_items}</sst>"
    )
    sheet_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        f'<worksheet xmlns="{_OPENXML_MAIN_NS}">'
        f'<dimension ref="A1:{last_ref}"/>'
        f"<cols>{cols_xml}</cols>"
        f'<sheetData>{"".join(sheet_rows_xml)}</sheetData>'
        "</worksheet>"
    )

    tmp_path = target.with_suffix(target.suffix + ".tmp")
    with zipfile.ZipFile(tmp_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("[Content_Types].xml", content_types)
        zf.writestr("_rels/.rels", root_rels)
        zf.writestr("xl/workbook.xml", workbook_xml)
        zf.writestr("xl/_rels/workbook.xml.rels", workbook_rels)
        zf.writestr("xl/styles.xml", styles_xml)
        zf.writestr("xl/sharedStrings.xml", shared_xml)
        zf.writestr("xl/worksheets/sheet1.xml", sheet_xml)
    tmp_path.replace(target)
    return target


def read_xlsx_rows(xlsx_path: str | Path) -> list[list[str]]:
    """Read back rows from a standard OpenXML `.xlsx` package for clean-room verification & reload."""
    ns = {"s": _OPENXML_MAIN_NS}
    with zipfile.ZipFile(xlsx_path, "r") as zf:
        shared: list[str] = []
        if "xl/sharedStrings.xml" in zf.namelist():
            sst = ET.fromstring(zf.read("xl/sharedStrings.xml"))
            for si in sst.findall("s:si", ns):
                texts = [t.text or "" for t in si.findall(".//s:t", ns)]
                shared.append("".join(texts))
        sheet = ET.fromstring(zf.read("xl/worksheets/sheet1.xml"))
        parsed_rows: list[dict[int, str]] = []
        max_col = -1
        for row_el in sheet.findall(".//s:sheetData/s:row", ns):
            row_map: dict[int, str] = {}
            for c_el in row_el.findall("s:c", ns):
                ref = c_el.attrib.get("r", "A1")
                letters = "".join(ch for ch in ref if ch.isalpha())
                col_idx = _column_letter_to_index(letters)
                max_col = max(max_col, col_idx)
                c_type = c_el.attrib.get("t", "")
                v_el = c_el.find("s:v", ns)
                if c_type == "s" and v_el is not None and v_el.text is not None:
                    s_idx = int(v_el.text)
                    row_map[col_idx] = shared[s_idx] if 0 <= s_idx < len(shared) else ""
                elif c_type == "inlineStr":
                    t_el = c_el.find(".//s:t", ns)
                    row_map[col_idx] = (t_el.text or "") if t_el is not None else ""
                elif v_el is not None and v_el.text is not None:
                    row_map[col_idx] = v_el.text
                else:
                    row_map[col_idx] = ""
            parsed_rows.append(row_map)
        if max_col < 0:
            return []
        return [[rm.get(c, "") for c in range(max_col + 1)] for rm in parsed_rows]


def blocks_to_markdown(blocks: Sequence[DocumentBlock]) -> str:
    out: list[str] = []
    list_counter = 0
    for blk in blocks:
        if blk.kind != "list_item" or not blk.ordered:
            list_counter = 0
        if blk.kind == "heading":
            lvl = max(1, min(6, int(blk.level)))
            out.append(f"{'#' * lvl} {blk.text.strip()}")
        elif blk.kind == "list_item":
            if blk.ordered:
                list_counter += 1
                out.append(f"{list_counter}. {blk.text.strip()}")
            else:
                out.append(f"- {blk.text.strip()}")
        elif blk.kind == "table" and blk.rows:
            out.append(format_table_markdown(blk.rows))
        elif blk.text.strip():
            out.append(blk.text.strip())
    return "\n\n".join(out)


def parse_markdown_to_blocks(markdown_text: str) -> tuple[DocumentBlock, ...]:
    """Parse Markdown text (including headings, lists, and GFM tables) into structured `DocumentBlock`s."""
    lines = (markdown_text or "").splitlines()
    blocks: list[DocumentBlock] = []
    para_buf: list[str] = []
    i = 0

    def _flush_para() -> None:
        if para_buf:
            joined = " ".join(s.strip() for s in para_buf if s.strip())
            if joined:
                blocks.append(DocumentBlock(kind="paragraph", text=joined))
            para_buf.clear()

    while i < len(lines):
        raw = lines[i]
        stripped = raw.strip()
        if not stripped:
            _flush_para()
            i += 1
            continue

        # Heading
        m_head = re.match(r"^(#{1,6})\s+(.+)$", stripped)
        if m_head:
            _flush_para()
            blocks.append(
                DocumentBlock(kind="heading", text=m_head.group(2).strip(), level=len(m_head.group(1)))
            )
            i += 1
            continue

        # GFM Table
        if stripped.startswith("|") and stripped.endswith("|") and i + 1 < len(lines):
            sep_line = lines[i + 1].strip()
            if sep_line.startswith("|") and re.fullmatch(r"[\|\s:\-]+", sep_line) and "-" in sep_line:
                _flush_para()
                tbl_rows: list[tuple[str, ...]] = []

                def _split_md_row(row_str: str) -> tuple[str, ...]:
                    inner = row_str.strip()[1:-1]
                    cells = re.split(r"(?<!\\)\|", inner)
                    return tuple(c.replace(r"\|", "|").replace("<br>", "\n").strip() for c in cells)

                tbl_rows.append(_split_md_row(stripped))
                i += 2
                while i < len(lines) and lines[i].strip().startswith("|") and lines[i].strip().endswith("|"):
                    tbl_rows.append(_split_md_row(lines[i].strip()))
                    i += 1
                blocks.append(DocumentBlock(kind="table", rows=tuple(tbl_rows)))
                continue

        # List item
        m_list = _LIST_BULLET_RE.match(stripped)
        if m_list:
            _flush_para()
            blocks.append(
                DocumentBlock(
                    kind="list_item",
                    text=m_list.group(2).strip(),
                    ordered=bool(m_list.group(1)),
                )
            )
            i += 1
            continue

        para_buf.append(stripped)
        i += 1

    _flush_para()
    return tuple(blocks)


def _join_paragraph_text(prev: str, cur: str) -> str:
    if not prev:
        return cur
    if not cur:
        return prev
    if prev[-1].isascii() and prev[-1].isalnum() and cur[0].isascii() and cur[0].isalnum():
        return f"{prev} {cur}"
    if prev.endswith("-") and len(prev) >= 2 and prev[-2].isalpha() and cur[0].islower():
        return prev[:-1] + cur
    return prev + cur


def recognize_document(
    image: QImage,
    settings: Settings | None = None,
    *,
    ocr_fn: Callable[[QImage, str], OcrResult] | None = None,
    http_open: Callable[[urllib.request.Request, float], bytes] = _default_http_open,
    on_delta: Callable[[str], None] | None = None,
    cancelled: Callable[[], bool] | None = None,
) -> DocumentRecognitionOutcome:
    """Recover structured document blocks & Markdown (headings, paragraphs, lists) from `image`."""
    if image is None or image.isNull() or image.width() < 2 or image.height() < 2:
        raise ValueError("待识别的文档图像无效")
    started = time.perf_counter()

    try:
        ai_resp = _call_optional_vision_llm(
            image,
            settings,
            "You convert document images into clean, well-structured Markdown preserving headings, lists, and tables.",
            "Convert this document image into clean Markdown without outer code fences.",
            http_open=http_open,
            on_delta=on_delta,
            cancelled=cancelled,
        )
        if ai_resp is not None:
            md_raw, label = ai_resp
            md_clean = re.sub(r"^```(?:markdown|md)?\s*|\s*```$", "", md_raw.strip(), flags=re.IGNORECASE)
            parsed_blocks = parse_markdown_to_blocks(md_clean)
            if parsed_blocks:
                elapsed = round((time.perf_counter() - started) * 1000.0, 1)
                return DocumentRecognitionOutcome(
                    blocks=parsed_blocks,
                    markdown=md_clean,
                    engine_label=label,
                    elapsed_ms=elapsed,
                )
    except _CancelledTranslation:
        raise
    except Exception:
        pass

    _check_cancelled(cancelled)
    if on_delta is not None:
        on_delta("")
    effective_ocr = ocr_fn or default_recognize_text
    source_lang = getattr(settings, "ocr_language", "auto") if settings is not None else "auto"
    if source_lang == "follow":
        source_lang = "auto"
    ocr_result = effective_ocr(image, source_lang)
    valid_lines = sorted(
        [ln for ln in ocr_result.lines if (ln.text or "").strip()],
        key=lambda ln: (ln.rect.y, ln.rect.x),
    )
    if not valid_lines:
        raise RuntimeError("未在选区中识别到有效的文档文字")

    heights = [max(1, ln.rect.height) for ln in valid_lines]
    median_h = float(statistics.median(heights))
    left_margin = float(min(ln.rect.x for ln in valid_lines))
    right_margin = float(max(ln.rect.right for ln in valid_lines))
    doc_span = max(1.0, right_margin - left_margin)

    blocks: list[DocumentBlock] = []
    cur_para_text = ""
    prev_line: OcrLine | None = None

    def _flush_paragraph() -> None:
        nonlocal cur_para_text
        if cur_para_text.strip():
            blocks.append(DocumentBlock(kind="paragraph", text=cur_para_text.strip()))
        cur_para_text = ""

    for idx, line in enumerate(valid_lines):
        txt = line.text.strip()
        h = float(max(1, line.rect.height))
        v_gap = float(line.rect.y - prev_line.rect.bottom) if prev_line is not None else 0.0

        # 1) Large-font heading detection takes precedence over body-sized numbered lists
        is_short_line = line.rect.width < doc_span * 0.78 or len(txt) <= 36
        if len(valid_lines) >= 2 and h >= median_h * 1.52 and is_short_line:
            _flush_paragraph()
            blocks.append(DocumentBlock(kind="heading", text=txt, level=1))
            prev_line = line
            continue
        if len(valid_lines) >= 2 and h >= median_h * 1.24 and is_short_line:
            _flush_paragraph()
            blocks.append(DocumentBlock(kind="heading", text=txt, level=2))
            prev_line = line
            continue

        # 2) Body-sized list item detection
        m_list = _LIST_BULLET_RE.match(txt)
        if m_list:
            _flush_paragraph()
            blocks.append(
                DocumentBlock(
                    kind="list_item",
                    text=m_list.group(2).strip(),
                    ordered=bool(m_list.group(1)),
                )
            )
            prev_line = line
            continue

        if (
            _HEADING_NUMBER_RE.match(txt)
            and len(txt) <= 32
            and txt[-1] not in "。！？；,，"
            and (idx == 0 or v_gap >= median_h * 0.35)
        ):
            _flush_paragraph()
            blocks.append(DocumentBlock(kind="heading", text=txt, level=2))
            prev_line = line
            continue

        # 3) Natural paragraph continuation vs break
        if not cur_para_text:
            cur_para_text = txt
        else:
            assert prev_line is not None
            prev_ended_sentence = prev_line.text.strip()[-1] in _SENTENCE_END_CHARS
            prev_filled_right = prev_line.rect.right >= (right_margin - median_h * 2.4)
            cur_has_first_line_indent = (line.rect.x - left_margin) >= median_h * 1.45
            large_vertical_gap = v_gap >= median_h * 1.05

            if large_vertical_gap or cur_has_first_line_indent or (prev_ended_sentence and not prev_filled_right):
                _flush_paragraph()
                cur_para_text = txt
            else:
                cur_para_text = _join_paragraph_text(cur_para_text, txt)
        prev_line = line

    _flush_paragraph()
    markdown_out = blocks_to_markdown(blocks)
    engine_name = getattr(ocr_result, "engine_name", "") or "本地 OCR"
    elapsed = round((time.perf_counter() - started) * 1000.0, 1)
    return DocumentRecognitionOutcome(
        blocks=tuple(blocks),
        markdown=markdown_out,
        engine_label=f"{engine_name} + 版面恢复",
        elapsed_ms=elapsed,
    )


def _word_runs_xml(text: str, *, bold: bool = False, size_half_pts: int = 22) -> str:
    """Render inline Markdown (`**bold**`, `*italic*`, ``code``) into WordprocessingML `<w:r>` runs."""
    tokens = re.split(r"(\*\*[^*]+\*\*|`[^`]+`|\*[^*]+\*)", text or "")
    runs: list[str] = []
    for tok in tokens:
        if not tok:
            continue
        r_bold = bold
        r_italic = False
        r_font = "Microsoft YaHei UI"
        body = tok
        if tok.startswith("**") and tok.endswith("**") and len(tok) > 4:
            r_bold = True
            body = tok[2:-2]
        elif tok.startswith("`") and tok.endswith("`") and len(tok) > 2:
            r_font = "Consolas"
            body = tok[1:-1]
        elif tok.startswith("*") and tok.endswith("*") and len(tok) > 2:
            r_italic = True
            body = tok[1:-1]

        rpr = [
            f'<w:rFonts w:ascii="{r_font}" w:hAnsi="{r_font}" w:eastAsia="Microsoft YaHei UI"/>',
            f'<w:sz w:val="{size_half_pts}"/><w:szCs w:val="{size_half_pts}"/>',
        ]
        if r_bold:
            rpr.append("<w:b/>")
        if r_italic:
            rpr.append("<w:i/>")

        lines = body.split("\n")
        inner_parts: list[str] = []
        for idx, seg in enumerate(lines):
            if idx > 0:
                inner_parts.append("<w:br/>")
            inner_parts.append(f'<w:t xml:space="preserve">{html.escape(seg)}</w:t>')
        runs.append(f'<w:r><w:rPr>{"".join(rpr)}</w:rPr>{"".join(inner_parts)}</w:r>')
    if not runs:
        runs.append('<w:r><w:t xml:space="preserve"></w:t></w:r>')
    return "".join(runs)


def export_document_to_docx(
    markdown_or_blocks: str | Sequence[DocumentBlock],
    output_path: str | Path,
) -> Path:
    """Write a standards-compliant ECMA-376 WordprocessingML `.docx` document using Python stdlib only."""
    target = ensure_d_drive_path(output_path)
    blocks = (
        parse_markdown_to_blocks(markdown_or_blocks)
        if isinstance(markdown_or_blocks, str)
        else tuple(markdown_or_blocks)
    )

    body_elements: list[str] = []
    list_seq = 0
    for blk in blocks:
        if blk.kind != "list_item" or not blk.ordered:
            list_seq = 0
        if blk.kind == "heading":
            lvl = max(1, min(3, int(blk.level)))
            sz = {1: 36, 2: 28, 3: 24}[lvl]
            body_elements.append(
                f'<w:p><w:pPr><w:pStyle w:val="Heading{lvl}"/>'
                '<w:spacing w:before="200" w:after="100"/></w:pPr>'
                f"{_word_runs_xml(blk.text, bold=True, size_half_pts=sz)}</w:p>"
            )
        elif blk.kind == "list_item":
            if blk.ordered:
                list_seq += 1
                prefix = f"{list_seq}. "
            else:
                prefix = "• "
            body_elements.append(
                '<w:p><w:pPr><w:ind w:left="420" w:hanging="240"/>'
                '<w:spacing w:after="80"/></w:pPr>'
                f"{_word_runs_xml(prefix + blk.text, size_half_pts=22)}</w:p>"
            )
        elif blk.kind == "table" and blk.rows:
            col_count = max(len(r) for r in blk.rows)
            tr_list: list[str] = []
            for r_idx, row in enumerate(blk.rows):
                tc_list: list[str] = []
                for c_idx in range(col_count):
                    cell_txt = row[c_idx] if c_idx < len(row) else ""
                    shd = '<w:shd w:val="clear" w:color="auto" w:fill="F3F4F6"/>' if r_idx == 0 else ""
                    tc_list.append(
                        f"<w:tc><w:tcPr>{shd}</w:tcPr>"
                        f"<w:p>{_word_runs_xml(cell_txt, bold=(r_idx == 0), size_half_pts=20)}</w:p></w:tc>"
                    )
                tr_list.append(f'<w:tr>{"".join(tc_list)}</w:tr>')
            tbl_xml = (
                "<w:tbl><w:tblPr>"
                '<w:tblW w:w="5000" w:type="pct"/>'
                "<w:tblBorders>"
                '<w:top w:val="single" w:sz="4" w:space="0" w:color="D1D5DB"/>'
                '<w:left w:val="single" w:sz="4" w:space="0" w:color="D1D5DB"/>'
                '<w:bottom w:val="single" w:sz="4" w:space="0" w:color="D1D5DB"/>'
                '<w:right w:val="single" w:sz="4" w:space="0" w:color="D1D5DB"/>'
                '<w:insideH w:val="single" w:sz="4" w:space="0" w:color="D1D5DB"/>'
                '<w:insideV w:val="single" w:sz="4" w:space="0" w:color="D1D5DB"/>'
                "</w:tblBorders></w:tblPr>"
                f'{"".join(tr_list)}</w:tbl>'
            )
            body_elements.append(tbl_xml)
        else:
            body_elements.append(
                '<w:p><w:pPr><w:spacing w:after="140" w:line="300" w:lineRule="auto"/></w:pPr>'
                f"{_word_runs_xml(blk.text, size_half_pts=22)}</w:p>"
            )

    if not body_elements:
        body_elements.append("<w:p/>")

    content_types = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
        '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
        '<Default Extension="xml" ContentType="application/xml"/>'
        '<Override PartName="/word/document.xml" '
        'ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/>'
        '<Override PartName="/word/styles.xml" '
        'ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.styles+xml"/>'
        "</Types>"
    )
    root_rels = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
        '<Relationship Id="rId1" '
        'Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" '
        'Target="word/document.xml"/>'
        "</Relationships>"
    )
    doc_rels = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
        '<Relationship Id="rId1" '
        'Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" '
        'Target="styles.xml"/>'
        "</Relationships>"
    )
    styles_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        f'<w:styles xmlns:w="{_OPENXML_WORD_NS}">'
        '<w:style w:type="paragraph" w:default="1" w:styleId="Normal">'
        '<w:name w:val="Normal"/></w:style>'
        '<w:style w:type="paragraph" w:styleId="Heading1"><w:name w:val="heading 1"/><w:rPr><w:b/><w:sz w:val="36"/></w:rPr></w:style>'
        '<w:style w:type="paragraph" w:styleId="Heading2"><w:name w:val="heading 2"/><w:rPr><w:b/><w:sz w:val="28"/></w:rPr></w:style>'
        '<w:style w:type="paragraph" w:styleId="Heading3"><w:name w:val="heading 3"/><w:rPr><w:b/><w:sz w:val="24"/></w:rPr></w:style>'
        "</w:styles>"
    )
    sect_pr = (
        "<w:sectPr>"
        '<w:pgSz w:w="11906" w:h="16838"/>'
        '<w:pgMar w:top="1440" w:right="1440" w:bottom="1440" w:left="1440" w:header="720" w:footer="720" w:gutter="0"/>'
        "</w:sectPr>"
    )
    document_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        f'<w:document xmlns:w="{_OPENXML_WORD_NS}">'
        f'<w:body>{"".join(body_elements)}{sect_pr}</w:body>'
        "</w:document>"
    )

    tmp_path = target.with_suffix(target.suffix + ".tmp")
    with zipfile.ZipFile(tmp_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("[Content_Types].xml", content_types)
        zf.writestr("_rels/.rels", root_rels)
        zf.writestr("word/_rels/document.xml.rels", doc_rels)
        zf.writestr("word/styles.xml", styles_xml)
        zf.writestr("word/document.xml", document_xml)
    tmp_path.replace(target)
    return target


def read_docx_structure(docx_path: str | Path) -> dict[str, object]:
    """Read back paragraphs, styles and tables from `.docx` for clean-room verification."""
    ns = {"w": _OPENXML_WORD_NS}
    with zipfile.ZipFile(docx_path, "r") as zf:
        doc = ET.fromstring(zf.read("word/document.xml"))
    body = doc.find("w:body", ns)
    paragraphs: list[tuple[str, str]] = []
    tables: list[list[list[str]]] = []
    if body is not None:
        for child in list(body):
            tag_local = child.tag.rsplit("}", 1)[-1]
            if tag_local == "p":
                pstyle = child.find("./w:pPr/w:pStyle", ns)
                style_val = pstyle.attrib.get(f"{{{_OPENXML_WORD_NS}}}val", "Normal") if pstyle is not None else "Normal"
                txt = "".join(t.text or "" for t in child.findall(".//w:t", ns))
                paragraphs.append((style_val, txt))
            elif tag_local == "tbl":
                rows_out: list[list[str]] = []
                for tr in child.findall("w:tr", ns):
                    row_cells = [
                        "".join(t.text or "" for t in tc.findall(".//w:t", ns))
                        for tc in tr.findall("w:tc", ns)
                    ]
                    rows_out.append(row_cells)
                tables.append(rows_out)
    return {"paragraphs": paragraphs, "tables": tables}


def export_document_to_markdown(markdown_text: str, output_path: str | Path) -> Path:
    target = ensure_d_drive_path(output_path)
    target.write_text(markdown_text or "", encoding="utf-8")
    return target


def _escape_latex_prose(text: str) -> str:
    replacements = (
        ("\\", r"\textbackslash{}"),
        ("&", r"\&"),
        ("%", r"\%"),
        ("$", r"\$"),
        ("#", r"\#"),
        ("_", r"\_"),
        ("{", r"\{"),
        ("}", r"\}"),
        ("~", r"\textasciitilde{}"),
        ("^", r"\textasciicircum{}"),
    )
    out = text or ""
    for src, dst in replacements:
        out = out.replace(src, dst)
    return out


def export_document_to_latex(
    markdown_or_blocks: str | Sequence[DocumentBlock],
    output_path: str | Path,
) -> Path:
    target = ensure_d_drive_path(output_path)
    blocks = (
        parse_markdown_to_blocks(markdown_or_blocks)
        if isinstance(markdown_or_blocks, str)
        else tuple(markdown_or_blocks)
    )
    lines = [
        r"\documentclass[UTF8]{ctexart}",
        r"\usepackage{amsmath,amssymb,booktabs,geometry}",
        r"\geometry{a4paper,margin=2.5cm}",
        r"\begin{document}",
        "",
    ]
    in_list: str | None = None

    def _close_list() -> None:
        nonlocal in_list
        if in_list is not None:
            lines.append(rf"\end{{{in_list}}}")
            lines.append("")
            in_list = None

    for blk in blocks:
        if blk.kind == "list_item":
            env = "enumerate" if blk.ordered else "itemize"
            if in_list != env:
                _close_list()
                lines.append(rf"\begin{{{env}}}")
                in_list = env
            lines.append(rf"  \item {_escape_latex_prose(blk.text)}")
            continue
        _close_list()
        if blk.kind == "heading":
            cmd = {1: "section", 2: "subsection"}.get(blk.level, "subsubsection")
            lines.append(rf"\{cmd}{{{_escape_latex_prose(blk.text)}}}")
            lines.append("")
        elif blk.kind == "table" and blk.rows:
            cols = max(len(r) for r in blk.rows)
            spec = "|" + "|".join(["l"] * cols) + "|"
            lines.append(rf"\begin{{tabular}}{{{spec}}}")
            lines.append(r"\hline")
            for r in blk.rows:
                padded = [_escape_latex_prose(r[c] if c < len(r) else "") for c in range(cols)]
                lines.append(" & ".join(padded) + r" \\ \hline")
            lines.append(r"\end{tabular}")
            lines.append("")
        elif blk.text.strip():
            lines.append(_escape_latex_prose(blk.text))
            lines.append("")

    _close_list()
    lines.append(r"\end{document}")
    target.write_text("\n".join(lines), encoding="utf-8")
    return target


def export_document_to_pdf(markdown_text: str, output_path: str | Path) -> Path:
    target = ensure_d_drive_path(output_path)
    writer = QPdfWriter(str(target))
    writer.setPageSize(QPageSize(QPageSize.PageSizeId.A4))
    writer.setPageMargins(QMarginsF(18, 18, 18, 18), QPageLayout.Unit.Millimeter)
    doc = QTextDocument()
    doc.setMarkdown(markdown_text or "")
    doc.print_(writer)
    return target


def strip_latex_delimiters(latex: str) -> str:
    expr = (latex or "").strip()
    for left, right in (("$$", "$$"), (r"\[", r"\]"), (r"\(", r"\)"), ("$", "$")):
        if expr.startswith(left) and expr.endswith(right) and len(expr) > len(left) + len(right):
            return expr[len(left) : -len(right)].strip()
    return expr


def _normalize_text_to_latex(raw: str) -> str:
    expr = strip_latex_delimiters(raw)
    # Superscript / subscript unicode characters -> ^{...} / _{...}
    sup_map = {
        "⁰": "0", "¹": "1", "²": "2", "³": "3", "⁴": "4",
        "⁵": "5", "⁶": "6", "⁷": "7", "⁸": "8", "⁹": "9",
        "⁺": "+", "⁻": "-", "⁼": "=", "ⁿ": "n", "ⁱ": "i",
    }
    sub_map = {
        "₀": "0", "₁": "1", "₂": "2", "₃": "3", "₄": "4",
        "₅": "5", "₆": "6", "₇": "7", "₈": "8", "₉": "9",
        "₊": "+", "₋": "-", "₌": "=", "ᵢ": "i", "ⱼ": "j", "ₖ": "k", "ₙ": "n", "ₘ": "m",
    }
    out_chars: list[str] = []
    idx = 0
    while idx < len(expr):
        ch = expr[idx]
        if ch in sup_map:
            buf: list[str] = []
            while idx < len(expr) and expr[idx] in sup_map:
                buf.append(sup_map[expr[idx]])
                idx += 1
            s = "".join(buf)
            out_chars.append(f"^{s}" if len(s) == 1 else f"^{{{s}}}")
            continue
        if ch in sub_map:
            buf = []
            while idx < len(expr) and expr[idx] in sub_map:
                buf.append(sub_map[expr[idx]])
                idx += 1
            s = "".join(buf)
            out_chars.append(f"_{s}" if len(s) == 1 else f"_{{{s}}}")
            continue
        if ch == "√":
            idx += 1
            if idx < len(expr) and expr[idx] == "(":
                depth = 0
                start = idx + 1
                while idx < len(expr):
                    if expr[idx] == "(":
                        depth += 1
                    elif expr[idx] == ")":
                        depth -= 1
                        if depth == 0:
                            break
                    idx += 1
                inner = expr[start:idx]
                idx += 1
                out_chars.append(rf"\sqrt{{{inner}}}")
            else:
                start = idx
                while idx < len(expr) and (expr[idx].isalnum() or expr[idx] in "."):
                    idx += 1
                inner = expr[start:idx] or "x"
                out_chars.append(rf"\sqrt{{{inner}}}")
            continue
        out_chars.append(ch)
        idx += 1

    normalized = "".join(out_chars)
    for uni, cmd in _UNICODE_TO_LATEX:
        normalized = normalized.replace(uni, cmd)
    normalized = re.sub(r"\s+", " ", normalized).strip()
    return normalized


def _detect_horizontal_fraction_bar(image: QImage, words: Sequence[_TextToken]) -> tuple[int, int, int] | None:
    """Detect a horizontal fraction line separating numerator tokens above and denominator tokens below."""
    if len(words) < 2 or image.width() < 20 or image.height() < 20:
        return None
    gray = qimage_to_gray_numpy(image)
    h, w = gray.shape[:2]
    binary = cv2.adaptiveThreshold(
        gray if float(np.mean(gray)) >= 127.0 else (255 - gray),
        255,
        cv2.ADAPTIVE_THRESH_MEAN_C,
        cv2.THRESH_BINARY_INV,
        15,
        8,
    )
    min_len = max(14, int(w * 0.22))
    kernel = cv2.getStructuringElement(cv2.MORPH_RECT, (min_len, 1))
    horiz = cv2.morphologyEx(binary, cv2.MORPH_OPEN, kernel)
    contours, _ = cv2.findContours(horiz, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_SIMPLE)
    best: tuple[int, int, int] | None = None
    best_w = 0
    for cnt in contours:
        x, y, cw, ch = cv2.boundingRect(cnt)
        if cw < min_len or ch > max(8, h // 8):
            continue
        bar_y = y + ch // 2
        above = [t for t in words if t.cy < bar_y - 2 and not (t.rect.right < x - 4 or t.rect.x > x + cw + 4)]
        below = [t for t in words if t.cy > bar_y + 2 and not (t.rect.right < x - 4 or t.rect.x > x + cw + 4)]
        if above and below and cw > best_w:
            best_w = cw
            best = (x, x + cw, bar_y)
    return best


def _assemble_tokens_with_scripts(tokens: Sequence[_TextToken]) -> str:
    if not tokens:
        return ""
    ordered = sorted(tokens, key=lambda t: t.rect.x)
    base_h = float(max(t.rect.height for t in ordered))
    parts: list[str] = []
    i = 0
    while i < len(ordered):
        cur = ordered[i]
        cur_tex = _normalize_text_to_latex(cur.text)
        # Check if immediate next small token is superscript / subscript attached to `cur`
        if (
            i + 1 < len(ordered)
            and ordered[i + 1].rect.height <= base_h * 0.72
            and (ordered[i + 1].rect.x - cur.rect.right) <= base_h * 0.55
        ):
            nxt = ordered[i + 1]
            nxt_tex = _normalize_text_to_latex(nxt.text)
            if nxt.cy < cur.cy - cur.rect.height * 0.16:
                script = f"^{nxt_tex}" if len(nxt_tex) == 1 else f"^{{{nxt_tex}}}"
                parts.append(f"{cur_tex}{script}")
                i += 2
                continue
            if nxt.cy > cur.cy + cur.rect.height * 0.16:
                script = f"_{nxt_tex}" if len(nxt_tex) == 1 else f"_{{{nxt_tex}}}"
                parts.append(f"{cur_tex}{script}")
                i += 2
                continue
        parts.append(cur_tex)
        i += 1
    return " ".join(p for p in parts if p).strip()


def recognize_formula(
    image: QImage,
    settings: Settings | None = None,
    *,
    ocr_fn: Callable[[QImage, str], OcrResult] | None = None,
    http_open: Callable[[urllib.request.Request, float], bytes] = _default_http_open,
    on_delta: Callable[[str], None] | None = None,
    cancelled: Callable[[], bool] | None = None,
) -> FormulaRecognitionOutcome:
    """Recognize mathematical formula into standard LaTeX + MathML using local or optional AI backends."""
    if image is None or image.isNull() or image.width() < 2 or image.height() < 2:
        raise ValueError("待识别的公式图像无效")
    started = time.perf_counter()

    # 1) Optional user-configured local Ollama / custom AI vision model
    try:
        ai_resp = _call_optional_vision_llm(
            image,
            settings,
            "You convert mathematical formula images into pure LaTeX code without outer $ delimiters or explanations.",
            "Output ONLY the LaTeX expression for the formula in this image.",
            http_open=http_open,
            on_delta=on_delta,
            cancelled=cancelled,
        )
        if ai_resp is not None:
            raw_tex, label = ai_resp
            cleaned = re.sub(r"^```(?:latex|tex)?\s*|\s*```$", "", raw_tex.strip(), flags=re.IGNORECASE)
            cleaned = strip_latex_delimiters(cleaned)
            if cleaned:
                elapsed = round((time.perf_counter() - started) * 1000.0, 1)
                return FormulaRecognitionOutcome(
                    latex=cleaned,
                    mathml=latex_to_mathml(cleaned),
                    engine_label=label,
                    elapsed_ms=elapsed,
                )
    except _CancelledTranslation:
        raise
    except Exception:
        pass

    _check_cancelled(cancelled)
    if on_delta is not None:
        on_delta("")
    # 2) Optional installed local `rapid_latex_ocr` model if user installed it in environment
    if ocr_fn is None:
        try:
            from rapid_latex_ocr import LatexOCR  # type: ignore

            engine = LatexOCR()
            res, _elapse = engine(encode_qimage_png_bytes(image))
            cleaned = strip_latex_delimiters(str(res))
            if cleaned:
                elapsed = round((time.perf_counter() - started) * 1000.0, 1)
                return FormulaRecognitionOutcome(
                    latex=cleaned,
                    mathml=latex_to_mathml(cleaned),
                    engine_label="本地 RapidLaTeXOCR",
                    elapsed_ms=elapsed,
                )
        except Exception:
            pass

    # 3) Built-in zero-dependency local OCR + geometric fraction/script structuralizer
    _check_cancelled(cancelled)
    effective_ocr = ocr_fn or default_recognize_text
    ocr_result = effective_ocr(image, "auto")
    word_tokens: list[_TextToken] = []
    for ln in ocr_result.lines:
        valid_words = [w for w in ln.words if (w.text or "").strip()]
        if valid_words:
            for w in valid_words:
                word_tokens.append(_TextToken(w.text.strip(), w.rect))
        elif (ln.text or "").strip():
            word_tokens.append(_TextToken(ln.text.strip(), ln.rect))

    if not word_tokens:
        raise RuntimeError("未在选区中识别到有效的公式符号")

    bar = _detect_horizontal_fraction_bar(image, word_tokens)
    if bar is not None:
        bx1, bx2, by = bar
        left_toks = [t for t in word_tokens if t.rect.right < bx1 - 3]
        num_toks = [t for t in word_tokens if t.cy < by - 2 and bx1 - 4 <= t.cx <= bx2 + 4]
        den_toks = [t for t in word_tokens if t.cy > by + 2 and bx1 - 4 <= t.cx <= bx2 + 4]
        right_toks = [t for t in word_tokens if t.rect.x > bx2 + 3]
        frac_str = rf"\frac{{{_assemble_tokens_with_scripts(num_toks)}}}{{{_assemble_tokens_with_scripts(den_toks)}}}"
        segments = [
            _assemble_tokens_with_scripts(left_toks),
            frac_str,
            _assemble_tokens_with_scripts(right_toks),
        ]
        latex_out = " ".join(s for s in segments if s).strip()
    elif len(ocr_result.lines) == 1:
        latex_out = _assemble_tokens_with_scripts(word_tokens)
    else:
        line_exprs: list[str] = []
        for ln in sorted(ocr_result.lines, key=lambda item: item.rect.y):
            ln_toks = [_TextToken(w.text.strip(), w.rect) for w in ln.words if (w.text or "").strip()]
            if not ln_toks and (ln.text or "").strip():
                ln_toks = [_TextToken(ln.text.strip(), ln.rect)]
            expr = _assemble_tokens_with_scripts(ln_toks)
            if expr:
                line_exprs.append(expr)
        if len(line_exprs) > 1:
            joined = " \\\\ ".join(line_exprs)
            latex_out = rf"\begin{{aligned}} {joined} \end{{aligned}}"
        else:
            latex_out = line_exprs[0] if line_exprs else ""

    if not latex_out:
        raise RuntimeError("未在选区中识别到有效的公式表达式")

    elapsed = round((time.perf_counter() - started) * 1000.0, 1)
    return FormulaRecognitionOutcome(
        latex=latex_out,
        mathml=latex_to_mathml(latex_out),
        engine_label="本地结构化公式识别",
        elapsed_ms=elapsed,
    )


class _LatexMathMLParser:
    """Clean-room recursive-descent converter from LaTeX math to Presentation MathML (`0x1400ebd40`)."""

    def __init__(self, text: str) -> None:
        self.s = strip_latex_delimiters(text)
        self.pos = 0
        self.n = len(self.s)

    def _skip_ws(self) -> None:
        while self.pos < self.n and self.s[self.pos].isspace():
            self.pos += 1

    def parse_sequence(self, stop_chars: str = "") -> list[str]:
        nodes: list[str] = []
        while self.pos < self.n:
            self._skip_ws()
            if self.pos >= self.n or (stop_chars and self.s[self.pos] in stop_chars):
                break
            atom = self.parse_scripted_atom()
            if atom:
                nodes.append(atom)
        return nodes

    def _wrap_mrow(self, items: list[str]) -> str:
        if not items:
            return "<mrow/>"
        if len(items) == 1:
            return items[0]
        return f'<mrow>{"".join(items)}</mrow>'

    def parse_group_or_atom(self) -> str:
        self._skip_ws()
        if self.pos >= self.n:
            return "<mrow/>"
        if self.s[self.pos] == "{":
            self.pos += 1
            inner = self.parse_sequence(stop_chars="}")
            if self.pos < self.n and self.s[self.pos] == "}":
                self.pos += 1
            return self._wrap_mrow(inner)
        return self.parse_base_atom()

    def parse_scripted_atom(self) -> str:
        base = self.parse_group_or_atom()
        sub: str | None = None
        sup: str | None = None
        while True:
            self._skip_ws()
            if self.pos < self.n and self.s[self.pos] == "_" and sub is None:
                self.pos += 1
                sub = self.parse_group_or_atom()
            elif self.pos < self.n and self.s[self.pos] == "^" and sup is None:
                self.pos += 1
                sup = self.parse_group_or_atom()
            else:
                break
        if sub is not None and sup is not None:
            return f"<msubsup>{base}{sub}{sup}</msubsup>"
        if sub is not None:
            return f"<msub>{base}{sub}</msub>"
        if sup is not None:
            return f"<msup>{base}{sup}</msup>"
        return base

    def parse_base_atom(self) -> str:
        self._skip_ws()
        if self.pos >= self.n:
            return ""
        ch = self.s[self.pos]
        if ch == "\\":
            self.pos += 1
            if self.pos >= self.n:
                return ""
            if not self.s[self.pos].isalpha():
                esc = self.s[self.pos]
                self.pos += 1
                if esc in "{}%$&#_":
                    return f"<mo>{html.escape(esc)}</mo>"
                return ""
            start = self.pos
            while self.pos < self.n and self.s[self.pos].isalpha():
                self.pos += 1
            cmd = self.s[start : self.pos]
            if cmd in ("left", "right", "displaystyle", "textstyle", "quad", "qquad"):
                return ""
            if cmd in ("frac", "dfrac", "tfrac"):
                num = self.parse_group_or_atom()
                den = self.parse_group_or_atom()
                return f"<mfrac>{num}{den}</mfrac>"
            if cmd == "sqrt":
                self._skip_ws()
                if self.pos < self.n and self.s[self.pos] == "[":
                    self.pos += 1
                    deg = self._wrap_mrow(self.parse_sequence(stop_chars="]"))
                    if self.pos < self.n and self.s[self.pos] == "]":
                        self.pos += 1
                    rad = self.parse_group_or_atom()
                    return f"<mroot>{rad}{deg}</mroot>"
                rad = self.parse_group_or_atom()
                return f"<msqrt>{rad}</msqrt>"
            if cmd in ("text", "mathrm", "mathbf"):
                grp = self.parse_group_or_atom()
                raw_inner = re.sub(r"<[^>]+>", "", grp)
                return f"<mtext>{html.escape(raw_inner)}</mtext>"
            if cmd in ("begin", "end"):
                _ = self.parse_group_or_atom()
                return ""
            if cmd in _MATHML_SYMBOLS:
                tag, sym = _MATHML_SYMBOLS[cmd]
                return f"<{tag}>{html.escape(sym)}</{tag}>"
            return f"<mi>{html.escape(cmd)}</mi>"

        if ch.isdigit():
            start = self.pos
            while self.pos < self.n and (self.s[self.pos].isdigit() or self.s[self.pos] == "."):
                self.pos += 1
            return f"<mn>{html.escape(self.s[start : self.pos])}</mn>"

        if ch.isalpha():
            self.pos += 1
            return f"<mi>{html.escape(ch)}</mi>"

        self.pos += 1
        if ch == "&":
            return ""
        return f"<mo>{html.escape(ch)}</mo>"


def latex_to_mathml(latex: str) -> str:
    """Convert LaTeX formula string into standard Presentation MathML XML (`0x1400ebd40`)."""
    parser = _LatexMathMLParser(latex or "")
    body = "".join(parser.parse_sequence())
    return (
        '<math xmlns="http://www.w3.org/1998/Math/MathML" display="block">'
        f"<mrow>{body}</mrow></math>"
    )


def export_formula_to_svg(latex: str, output_path: str | Path) -> Path:
    """Export formula display card as a clean standalone vector `.svg` (`Save as SVG`, `0x1400ebd40`)."""
    target = ensure_d_drive_path(output_path)
    clean_tex = strip_latex_delimiters(latex)
    pretty = _format_formula_display(clean_tex)
    width = max(260, min(920, _visual_display_width(pretty) * 14 + 56))
    height = 96
    svg = (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}">\n'
        f"  <desc>{html.escape(clean_tex)}</desc>\n"
        f'  <rect x="1" y="1" width="{width - 2}" height="{height - 2}" rx="8" fill="#ffffff" stroke="#dbeafe" stroke-width="1.5"/>\n'
        f'  <text x="24" y="48" font-family="\'Cambria Math\', \'Times New Roman\', serif" font-size="26" '
        f'font-style="italic" fill="#111827">{html.escape(pretty)}</text>\n'
        f'  <text x="24" y="78" font-family="Consolas, monospace" font-size="12" fill="#6b7280">'
        f"{html.escape(clean_tex[:96])}</text>\n"
        "</svg>\n"
    )
    target.write_text(svg, encoding="utf-8")
    return target


def export_formula_to_docx(latex: str, output_path: str | Path) -> Path:
    """Export recognized formula into a `.docx` Word document (`formula.docx`, `0x1400ebd40`)."""
    clean_tex = strip_latex_delimiters(latex)
    pretty = _format_formula_display(clean_tex)
    blocks = (
        DocumentBlock(kind="heading", text="公式识别结果", level=2),
        DocumentBlock(kind="paragraph", text=pretty),
        DocumentBlock(kind="paragraph", text=f"LaTeX: $${clean_tex}$$"),
    )
    return export_document_to_docx(blocks, output_path)


class _RecognitionPreview:
    def __init__(self, mode, publish):
        self._text = ""
        self._character_count = 0
        self._last_publish = 0.0
        self._publish = publish
        self._table_rows = []
        self._decoder = _StreamingRows(_TABLE_ARRAY, self._accept_row) if mode == "table" else None

    def _accept_row(self, _index, row):
        if isinstance(row, list) and len(self._table_rows) < _PROGRESS_MAX_TABLE_ROWS:
            self._table_rows.append([str(cell) for cell in row[:_PROGRESS_MAX_TABLE_COLUMNS]])

    def append(self, fragment: str):
        if not fragment:
            if self._text:
                self._text = ""
                self._publish("", 0, 0)
            return
        self._character_count += len(fragment)
        sample = fragment[:max(0, _PROGRESS_MAX_CHARACTERS - len(self._text))]
        self._text += sample
        if self._decoder is not None and sample:
            self._decoder.feed(sample)
        now = time.monotonic()
        if now - self._last_publish < _PROGRESS_INTERVAL_SECONDS:
            return
        preview = _THINK_BLOCK.sub("", self._text).lstrip()
        if not preview or "<think>".startswith(preview[:7].lower()):
            return
        if self._table_rows:
            visible = format_table_markdown(self._table_rows)
            lines = len(self._table_rows)
        else:
            visible = preview
            lines = visible.count("\n") + 1
        self._last_publish = now
        self._publish(visible, self._character_count, lines)


class _AiRecognitionWorker(QObject):
    finished = Signal(int, str, object)
    failed = Signal(int, str, str)
    progressed = Signal(int, str, str, int, int)

    def __init__(self, ocr_fn: Callable[[QImage, str], OcrResult] | None = None) -> None:
        super().__init__()
        self._ocr_fn = ocr_fn

    @Slot(int, str, object, object, object)
    def run_task(
        self, request_id: int, mode: str, image: QImage, settings: Settings, cancel_event: Event,
    ) -> None:
        thread = QThread.currentThread()

        def cancelled():
            return cancel_event.is_set() or thread.isInterruptionRequested()

        if cancelled():
            return
        preview = _RecognitionPreview(mode, lambda text, chars, lines: self.progressed.emit(
            request_id, mode, text, chars, lines,
        ))
        recognizers = {"table": recognize_table, "document": recognize_document, "formula": recognize_formula}
        try:
            recognize = recognizers.get(mode)
            if recognize is None:
                raise ValueError(f"未知识别模式：{mode}")
            outcome = recognize(
                image, settings, ocr_fn=self._ocr_fn, on_delta=preview.append, cancelled=cancelled,
            )
            if not cancelled():
                self.finished.emit(request_id, mode, outcome)
        except _CancelledTranslation:
            return
        except Exception as exc:
            if not cancelled():
                self.failed.emit(request_id, mode, redact_translation_error(str(exc), settings))


class AsyncAiRecognitionRunner(QObject):
    """Non-blocking QThread runner for Table / Document / Formula recognition windows."""

    request_sig = Signal(int, str, object, object, object)
    finished = Signal(int, str, object)
    failed = Signal(int, str, str)
    progressed = Signal(int, str, str, int, int)

    def __init__(
        self,
        parent: QObject | None = None,
        *,
        ocr_fn: Callable[[QImage, str], OcrResult] | None = None,
    ) -> None:
        super().__init__()
        self._seq = 0
        self._accepting = True
        self._cancel = Event()
        self._thread = QThread(self)
        self._worker = _AiRecognitionWorker(ocr_fn=ocr_fn)
        self._worker.moveToThread(self._thread)
        self.request_sig.connect(self._worker.run_task)
        self._worker.finished.connect(self.finished)
        self._worker.failed.connect(self.failed)
        self._worker.progressed.connect(self.progressed)
        self._thread.finished.connect(self._worker.deleteLater)
        self._thread.finished.connect(self._finished)
        if parent is not None:
            parent.destroyed.connect(self.shutdown)
        app = QCoreApplication.instance()
        if app is not None:
            app.aboutToQuit.connect(self._stop_for_exit)
        _ACTIVE_AI_RUNNERS.add(self)
        self._thread.start()

    def start(self, mode: str, image: QImage, settings: Settings) -> int:
        if not self._accepting:
            raise RuntimeError("识别任务已关闭")
        self.cancel()
        self._cancel = Event()
        self._seq += 1
        self.request_sig.emit(self._seq, mode, image.copy(), replace(settings), self._cancel)
        return self._seq

    def cancel(self) -> None:
        self._cancel.set()

    @Slot()
    def _finished(self) -> None:
        _ACTIVE_AI_RUNNERS.discard(self)
        self.deleteLater()

    @Slot()
    def _stop_for_exit(self) -> None:
        self.shutdown(wait=True)

    @Slot()
    def shutdown(self, *, wait: bool = False) -> None:
        self._accepting = False
        self.cancel()
        if self._thread.isRunning():
            self._thread.requestInterruption()
            self._thread.quit()
            if wait:
                self._thread.wait()


_ACTIVE_AI_RUNNERS: set[AsyncAiRecognitionRunner] = set()
