"""Clean-room clipboard & mime-data routing for `Pin/PinSupportedType` (`0x14062c334`).

Grounded in `docs/research/pin-supported-types-settings.md`:
- `0x14002a280` / `0x140072d00`: default `0x1f` (`31` = Image 1 | Text 2 | File 4 | Color 8 | Latex Formula 16)
- `0x1400cba10` (`PinWindowRoute::LoadPinWindowFromMimeData`): checks `(entry_type & DAT_14062c334) != 0`
  before creating a pin from `QMimeData`.
"""

from __future__ import annotations

from dataclasses import dataclass
from enum import IntFlag
from pathlib import Path
import re

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import (
    QColor,
    QFont,
    QFontMetricsF,
    QImage,
    QPainter,
    QPainterPath,
    QPen,
    QPixmap,
    QTextLayout,
    QTextOption,
)


class PinSupportedType(IntFlag):
    NONE = 0
    IMAGE = 1
    TEXT = 2
    FILE = 4
    COLOR = 8
    LATEX_FORMULA = 16
    ALL = 31


PIN_SUPPORTED_TYPE_CHOICES: tuple[tuple[str, int], ...] = (
    ("图像", int(PinSupportedType.IMAGE)),
    ("文本", int(PinSupportedType.TEXT)),
    ("文件", int(PinSupportedType.FILE)),
    ("颜色", int(PinSupportedType.COLOR)),
    ("LaTeX 公式", int(PinSupportedType.LATEX_FORMULA)),
)

_HEX_COLOR_RE = re.compile(r"^#(?:[0-9a-fA-F]{3}|[0-9a-fA-F]{4}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8})$")
_RGB_COLOR_RE = re.compile(
    r"^rgba?\(\s*(\d{1,3})\s*,\s*(\d{1,3})\s*,\s*(\d{1,3})(?:\s*,\s*([0-9]*\.?[0-9]+%?))?\s*\)$",
    re.IGNORECASE,
)
_HSL_COLOR_RE = re.compile(
    r"^hsla?\(\s*(\d{1,3})\s*,\s*(\d{1,3})%\s*,\s*(\d{1,3})%(?:\s*,\s*([0-9]*\.?[0-9]+%?))?\s*\)$",
    re.IGNORECASE,
)

_LATEX_ENV_RE = re.compile(
    r"\\begin\{(?:equation|align|aligned|gather|gathered|matrix|pmatrix|bmatrix|vmatrix|cases)\*?\}"
)
_LATEX_CMD_RE = re.compile(
    r"\\(?:frac|dfrac|tfrac|sqrt|sum|prod|int|oint|lim|infty|partial|nabla|"
    r"alpha|beta|gamma|delta|epsilon|theta|lambda|mu|pi|sigma|tau|phi|omega|"
    r"Delta|Gamma|Lambda|Omega|Phi|Pi|Sigma|Theta|"
    r"leq|geq|neq|approx|equiv|sim|pm|mp|times|cdot|div|rightarrow|Rightarrow|leftarrow|Leftarrow)\b"
)

_LATEX_SYMBOL_MAP: dict[str, str] = {
    r"\alpha": "α",
    r"\beta": "β",
    r"\gamma": "γ",
    r"\delta": "δ",
    r"\epsilon": "ε",
    r"\theta": "θ",
    r"\lambda": "λ",
    r"\mu": "μ",
    r"\pi": "π",
    r"\sigma": "σ",
    r"\tau": "τ",
    r"\phi": "φ",
    r"\omega": "ω",
    r"\Delta": "Δ",
    r"\Gamma": "Γ",
    r"\Lambda": "Λ",
    r"\Omega": "Ω",
    r"\Phi": "Φ",
    r"\Pi": "Π",
    r"\Sigma": "Σ",
    r"\Theta": "Θ",
    r"\infty": "∞",
    r"\partial": "∂",
    r"\nabla": "∇",
    r"\sum": "∑",
    r"\prod": "∏",
    r"\int": "∫",
    r"\oint": "∮",
    r"\leq": "≤",
    r"\geq": "≥",
    r"\neq": "≠",
    r"\approx": "≈",
    r"\equiv": "≡",
    r"\sim": "∼",
    r"\pm": "±",
    r"\mp": "∓",
    r"\times": "×",
    r"\cdot": "·",
    r"\div": "÷",
    r"\rightarrow": "→",
    r"\Rightarrow": "⇒",
    r"\leftarrow": "←",
    r"\Leftarrow": "⇐",
}

