"""Clean-room WatermarkConfig, `$...$` template formatter, tile renderer, and 8-position compositor.

Grounded in REA investigation `docs/research/watermark-settings.md`:
- `0x140023c80` / `0x140072d00`: `Watermark/autoAddWatermarkInScreenShot` (`DAT_14062c58a`, default `False`).
- `0x140003dd0`: `WatermarkConfig` defaults (`color=#ff0f00`, `font_size=18`, `opacity=30`, `angle=315`, `gap=20`, `position=0`, `outline=False`).
- `0x1401bbaa0`: `$format$` QDateTime template expansion (`$$` -> literal `$`, unclosed `$` -> raw string).
- `0x1401bbc80` / `0x1401bc560` / `0x1401b7540`: Tile brush & 8-position (`0..7`) rendering.
"""
from __future__ import annotations

from dataclasses import asdict, dataclass, replace
import json
import math

from PySide6.QtCore import QDateTime, QPointF, QRectF, Qt
from PySide6.QtGui import (
    QBrush,
    QColor,
    QFont,
    QFontInfo,
    QFontMetricsF,
    QImage,
    QPainter,
    QPainterPath,
    QPainterPathStroker,
    QPixmap,
    QTransform,
)

from utils.settings import data_directory

DEFAULT_WATERMARK_COLOR = "#ff0f00"
MIN_WATERMARK_FONT_SIZE = 8
MAX_WATERMARK_FONT_SIZE = 80
DEFAULT_WATERMARK_FONT_SIZE = 18

MIN_WATERMARK_OPACITY = 10
MAX_WATERMARK_OPACITY = 100
DEFAULT_WATERMARK_OPACITY = 30

MIN_WATERMARK_GAP = 0
MAX_WATERMARK_GAP = 100
DEFAULT_WATERMARK_GAP = 20

DEFAULT_WATERMARK_ANGLE = 315.0
DEFAULT_WATERMARK_POSITION = 0

# REA 0x1401b7540 & 0x1401bc560: 0=Tile, 1=BottomRight, 2=BottomLeft, 3=TopRight,
# 4=TopLeft, 5=TopCenter, 6=BottomCenter, 7=Center.
WATERMARK_POSITION_CHOICES: tuple[tuple[str, int], ...] = (
    ("平铺", 0),
    ("右下", 1),
    ("左下", 2),
    ("右上", 3),
    ("左上", 4),
    ("顶部居中", 5),
    ("底部居中", 6),
    ("居中", 7),
)
VALID_WATERMARK_POSITIONS: frozenset[int] = frozenset(val for _, val in WATERMARK_POSITION_CHOICES)

WATERMARK_TIME_PRESETS: tuple[tuple[str, str], ...] = (
    ("日期 ($yyyy-MM-dd$)", "$yyyy-MM-dd$"),
    ("时间 ($hh:mm:ss$)", "$hh:mm:ss$"),
    ("日期与时间 ($yyyy-MM-dd hh:mm:ss$)", "$yyyy-MM-dd hh:mm:ss$"),
    ("紧凑时间戳 ($yyyyMMdd_hhmmss$)", "$yyyyMMdd_hhmmss$"),
    ("美元符号转义 ($$)", "$$"),
)


@dataclass(frozen=True)
class WatermarkState:
    text: str = ""
    color: str = DEFAULT_WATERMARK_COLOR
    font_family: str = ""
    font_size: int = DEFAULT_WATERMARK_FONT_SIZE
    opacity: int = DEFAULT_WATERMARK_OPACITY
    angle: float = DEFAULT_WATERMARK_ANGLE
    gap: int = DEFAULT_WATERMARK_GAP
    position: int = DEFAULT_WATERMARK_POSITION
    outline: bool = False

    def normalized(self) -> "WatermarkState":
        txt = str(self.text)[:2048] if isinstance(self.text, str) else ""
        col = (
            self.color
            if isinstance(self.color, str) and 4 <= len(self.color) <= 16 and QColor(self.color).isValid()
            else DEFAULT_WATERMARK_COLOR
        )
        fam = str(self.font_family).strip()[:128] if isinstance(self.font_family, str) else ""
        fsize = max(MIN_WATERMARK_FONT_SIZE, min(MAX_WATERMARK_FONT_SIZE, int(round(float(self.font_size)))))
        opac = max(MIN_WATERMARK_OPACITY, min(MAX_WATERMARK_OPACITY, int(round(float(self.opacity)))))
        ang = float(self.angle) % 360.0
        gp = max(MIN_WATERMARK_GAP, min(MAX_WATERMARK_GAP, int(round(float(self.gap)))))
        pos = int(self.position) if int(self.position) in VALID_WATERMARK_POSITIONS else DEFAULT_WATERMARK_POSITION
        return WatermarkState(
            text=txt,
            color=col,
            font_family=fam,
            font_size=fsize,
            opacity=opac,
            angle=ang,
            gap=gp,
            position=pos,
            outline=bool(self.outline),
        )