_SUPERSCRIPTS = str.maketrans("0123456789+-=()ni", "⁰¹²³⁴⁵⁶⁷⁸⁹⁺⁻⁼⁽⁾ⁿⁱ")
_SUBSCRIPTS = str.maketrans("0123456789+-=()ijknm", "₀₁₂₃₄₅₆₇₈₉₊₋₌₍₎ᵢⱼₖₙₘ")


@dataclass(frozen=True)
class ResolvedPinPayload:
    kind: PinSupportedType
    image: QImage
    source_text: str = ""


def _parse_alpha(token: str | None) -> int | None:
    if token is None:
        return 255
    raw = token.strip()
    if raw.endswith("%"):
        pct = float(raw[:-1])
        if not 0.0 <= pct <= 100.0:
            return None
        return round(pct * 2.55)
    val = float(raw)
    if "." in raw or val <= 1.0:
        if not 0.0 <= val <= 1.0:
            return None
        return round(val * 255.0)
    if 0.0 <= val <= 255.0:
        return round(val)
    return None


def parse_clipboard_color(text: str) -> QColor | None:
    """Return a valid `QColor` if `text` is a single-line CSS/HEX color literal, else `None`."""
    if not isinstance(text, str):
        return None
    candidate = text.strip()
    if not candidate or len(candidate) > 64 or "\n" in candidate or "\r" in candidate:
        return None
    if _HEX_COLOR_RE.fullmatch(candidate):
        hex_body = candidate[1:]
        if len(hex_body) == 3:
            r, g, b = (int(ch * 2, 16) for ch in hex_body)
            return QColor(r, g, b, 255)
        if len(hex_body) == 4:
            a, r, g, b = (int(ch * 2, 16) for ch in hex_body)
            return QColor(r, g, b, a)
        if len(hex_body) == 6:
            r = int(hex_body[0:2], 16)
            g = int(hex_body[2:4], 16)
            b = int(hex_body[4:6], 16)
            return QColor(r, g, b, 255)
        a = int(hex_body[0:2], 16)
        r = int(hex_body[2:4], 16)
        g = int(hex_body[4:6], 16)
        b = int(hex_body[6:8], 16)
        return QColor(r, g, b, a)

    m_rgb = _RGB_COLOR_RE.fullmatch(candidate)
    if m_rgb:
        r, g, b = int(m_rgb.group(1)), int(m_rgb.group(2)), int(m_rgb.group(3))
        alpha = _parse_alpha(m_rgb.group(4))
        if alpha is None or any(v > 255 for v in (r, g, b)):
            return None
        return QColor(r, g, b, alpha)

    m_hsl = _HSL_COLOR_RE.fullmatch(candidate)
    if m_hsl:
        h, s, l = int(m_hsl.group(1)), int(m_hsl.group(2)), int(m_hsl.group(3))
        alpha = _parse_alpha(m_hsl.group(4))
        if alpha is None or h > 360 or s > 100 or l > 100:
            return None
        return QColor.fromHsl(h % 360, round(s * 2.55), round(l * 2.55), alpha)
    return None


def is_latex_formula_text(text: str) -> bool:
    """Detect whether `text` represents a LaTeX mathematical expression."""
    if not isinstance(text, str):
        return False
    stripped = text.strip()
    if len(stripped) < 3 or len(stripped) > 4096:
        return False
    if (
        (stripped.startswith("$$") and stripped.endswith("$$") and len(stripped) > 4)
        or (stripped.startswith(r"\[") and stripped.endswith(r"\]") and len(stripped) > 4)
        or (stripped.startswith(r"\(") and stripped.endswith(r"\)") and len(stripped) > 4)
    ):
        return True
    if (
        stripped.startswith("$")
        and stripped.endswith("$")
        and "\n" not in stripped
        and len(stripped) >= 4
        and not stripped[1:-1].strip().isdigit()
        and any(tok in stripped[1:-1] for tok in ("\\", "^", "_", "=", "+", "-", "/", "{"))
    ):
        return True
    if _LATEX_ENV_RE.search(stripped):
        return True
    if _LATEX_CMD_RE.search(stripped):
        return True
    return False


def _format_formula_display(raw: str) -> str:
    expr = raw.strip()
    for left, right in (("$$", "$$"), (r"\[", r"\]"), (r"\(", r"\)"), ("$", "$")):
        if expr.startswith(left) and expr.endswith(right) and len(expr) > len(left) + len(right):
            expr = expr[len(left) : -len(right)].strip()
            break
    expr = re.sub(r"\\(?:d|t)?frac\{([^{}]+)\}\{([^{}]+)\}", r"(\1) / (\2)", expr)
    expr = re.sub(r"\\sqrt\{([^{}]+)\}", r"√(\1)", expr)
    for k, v in _LATEX_SYMBOL_MAP.items():
        expr = expr.replace(k, v)
    expr = re.sub(
        r"\^\{([0-9+\-=()ni]+)\}|\^([0-9ni])",
        lambda m: (m.group(1) or m.group(2)).translate(_SUPERSCRIPTS),
        expr,
    )
    expr = re.sub(
        r"_\{([0-9+\-=()ijknm]+)\}|_([0-9ijknm])",
        lambda m: (m.group(1) or m.group(2)).translate(_SUBSCRIPTS),
        expr,
    )
    expr = expr.replace(r"\left", "").replace(r"\right", "")
    return expr.strip() or raw.strip()


def _ui_font(pixel_size: int, *, bold: bool = False, italic: bool = False) -> QFont:
    font = QFont("Microsoft YaHei UI")
    font.setPixelSize(max(10, int(pixel_size)))
    font.setWeight(QFont.Weight.DemiBold if bold else QFont.Weight.Normal)
    font.setItalic(bool(italic))
    return font


def _layout_lines(text: str, font: QFont, max_width: float) -> tuple[list[str], float, float]:
    metrics = QFontMetricsF(font)
    opt = QTextOption()
    opt.setWrapMode(QTextOption.WrapMode.WrapAtWordBoundaryOrAnywhere)
    lines: list[str] = []
    used_w = 0.0
    total_h = 0.0
    for para in text.splitlines() or [text]:
        if not para:
            lines.append("")
            total_h += metrics.height()
            continue
        tl = QTextLayout(para, font)
        tl.setTextOption(opt)
        tl.beginLayout()
        while True:
            line = tl.createLine()
            if not line.isValid():
                break
            line.setLineWidth(max_width)
            s = line.textStart()
            n = line.textLength()
            lines.append(para[s : s + n])
            used_w = max(used_w, line.naturalTextWidth())
            total_h += line.height()
        tl.endLayout()
    return (lines, used_w, max(metrics.height(), total_h))