def load_watermark_state() -> WatermarkState:
    """Read persisted `MarkBar.Watermark.*` configuration from D-drive state (`0x1401b6d40`)."""
    path = data_directory() / "watermark_state.json"
    try:
        if not path.exists() or path.stat().st_size > 32768:
            return WatermarkState()
        raw = json.loads(path.read_text(encoding="utf-8"))
        if not isinstance(raw, dict):
            return WatermarkState()
        allowed = {k: raw[k] for k in WatermarkState.__dataclass_fields__ if k in raw}
        return WatermarkState(**allowed).normalized()
    except (OSError, ValueError, TypeError):
        return WatermarkState()


def save_watermark_state(state: WatermarkState | None = None, **updates) -> WatermarkState:
    base = state if isinstance(state, WatermarkState) else load_watermark_state()
    if updates:
        valid_updates = {k: v for k, v in updates.items() if k in WatermarkState.__dataclass_fields__}
        base = replace(base, **valid_updates)
    normalized = base.normalized()
    path = data_directory() / "watermark_state.json"
    tmp = path.with_suffix(".json.tmp")
    try:
        tmp.write_text(json.dumps(asdict(normalized), ensure_ascii=False), encoding="utf-8")
        tmp.replace(path)
    except OSError:
        pass
    return normalized


def reset_watermark_state() -> None:
    path = data_directory() / "watermark_state.json"
    try:
        path.unlink(missing_ok=True)
    except OSError:
        pass


def format_watermark_text(template: str, created_at_ms: int | None = None) -> str:
    """Expand `$format$` tokens with `QDateTime::toString` (`0x1401bbaa0`).

    - `$$` expands to a single literal `$`.
    - An unclosed `$` returns the raw `template` unchanged without raising.
    """
    if not template or "$" not in template:
        return template
    ts = int(created_at_ms) if created_at_ms is not None and int(created_at_ms) > 0 else int(QDateTime.currentMSecsSinceEpoch())
    dt = QDateTime.fromMSecsSinceEpoch(ts)
    out: list[str] = []
    i = 0
    n = len(template)
    while i < n:
        ch = template[i]
        if ch == "$":
            nxt = template.find("$", i + 1)
            if nxt == -1:
                return template
            if nxt == i + 1:
                out.append("$")
            else:
                fmt = template[i + 1 : nxt]
                out.append(dt.toString(fmt) if fmt else "$")
            i = nxt + 1
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def auto_watermark_outline_color(text_color: QColor) -> QColor:
    """Compute contrasting outline color matching `clacBackgroudColorAuto` (`0x1401bbc80`)."""
    luma = 0.299 * text_color.red() + 0.587 * text_color.green() + 0.114 * text_color.blue()
    bg = QColor(0, 0, 0) if luma > 160.0 else QColor(255, 255, 255)
    bg.setAlpha(text_color.alpha())
    return bg


def watermark_font(font_family: str, font_size: int) -> QFont:
    family = font_family.strip() if isinstance(font_family, str) and font_family.strip() else "Microsoft YaHei UI"
    font = QFont(family)
    font.setPointSizeF(float(max(MIN_WATERMARK_FONT_SIZE, min(MAX_WATERMARK_FONT_SIZE, int(font_size)))))
    return font