def render_color_pin_card(color: QColor, raw_text: str = "") -> QImage:
    width, height = 236, 144
    swatch_h = 88
    image = QImage(width, height, QImage.Format.Format_ARGB32)
    image.fill(QColor("#ffffff"))
    painter = QPainter(image)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    painter.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)

    cell = 10
    for y in range(0, swatch_h, cell):
        for x in range(0, width, cell):
            tone = QColor("#e5e7eb") if ((x // cell + y // cell) % 2 == 0) else QColor("#ffffff")
            painter.fillRect(x, y, min(cell, width - x), min(cell, swatch_h - y), tone)
    painter.fillRect(0, 0, width, swatch_h, color)

    hex_text = (
        f"#{color.red():02X}{color.green():02X}{color.blue():02X}"
        if color.alpha() == 255
        else f"#{color.alpha():02X}{color.red():02X}{color.green():02X}{color.blue():02X}"
    )
    rgb_text = (
        f"RGB({color.red()}, {color.green()}, {color.blue()})"
        if color.alpha() == 255
        else f"RGBA({color.red()}, {color.green()}, {color.blue()}, {color.alpha()})"
    )

    painter.setFont(_ui_font(15, bold=True))
    painter.setPen(QColor("#1f2329"))
    painter.drawText(QRectF(14, swatch_h + 7, width - 28, 22), Qt.AlignmentFlag.AlignVCenter, hex_text)

    painter.setFont(_ui_font(12))
    painter.setPen(QColor("#646a73"))
    painter.drawText(QRectF(14, swatch_h + 29, width - 28, 18), Qt.AlignmentFlag.AlignVCenter, rgb_text)

    painter.setPen(QPen(QColor("#dcdfe6"), 1.0))
    painter.setBrush(Qt.BrushStyle.NoBrush)
    painter.drawRect(QRectF(0.5, 0.5, width - 1.0, height - 1.0))
    painter.end()
    return image


def render_text_pin_card(text: str) -> QImage:
    clipped = text.replace("\t", "    ").strip("\r\n")
    if len(clipped) > 3200:
        clipped = clipped[:3200] + "\n…"
    font = _ui_font(15)
    metrics = QFontMetricsF(font)
    lines, used_w, total_h = _layout_lines(clipped, font, 520.0)
    if len(lines) > 48:
        lines = lines[:48] + ["…"]
        total_h = metrics.height() * len(lines)

    pad_x, pad_y = 18, 14
    width = max(140, min(560, int(used_w + pad_x * 2 + 8)))
    height = max(48, int(total_h + pad_y * 2 + 4))
    image = QImage(width, height, QImage.Format.Format_ARGB32)
    image.fill(QColor("#ffffff"))

    painter = QPainter(image)
    painter.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)
    painter.setFont(font)
    painter.setPen(QColor("#1f2329"))
    y = pad_y + metrics.ascent()
    step = metrics.height()
    for line in lines:
        painter.drawText(QPointF(pad_x, y), line)
        y += step
    painter.setPen(QPen(QColor("#e5e6eb"), 1.0))
    painter.drawRect(QRectF(0.5, 0.5, width - 1.0, height - 1.0))
    painter.end()
    return image


def render_latex_pin_card(raw_latex: str) -> QImage:
    pretty = _format_formula_display(raw_latex)
    main_font = QFont("Cambria Math")
    main_font.setPixelSize(22)
    main_font.setItalic(True)
    sub_font = _ui_font(11)
    main_lines, used_main_w, main_h = _layout_lines(pretty, main_font, 540.0)
    src_preview = " ".join(raw_latex.strip().split())
    if len(src_preview) > 68:
        src_preview = src_preview[:65] + "..."
    sub_metrics = QFontMetricsF(sub_font)
    sub_w = sub_metrics.horizontalAdvance(src_preview)

    pad_x, pad_y = 22, 16
    width = max(200, min(600, int(max(used_main_w, sub_w) + pad_x * 2 + 12)))
    height = max(78, int(main_h + sub_metrics.height() + pad_y * 2 + 12))
    image = QImage(width, height, QImage.Format.Format_ARGB32)
    image.fill(QColor("#ffffff"))

    painter = QPainter(image)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    painter.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)

    main_metrics = QFontMetricsF(main_font)
    painter.setFont(main_font)
    painter.setPen(QColor("#111827"))
    y = pad_y + main_metrics.ascent()
    for line in main_lines[:12]:
        painter.drawText(QPointF(pad_x, y), line)
        y += main_metrics.height()

    painter.setFont(sub_font)
    painter.setPen(QColor("#86909c"))
    painter.drawText(QPointF(pad_x, height - pad_y + 2), src_preview)

    painter.setPen(QPen(QColor("#dbeafe"), 1.5))
    painter.drawRect(QRectF(0.75, 0.75, width - 1.5, height - 1.5))
    painter.end()
    return image


def _format_byte_size(num_bytes: int) -> str:
    if num_bytes < 1024:
        return f"{num_bytes} B"
    if num_bytes < 1024 * 1024:
        return f"{num_bytes / 1024.0:.1f} KB"
    if num_bytes < 1024 * 1024 * 1024:
        return f"{num_bytes / (1024.0 * 1024.0):.1f} MB"
    return f"{num_bytes / (1024.0 * 1024.0 * 1024.0):.2f} GB"


def render_file_pin_card(paths: list[Path]) -> QImage:
    first = paths[0]
    title = first.name or str(first)
    if len(paths) > 1:
        subtitle = f"共 {len(paths)} 个项目 · {first.parent.name or str(first.parent)}"
    else:
        try:
            if first.is_dir():
                subtitle = f"文件夹 · {first.parent}"
            elif first.exists():
                subtitle = f"{_format_byte_size(first.stat().st_size)} · {first.suffix.upper().lstrip('.') or '文件'}"
            else:
                subtitle = str(first.parent)
        except OSError:
            subtitle = str(first.parent)

    title_font = _ui_font(15, bold=True)
    sub_font = _ui_font(12)
    tm = QFontMetricsF(title_font)
    sm = QFontMetricsF(sub_font)
    text_w = max(tm.horizontalAdvance(title), sm.horizontalAdvance(subtitle))
    width = max(240, min(480, int(text_w + 84)))
    height = 76

    image = QImage(width, height, QImage.Format.Format_ARGB32)
    image.fill(QColor("#ffffff"))
    painter = QPainter(image)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    painter.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)

    icon_box = QRectF(16, 16, 42, 44)
    painter.setPen(Qt.PenStyle.NoPen)
    painter.setBrush(QColor("#eff6ff"))
    painter.drawRoundedRect(icon_box, 8, 8)

    doc_path = QPainterPath()
    doc_path.moveTo(28, 24)
    doc_path.lineTo(41, 24)
    doc_path.lineTo(46, 29)
    doc_path.lineTo(46, 51)
    doc_path.lineTo(28, 51)
    doc_path.closeSubpath()
    painter.setPen(QPen(QColor("#2563eb"), 1.8))
    painter.setBrush(Qt.BrushStyle.NoBrush)
    painter.drawPath(doc_path)

    avail_w = width - 74
    painter.setFont(title_font)
    painter.setPen(QColor("#1f2329"))
    elided_title = tm.elidedText(title, Qt.TextElideMode.ElideMiddle, avail_w)
    painter.drawText(QRectF(68, 16, avail_w, 24), Qt.AlignmentFlag.AlignVCenter, elided_title)

    painter.setFont(sub_font)
    painter.setPen(QColor("#646a73"))
    elided_sub = sm.elidedText(subtitle, Qt.TextElideMode.ElideRight, avail_w)
    painter.drawText(QRectF(68, 40, avail_w, 20), Qt.AlignmentFlag.AlignVCenter, elided_sub)

    painter.setPen(QPen(QColor("#dcdfe6"), 1.0))
    painter.drawRect(QRectF(0.5, 0.5, width - 1.0, height - 1.0))
    painter.end()
    return image


def resolve_pin_mime_data(
    mime_data,
    supported_mask: int = int(PinSupportedType.ALL),
    *,
    fallback_image: QImage | None = None,
) -> ResolvedPinPayload | None:
    """Resolve `QMimeData` into a `ResolvedPinPayload` gated by `supported_mask` (`0x1400cba10`)."""
    mask = int(supported_mask) & int(PinSupportedType.ALL)
    if mask == 0:
        return None

    has_any_clipboard_payload = False
    if mime_data is not None:
        if mime_data.hasImage():
            has_any_clipboard_payload = True
            if mask & int(PinSupportedType.IMAGE):
                raw = mime_data.imageData()
                if isinstance(raw, QImage) and not raw.isNull():
                    return ResolvedPinPayload(PinSupportedType.IMAGE, raw.copy())
                if isinstance(raw, QPixmap) and not raw.isNull():
                    return ResolvedPinPayload(PinSupportedType.IMAGE, raw.toImage())

        if mime_data.hasUrls():
            local_paths = [Path(u.toLocalFile()) for u in mime_data.urls() if u.isLocalFile() and u.toLocalFile()]
            if local_paths:
                has_any_clipboard_payload = True
                if mask & int(PinSupportedType.FILE):
                    if len(local_paths) == 1 and local_paths[0].is_file():
                        loaded = QImage(str(local_paths[0]))
                        if not loaded.isNull():
                            return ResolvedPinPayload(
                                PinSupportedType.FILE,
                                loaded,
                                source_text=str(local_paths[0]),
                            )
                    card = render_file_pin_card(local_paths)
                    return ResolvedPinPayload(
                        PinSupportedType.FILE,
                        card,
                        source_text="\n".join(str(p) for p in local_paths),
                    )

        if mime_data.hasText():
            raw_text = mime_data.text() or ""
            if raw_text.strip():
                has_any_clipboard_payload = True
                parsed_color = parse_clipboard_color(raw_text)
                if parsed_color is not None:
                    if mask & int(PinSupportedType.COLOR):
                        return ResolvedPinPayload(
                            PinSupportedType.COLOR,
                            render_color_pin_card(parsed_color, raw_text),
                            source_text=raw_text.strip(),
                        )
                    if mask & int(PinSupportedType.TEXT):
                        return ResolvedPinPayload(
                            PinSupportedType.TEXT,
                            render_text_pin_card(raw_text),
                            source_text=raw_text,
                        )
                    return None

                if is_latex_formula_text(raw_text):
                    if mask & int(PinSupportedType.LATEX_FORMULA):
                        return ResolvedPinPayload(
                            PinSupportedType.LATEX_FORMULA,
                            render_latex_pin_card(raw_text),
                            source_text=raw_text.strip(),
                        )
                    if mask & int(PinSupportedType.TEXT):
                        return ResolvedPinPayload(
                            PinSupportedType.TEXT,
                            render_text_pin_card(raw_text),
                            source_text=raw_text,
                        )
                    return None

                if mask & int(PinSupportedType.TEXT):
                    return ResolvedPinPayload(
                        PinSupportedType.TEXT,
                        render_text_pin_card(raw_text),
                        source_text=raw_text,
                    )

    if (not has_any_clipboard_payload) and (mask & int(PinSupportedType.IMAGE)):
        if fallback_image is not None and not fallback_image.isNull():
            return ResolvedPinPayload(PinSupportedType.IMAGE, fallback_image.copy())
    return None