def build_watermark_tile(
    *,
    text: str,
    color: str = DEFAULT_WATERMARK_COLOR,
    font_family: str = "",
    font_size: int = DEFAULT_WATERMARK_FONT_SIZE,
    opacity: int = DEFAULT_WATERMARK_OPACITY,
    gap: int = DEFAULT_WATERMARK_GAP,
    position: int = DEFAULT_WATERMARK_POSITION,
    outline: bool = False,
    created_at_ms: int | None = None,
) -> QImage | None:
    """Render a single watermark tile `QImage` following `WatermarkItem::refreshBrush` (`0x1401bbc80`)."""
    expanded = format_watermark_text(text, created_at_ms)
    if not expanded or not expanded.strip():
        return None
    font = watermark_font(font_family, font_size)
    fm = QFontMetricsF(font)
    lines = expanded.splitlines() or [expanded]
    line_h = max(1.0, fm.height())
    doc_w = max((fm.horizontalAdvance(line) for line in lines), default=0.0)
    doc_h = line_h * len(lines)

    pos = int(position) if int(position) in VALID_WATERMARK_POSITIONS else 0
    clamped_gap = max(MIN_WATERMARK_GAP, min(MAX_WATERMARK_GAP, int(gap)))
    if pos == 0:
        base_pad = 2.0 * (clamped_gap * line_h / 100.0)
    else:
        base_pad = 0.1 * line_h

    px_size = max(8, QFontInfo(font).pixelSize())
    outline_r = float(px_size) * 0.1 if outline else 0.0
    margin = base_pad + outline_r

    tile_w = max(1, math.ceil(doc_w + 2.0 * margin))
    tile_h = max(1, math.ceil(doc_h + 2.0 * margin))

    fg = QColor(color) if QColor(color).isValid() else QColor(DEFAULT_WATERMARK_COLOR)
    alpha_f = max(MIN_WATERMARK_OPACITY, min(MAX_WATERMARK_OPACITY, int(opacity))) / 100.0
    fg.setAlphaF(alpha_f)

    tile = QImage(tile_w, tile_h, QImage.Format.Format_ARGB32_Premultiplied)
    tile.fill(Qt.GlobalColor.transparent)
    painter = QPainter(tile)
    try:
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)
        painter.translate(margin, margin)

        if outline and outline_r > 0.0:
            glyph_path = QPainterPath()
            y_base = fm.ascent()
            for line in lines:
                if line:
                    glyph_path.addText(0.0, y_base, font, line)
                y_base += line_h
            if not glyph_path.isEmpty():
                stroker = QPainterPathStroker()
                stroker.setWidth(max(1.2, outline_r * 2.0))
                stroker.setCapStyle(Qt.PenCapStyle.RoundCap)
                stroker.setJoinStyle(Qt.PenJoinStyle.RoundJoin)
                stroke_path = stroker.createStroke(glyph_path)
                painter.fillPath(stroke_path, QBrush(auto_watermark_outline_color(fg)))

        painter.setFont(font)
        painter.setPen(fg)
        y_base = fm.ascent()
        for line in lines:
            if line:
                painter.drawText(QPointF(0.0, y_base), line)
            y_base += line_h
    finally:
        painter.end()
    return tile


def watermark_single_position_origin(
    sel_rect: QRectF,
    tile_w: int,
    tile_h: int,
    position: int,
) -> QPointF:
    """Compute top-left target coordinate for non-tiled positions `1..7` (`0x1401bc560`)."""
    x0 = sel_rect.left()
    y0 = sel_rect.top()
    w = sel_rect.width()
    h = sel_rect.height()
    tw = float(tile_w)
    th = float(tile_h)
    pos = int(position)
    if pos == 1:  # BottomRight
        return QPointF(x0 + w - tw, y0 + h - th)
    if pos == 2:  # BottomLeft
        return QPointF(x0, y0 + h - th)
    if pos == 3:  # TopRight
        return QPointF(x0 + w - tw, y0)
    if pos == 4:  # TopLeft
        return QPointF(x0, y0)
    if pos == 5:  # TopCenter
        return QPointF(x0 + (w - tw) * 0.5, y0)
    if pos == 6:  # BottomCenter
        return QPointF(x0 + (w - tw) * 0.5, y0 + h - th)
    if pos == 7:  # Center
        return QPointF(x0 + (w - tw) * 0.5, y0 + (h - th) * 0.5)
    return QPointF(x0, y0)


def paint_watermark_on_rect(painter: QPainter, sel_rect: QRectF, item) -> None:
    """Paint `WatermarkAnnotation` or `WatermarkState` clipped inside `sel_rect` (`0x1401bc560`)."""
    if sel_rect.isEmpty():
        return
    tile = build_watermark_tile(
        text=getattr(item, "text", ""),
        color=getattr(item, "color", DEFAULT_WATERMARK_COLOR),
        font_family=getattr(item, "font_family", ""),
        font_size=int(getattr(item, "font_size", DEFAULT_WATERMARK_FONT_SIZE)),
        opacity=int(getattr(item, "opacity", DEFAULT_WATERMARK_OPACITY)),
        gap=int(getattr(item, "gap", DEFAULT_WATERMARK_GAP)),
        position=int(getattr(item, "position", DEFAULT_WATERMARK_POSITION)),
        outline=bool(getattr(item, "outline", False)),
        created_at_ms=getattr(item, "created_at_ms", None),
    )
    if tile is None or tile.isNull():
        return
    pos = int(getattr(item, "position", 0))
    painter.save()
    try:
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)
        painter.setClipRect(sel_rect, Qt.ClipOperation.IntersectClip)
        if pos == 0:
            brush = QBrush(QPixmap.fromImage(tile))
            transform = QTransform()
            transform.rotate(float(getattr(item, "angle", DEFAULT_WATERMARK_ANGLE)))
            brush.setTransform(transform)
            painter.translate(sel_rect.topLeft())
            painter.fillRect(QRectF(0.0, 0.0, sel_rect.width(), sel_rect.height()), brush)
        else:
            origin = watermark_single_position_origin(sel_rect, tile.width(), tile.height(), pos)
            painter.drawImage(origin, tile)
    finally:
        painter.restore()
