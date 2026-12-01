"""Clean-room vector & mosaic annotation models, undo/redo stack, and physical-pixel compositor."""
from __future__ import annotations

from collections import OrderedDict
from dataclasses import dataclass, replace
import json
import math
from typing import Iterable, Sequence

import numpy as np

try:
    import cv2
except Exception:  # pragma: no cover - optional fallback
    cv2 = None

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import (
    QColor,
    QCursor,
    QFont,
    QFontMetrics,
    QFontMetricsF,
    QImage,
    QPainter,
    QPainterPath,
    QPainterPathStroker,
    QPen,
    QPixmap,
    QPolygonF,
    QTextLayout,
    QTextOption,
)

from core.geometry import PixelRect
from core.smart_erase import SmartEraseCache, VALID_MOSAIC_MODES
from core.watermark import DEFAULT_WATERMARK_ANGLE, DEFAULT_WATERMARK_COLOR, paint_watermark_on_rect
from utils.settings import data_directory

_SHARED_SMART_ERASE_CACHE = SmartEraseCache(max_entries=32)

TOOL_SLOTS: tuple[str, ...] = (
    "geometry",
    "pencil",
    "arrow",
    "text",
    "serial",
    "mosaic",
    "eraser",
    "spotlight",
)

COLOR_TOOL_SLOTS: tuple[str, ...] = (
    "geometry",
    "pencil",
    "arrow",
    "text",
    "serial",
    "spotlight",
)

SPOTLIGHT_MAGNIFICATION_CHOICES: tuple[tuple[str, float], ...] = (
    ("1.0x", 1.0),
    ("1.5x", 1.5),
    ("2.0x", 2.0),
    ("3.0x", 3.0),
    ("4.0x", 4.0),
)

_UNSET = object()

ANNOTATION_COLORS: tuple[str, ...] = (
    "#ef4444",
    "#f59e0b",
    "#22c55e",
    "#0ea5e9",
    "#3b82f6",
    "#ffffff",
)

STROKE_WIDTHS: tuple[int, int, int] = (2, 4, 7)
MARKER_WIDTHS: tuple[int, int, int] = (12, 18, 26)
FONT_SIZES: tuple[int, int, int] = (15, 20, 28)
MIN_TEXT_FONT_SIZE: int = 8
MAX_TEXT_FONT_SIZE: int = 144
SERIAL_RADII: tuple[int, int, int] = (11, 14, 18)
# REA 0x140023c80 & 0x14019c590: 0=Large(1.5), 1=Medium(1.0, default), 2=Small(0.7)
SERIAL_TEXT_SIZE_CHOICES: tuple[tuple[str, int], ...] = (
    ("大", 0),
    ("中", 1),
    ("小", 2),
)
SERIAL_TEXT_SIZE_FACTORS: dict[int, float] = {
    0: 1.5,
    1: 1.0,
    2: 0.7,
}
# REA 0x140023c80 & 0x1401c9200: 3=Cross and circle(default), 1=Cross, 2=Circle
PENCIL_CURSOR_TYPE_CHOICES: tuple[tuple[str, int], ...] = (
    ("十字和圆圈", 3),
    ("十字", 1),
    ("圆圈", 2),
)
# REA 0x140023c80 & 0x140178ae0: Shift straight-line snap modes for Pencil
PENCIL_SHIFT_MODE_CHOICES: tuple[tuple[str, int], ...] = (
    ("自由角度直线", 0),
    ("对齐 45° 直线", 1),
    ("对齐 30° 直线", 2),
    ("对齐 15° 直线", 3),
    ("对齐 10° 直线", 4),
    ("对齐 5° 直线", 5),
)
PENCIL_SHIFT_DEGREE_STEPS: dict[int, float] = {
    1: 45.0,
    2: 30.0,
    3: 15.0,
    4: 10.0,
    5: 5.0,
}
# REA 0x140023c80 & 0x140193070: Highlighter default mode (0=Any-angle, 1=Eight-direction)
HIGHLIGHTER_DEFAULT_MODE_CHOICES: tuple[tuple[str, int], ...] = (
    ("任意角度模式", 0),
    ("八方向模式", 1),
)
# REA 0x140023c80 & 0x1401ce1e0: QuicklySetMarkRect (0=Disable, 1=Enable)
QUICK_SET_MARK_CHOICES: tuple[tuple[str, int], ...] = (
    ("禁用", 0),
    ("启用", 1),
)
# REA 0x140023c80 & 0x14019ed30: Text/textAutoLineWrap -> QTextOption::WrapMode (0, 3, 4)
TEXT_AUTO_WRAP_CHOICES: tuple[tuple[str, int], ...] = (
    ("不自动换行", 0),
    ("任意位置自动换行", 3),
    ("词边界或任意位置自动换行", 4),
)
# REA 0x140023c80 & 0x14017b440: Geometry/controlPointDisplay (0=not shown, 1=Keeps showing, 2=Hovered default)
GEOMETRY_CONTROL_POINT_CHOICES: tuple[tuple[str, int], ...] = (
    ("不显示", 0),
    ("保持显示", 1),
    ("鼠标悬停时显示", 2),
)
# REA 0x140023c80 & 0x14019c590: Serial/arrowSizeLevel -> 0=Large(0.5), 1=Medium(0.4, default), 2=Small(0.3)
SERIAL_ARROW_SIZE_CHOICES: tuple[tuple[str, int], ...] = (
    ("大", 0),
    ("中", 1),
    ("小", 2),
)
SERIAL_ARROW_SIZE_FACTORS: dict[int, float] = {
    0: 0.5,
    1: 0.4,
    2: 0.3,
}
# REA 0x140023c80 & 0x140173fd0: Broken line join & cap styles (1=Round default, 0=Miter/Square)
BROKEN_LINE_JOIN_CHOICES: tuple[tuple[str, int], ...] = (
    ("圆角", 1),
    ("尖角 (Miter)", 0),
)
BROKEN_LINE_CAP_CHOICES: tuple[tuple[str, int], ...] = (
    ("圆端", 1),
    ("方端", 0),
)
# REA 0x140023c80 & 0x14062c540: MarkSecondaryEditing (values 0, 1, 2, 4; default 1=Enable)
MARK_SECONDARY_EDITING_CHOICES: tuple[tuple[str, int], ...] = (
    ("禁用", 0),
    ("启用", 1),
    ("完全禁用", 2),
    ("仅文字标注可用", 4),
)
VALID_MARK_SECONDARY_EDITING: frozenset[int] = frozenset({0, 1, 2, 4})
DEFAULT_MARK_TOOLBAR_BUTTONS: str = ",".join(TOOL_SLOTS)
MARK_TOOL_LABELS: dict[str, str] = {
    "geometry": "矩形 / 椭圆",
    "pencil": "画笔 / 荧光笔",
    "arrow": "箭头 / 直线",
    "text": "文字标注",
    "serial": "递增序号",
    "mosaic": "马赛克",
    "eraser": "橡皮擦",
    "spotlight": "聚光灯 / 局部放大",
}


def parse_mark_toolbar_columns(raw: str, *, strict: bool = False) -> tuple[tuple[str, ...], ...]:
    """Parse column-grouped toolbar slots (`'geometry+spotlight,pencil,...'`) (`0x1401ebb20` / `0x140160fb0`).

    Each comma-separated segment represents one `EditItemColumn`; `'+'`-joined tokens inside a
    column represent stacked tools sharing that column slot (the first token is the column head).
    """
    if not isinstance(raw, str) or any(ord(c) < 32 for c in raw):
        if strict:
            raise ValueError("标注工具栏按钮配置无效")
        return tuple((slot,) for slot in TOOL_SLOTS)
    stripped = raw.strip()
    if not stripped:
        return ()
    raw_cols = [col.strip() for col in stripped.split(",")]
    columns: list[tuple[str, ...]] = []
    seen: set[str] = set()
    for col_expr in raw_cols:
        if not col_expr:
            if strict:
                raise ValueError("标注工具栏按钮项包含空列")
            continue
        sub_tokens = [tok.strip() for tok in col_expr.split("+")]
        col_items: list[str] = []
        for token in sub_tokens:
            if not token or token not in TOOL_SLOTS or token in seen:
                if strict:
                    raise ValueError(f"标注工具栏按钮项无效或重复：{token!r}")
                continue
            seen.add(token)
            col_items.append(token)
        if col_items:
            columns.append(tuple(col_items))
    return tuple(columns)


def format_mark_toolbar_columns(columns: Iterable[Iterable[str]]) -> str:
    """Serialize column-grouped toolbar slots; single-item columns match flat `'a,b,c'` format."""
    seen: set[str] = set()
    serialized_cols: list[str] = []
    for col in columns:
        if isinstance(col, str):
            candidates = [s.strip() for s in col.split("+")]
        else:
            candidates = list(col)
        valid_col: list[str] = []
        for slot in candidates:
            if slot in TOOL_SLOTS and slot not in seen:
                seen.add(slot)
                valid_col.append(slot)
        if valid_col:
            serialized_cols.append("+".join(valid_col))
    return ",".join(serialized_cols)


def parse_mark_toolbar_buttons(raw: str, *, strict: bool = False) -> tuple[str, ...]:
    """Parse ordered flat toolbar slot names for `AdjustmentMarkButtons` (`0x1401eb360`)."""
    cols = parse_mark_toolbar_columns(raw, strict=strict)
    return tuple(slot for col in cols for slot in col)


def format_mark_toolbar_buttons(slots: Iterable[str]) -> str:
    seen: set[str] = set()
    ordered: list[str] = []
    for slot in slots:
        if slot in TOOL_SLOTS and slot not in seen:
            seen.add(slot)
            ordered.append(slot)
    return ",".join(ordered)
MOSAIC_BRUSH_WIDTHS: tuple[int, int, int] = (16, 26, 38)
MOSAIC_STRENGTHS: tuple[int, int, int] = (8, 14, 22)
ERASER_RADII: tuple[int, int, int] = (8, 14, 22)

# REA-verified default Shift+1..9 tool bindings (0x140007570 + 0x1400061b0):
# Shift+1: Geometry, Shift+2: BrokenLine, Shift+3: Arrow, Shift+4: Serial,
# Shift+5: Pencil, Shift+6: Marker, Shift+7: Mosaic, Shift+8: Text, Shift+9: Eraser.
SHIFT_DIGIT_BINDINGS: dict[int, tuple[str, str | None]] = {
    0: ("spotlight", None),
    1: ("geometry", None),
    2: ("arrow", "line"),
    3: ("arrow", "arrow"),
    4: ("serial", None),
    5: ("pencil", "pencil"),
    6: ("pencil", "marker"),
    7: ("mosaic", None),
    8: ("text", None),
    9: ("eraser", None),
}


@dataclass(frozen=True)
class AnnotationStyle:
    color: str = ANNOTATION_COLORS[0]
    size_index: int = 1
    geometry_shape: str = "rect"       # "rect" | "ellipse"
    geometry_filled: bool = False
    pencil_mode: str = "pencil"        # "pencil" | "marker"
    arrow_mode: str = "arrow"          # "arrow" | "line" | "polyline"
    text_mode: str = "text"            # "text" | "watermark"
    mosaic_mode: str = "pixelate"      # "pixelate" | "blur" | "smart_erase"
    mosaic_draw_mode: str = "rect"     # "rect" | "ellipse" | "brush" | "auto"
    eraser_mode: str = "brush"         # "brush" | "rect"
    eraser_rect_round_radius: float = 0.0
    spotlight_mode: str = "magnifier"  # "magnifier" | "spotlight"
    spotlight_shape: str = "ellipse"   # "ellipse" | "rect"
    spotlight_magnification: float = 2.0
    spotlight_shadow: bool = True
    spotlight_erase_mark: bool = False
    spotlight_round_radius: float = 0.0
    pencil_extra_width: int = 0
    text_font_family: str = "Microsoft YaHei UI"
    text_custom_size: int = 0
    text_bold: bool = True
    text_italic: bool = False
    text_outline: bool = True
    text_outline_color: str = "#ffffff"
    text_background: bool = False
    text_background_color: str = "#9918181b"

    def normalized(self) -> "AnnotationStyle":
        color = self.color if isinstance(self.color, str) and QColor(self.color).isValid() else ANNOTATION_COLORS[0]
        idx = max(0, min(2, int(self.size_index)))
        geo = self.geometry_shape if self.geometry_shape in ("rect", "ellipse") else "rect"
        pen = self.pencil_mode if self.pencil_mode in ("pencil", "marker") else "pencil"
        arr = self.arrow_mode if self.arrow_mode in ("arrow", "line", "polyline") else "arrow"
        txt_mode = self.text_mode if self.text_mode in ("text", "watermark") else "text"
        mos = self.mosaic_mode if self.mosaic_mode in VALID_MOSAIC_MODES else "pixelate"
        mos_draw = self.mosaic_draw_mode if self.mosaic_draw_mode in ("rect", "ellipse", "brush", "auto") else "rect"
        ers = self.eraser_mode if self.eraser_mode in ("brush", "rect") else "brush"
        er_rr = max(0.0, min(500.0, float(self.eraser_rect_round_radius)))
        sp_mode = self.spotlight_mode if self.spotlight_mode in ("magnifier", "spotlight") else "magnifier"
        sp_shape = self.spotlight_shape if self.spotlight_shape in ("ellipse", "rect") else "ellipse"
        sp_mag = max(1.0, min(4.0, float(self.spotlight_magnification)))
        sp_rr = max(0.0, min(500.0, float(self.spotlight_round_radius)))
        extra_w = max(0, min(999, int(self.pencil_extra_width)))
        txt_fam = (
            self.text_font_family.strip()
            if isinstance(self.text_font_family, str) and self.text_font_family.strip()
            else "Microsoft YaHei UI"
        )
        raw_csz = int(self.text_custom_size)
        txt_csz = 0 if raw_csz <= 0 else max(MIN_TEXT_FONT_SIZE, min(MAX_TEXT_FONT_SIZE, raw_csz))
        txt_ol_col = (
            self.text_outline_color
            if isinstance(self.text_outline_color, str) and QColor(self.text_outline_color).isValid()
            else "#ffffff"
        )
        txt_bg_col = (
            self.text_background_color
            if isinstance(self.text_background_color, str) and QColor(self.text_background_color).isValid()
            else "#9918181b"
        )
        return replace(
            self,
            color=color,
            size_index=idx,
            geometry_shape=geo,
            geometry_filled=bool(self.geometry_filled),
            pencil_mode=pen,
            arrow_mode=arr,
            text_mode=txt_mode,
            mosaic_mode=mos,
            mosaic_draw_mode=mos_draw,
            eraser_mode=ers,
            eraser_rect_round_radius=er_rr,
            spotlight_mode=sp_mode,
            spotlight_shape=sp_shape,
            spotlight_magnification=sp_mag,
            spotlight_shadow=bool(self.spotlight_shadow),
            spotlight_erase_mark=bool(self.spotlight_erase_mark),
            spotlight_round_radius=sp_rr,
            pencil_extra_width=extra_w,
            text_font_family=txt_fam,
            text_custom_size=txt_csz,
            text_bold=bool(self.text_bold),
            text_italic=bool(self.text_italic),
            text_outline=bool(self.text_outline),
            text_outline_color=txt_ol_col,
            text_background=bool(self.text_background),
            text_background_color=txt_bg_col,
        )

    @property
    def stroke_width(self) -> int:
        return STROKE_WIDTHS[max(0, min(2, self.size_index))]

    @property
    def marker_width(self) -> int:
        return MARKER_WIDTHS[max(0, min(2, self.size_index))]

    def effective_pencil_width(self, max_pencil_width: int = 50) -> int:
        if self.pencil_mode == "marker":
            return max(1, self.marker_width + self.pencil_extra_width)
        cap = max(1, int(max_pencil_width))
        return max(1, min(cap, self.stroke_width + self.pencil_extra_width))

    @property
    def font_size(self) -> int:
        if self.text_custom_size > 0:
            return max(MIN_TEXT_FONT_SIZE, min(MAX_TEXT_FONT_SIZE, int(self.text_custom_size)))
        return FONT_SIZES[max(0, min(2, self.size_index))]

    @property
    def serial_radius(self) -> int:
        return SERIAL_RADII[max(0, min(2, self.size_index))]

    @property
    def mosaic_brush_width(self) -> int:
        return MOSAIC_BRUSH_WIDTHS[max(0, min(2, self.size_index))]

    @property
    def mosaic_strength(self) -> int:
        return MOSAIC_STRENGTHS[max(0, min(2, self.size_index))]

    @property
    def eraser_radius(self) -> int:
        return ERASER_RADII[max(0, min(2, self.size_index))]


@dataclass(frozen=True)
class GeometryAnnotation:
    shape: str
    rect: PixelRect
    color: str
    stroke_width: int
    filled: bool = False
    corner_radius: float = 0.0


@dataclass(frozen=True)
class StrokeAnnotation:
    mode: str  # "pencil" | "marker"
    points: tuple[tuple[int, int], ...]
    color: str
    stroke_width: int
    smooth: bool = False


@dataclass(frozen=True)
class LineAnnotation:
    mode: str  # "arrow" | "line" | "polyline"
    start: tuple[int, int]
    end: tuple[int, int]
    color: str
    stroke_width: int
    points: tuple[tuple[int, int], ...] = ()
    join_style: int = 1
    cap_style: int = 1
    mid_control_point: tuple[int, int] | None = None
    comment: str = ""


@dataclass(frozen=True)
class TextAnnotation:
    pos: tuple[int, int]
    text: str
    color: str
    font_size: int
    wrap_mode: int = 0
    max_width: int = 0
    font_family: str = "Microsoft YaHei UI"
    bold: bool = True
    italic: bool = False
    outline: bool = True
    outline_color: str = "#ffffff"
    background: bool = False
    background_color: str = "#9918181b"


@dataclass(frozen=True)
class SerialAnnotation:
    center: tuple[int, int]
    number: int
    color: str
    radius: int
    outline_color_mode: str = "auto"
    outline_color: str = "#ffffffff"
    text_size_level: int = 1
    arrow_end: tuple[int, int] | None = None
    arrow_size_level: int = 1


@dataclass(frozen=True)
class MosaicAnnotation:
    mode: str  # "pixelate" | "blur"
    points: tuple[tuple[int, int], ...] = ()
    brush_width: int = 26
    strength: int = 14
    shape: str = "brush"  # "brush" | "rect" | "ellipse"
    rect: PixelRect | None = None


@dataclass(frozen=True)
class AutoMosaicAnnotation:
    """Composite click-to-toggle auto-mosaic item (`EditItemAutoMosaic`, REA `0x14016fbf0` & `0x14016b590`)."""

    mode: str = "pixelate"  # "pixelate" | "blur"
    strength: int = 14
    rects: tuple[PixelRect, ...] = ()


@dataclass(frozen=True)
class EraserRectAnnotation:
    """Non-destructive rectangular eraser mask using DestinationOut on the annotation layer (REA 0x14017ee40 & 0x14017f170)."""

    rect: PixelRect
    corner_radius: float = 0.0


@dataclass(frozen=True)
class SpotlightAnnotation:
    """Local magnifier & dark-surround spotlight item (`EditItemMagnifier`, REA `0x1401915c0` & `0x140191e60`)."""

    rect: PixelRect
    mode: str = "magnifier"       # "magnifier" | "spotlight"
    shape: str = "ellipse"        # "ellipse" | "rect"
    color: str = ANNOTATION_COLORS[0]
    stroke_width: int = 2
    magnification: float = 2.0
    show_shadow: bool = True
    erase_mark: bool = False
    corner_radius: float = 0.0


SpotlightMagnifierAnnotation = SpotlightAnnotation


@dataclass(frozen=True)
class WatermarkAnnotation:
    """Top-layer (`zValue=196607.0`) tiled or 8-position watermark item (REA `0x1401ba890` & `0x1401bc560`)."""

    text: str
    color: str = DEFAULT_WATERMARK_COLOR
    font_family: str = ""
    font_size: int = 18
    opacity: int = 30
    angle: float = DEFAULT_WATERMARK_ANGLE
    gap: int = 20
    position: int = 0
    outline: bool = False
    created_at_ms: int = 0


AnnotationItem = (
    GeometryAnnotation
    | StrokeAnnotation
    | LineAnnotation
    | TextAnnotation
    | SerialAnnotation
    | MosaicAnnotation
    | AutoMosaicAnnotation
    | EraserRectAnnotation
    | SpotlightAnnotation
    | WatermarkAnnotation
)


def clamp_point_to_selection(point: tuple[int, int], selection: PixelRect) -> tuple[int, int]:
    """Clamp physical cursor coordinate to [selection.x, selection.right - 1] x [selection.y, selection.bottom - 1]."""
    return (
        max(selection.x, min(int(point[0]), selection.right - 1)),
        max(selection.y, min(int(point[1]), selection.bottom - 1)),
    )


def annotation_font(
    pixel_size: int,
    bold: bool = True,
    *,
    family: str = "Microsoft YaHei UI",
    italic: bool = False,
) -> QFont:
    font = QFont(family.strip() if isinstance(family, str) and family.strip() else "Microsoft YaHei UI")
    font.setPixelSize(max(8, int(pixel_size)))
    font.setWeight(QFont.Weight.DemiBold if bold else QFont.Weight.Normal)
    font.setItalic(bool(italic))
    return font


def compute_serial_font_pixel_size(text: str, radius: int, text_size_level: int = 1) -> int:
    """Binary search [1, 200] for max font pixelSize fitting (2 * radius * factor) (REA 0x14019c590)."""
    span = float(max(2, int(radius)) * 2)
    factor = SERIAL_TEXT_SIZE_FACTORS.get(int(text_size_level), 1.0)
    limit = span * factor
    sample = str(text) if str(text) else "0"
    probe = QFont("Microsoft YaHei UI")
    probe.setWeight(QFont.Weight.DemiBold)
    lo, hi, best = 1, 200, 1
    while lo <= hi:
        mid = (lo + hi) // 2
        probe.setPixelSize(mid)
        bounds = QFontMetrics(probe).boundingRect(sample)
        if bounds.width() > limit or bounds.height() > limit:
            hi = mid - 1
        else:
            best = mid
            lo = mid + 1
    return max(6, best)


def load_global_serial_index(default_start: int = 1) -> int:
    """Read Mark.Serial.GlobalSerialIndex from D-drive local state (REA 0x1401a4dd0)."""
    path = data_directory() / "serial_state.json"
    try:
        if not path.exists() or path.stat().st_size > 4096:
            return int(default_start)
        obj = json.loads(path.read_text(encoding="utf-8"))
        val = obj.get("global_serial_index")
        if type(val) is int and 0 <= val <= 1_000_000:
            return max(int(default_start), val)
    except (OSError, ValueError, AttributeError):
        pass
    return int(default_start)


def save_global_serial_index(next_index: int) -> None:
    path = data_directory() / "serial_state.json"
    tmp = path.with_suffix(".json.tmp")
    tmp.write_text(json.dumps({"global_serial_index": int(next_index)}), encoding="utf-8")
    tmp.replace(path)


def reset_global_serial_index() -> None:
    """Remove Mark.Serial.GlobalSerialIndex when globalCounting turns off (REA 0x140027450)."""
    path = data_directory() / "serial_state.json"
    try:
        path.unlink(missing_ok=True)
    except OSError:
        pass


def _valid_color_str(value: object) -> str | None:
    if isinstance(value, str) and 4 <= len(value) <= 16 and QColor(value).isValid():
        return value
    return None


_DEFAULT_SUBTOOL_SELECTIONS: dict[str, object] = {
    "geometry_shape": "rect",
    "geometry_filled": False,
    "pencil_mode": "pencil",
    "arrow_mode": "arrow",
    "mosaic_mode": "pixelate",
    "mosaic_draw_mode": "rect",
    "eraser_mode": "brush",
    "eraser_rect_round_radius": 0.0,
    "spotlight_mode": "magnifier",
    "spotlight_shape": "ellipse",
    "spotlight_magnification": 2.0,
    "spotlight_shadow": True,
    "spotlight_erase_mark": False,
    "spotlight_round_radius": 0.0,
}


def _sanitize_subtool_selections(raw: object) -> dict[str, object]:
    out = dict(_DEFAULT_SUBTOOL_SELECTIONS)
    if not isinstance(raw, dict):
        return out
    if raw.get("geometry_shape") in ("rect", "ellipse"):
        out["geometry_shape"] = raw["geometry_shape"]
    if type(raw.get("geometry_filled")) is bool:
        out["geometry_filled"] = raw["geometry_filled"]
    if raw.get("pencil_mode") in ("pencil", "marker"):
        out["pencil_mode"] = raw["pencil_mode"]
    if raw.get("arrow_mode") in ("arrow", "line", "polyline"):
        out["arrow_mode"] = raw["arrow_mode"]
    if raw.get("mosaic_mode") in VALID_MOSAIC_MODES:
        out["mosaic_mode"] = raw["mosaic_mode"]
    if raw.get("mosaic_draw_mode") in ("rect", "ellipse", "brush"):
        out["mosaic_draw_mode"] = raw["mosaic_draw_mode"]
    if raw.get("eraser_mode") in ("brush", "rect"):
        out["eraser_mode"] = raw["eraser_mode"]
    er_rr = raw.get("eraser_rect_round_radius")
    if isinstance(er_rr, (int, float)) and not isinstance(er_rr, bool):
        out["eraser_rect_round_radius"] = max(0.0, min(500.0, float(er_rr)))
    if raw.get("spotlight_mode") in ("magnifier", "spotlight"):
        out["spotlight_mode"] = raw["spotlight_mode"]
    if raw.get("spotlight_shape") in ("ellipse", "rect"):
        out["spotlight_shape"] = raw["spotlight_shape"]
    sp_mag = raw.get("spotlight_magnification")
    if isinstance(sp_mag, (int, float)) and not isinstance(sp_mag, bool):
        out["spotlight_magnification"] = max(1.0, min(4.0, float(sp_mag)))
    if type(raw.get("spotlight_shadow")) is bool:
        out["spotlight_shadow"] = raw["spotlight_shadow"]
    if type(raw.get("spotlight_erase_mark")) is bool:
        out["spotlight_erase_mark"] = raw["spotlight_erase_mark"]
    sp_rr = raw.get("spotlight_round_radius")
    if isinstance(sp_rr, (int, float)) and not isinstance(sp_rr, bool):
        out["spotlight_round_radius"] = max(0.0, min(500.0, float(sp_rr)))
    return out


_DEFAULT_TEXT_STYLE: dict[str, object] = {
    "text_font_family": "Microsoft YaHei UI",
    "text_custom_size": 0,
    "text_bold": True,
    "text_italic": False,
    "text_outline": True,
    "text_outline_color": "#ffffff",
    "text_background": False,
    "text_background_color": "#9918181b",
}


def _sanitize_text_style(raw: object) -> dict[str, object]:
    out = dict(_DEFAULT_TEXT_STYLE)
    if not isinstance(raw, dict):
        return out
    fam = raw.get("text_font_family")
    if isinstance(fam, str) and 1 <= len(fam.strip()) <= 128:
        out["text_font_family"] = fam.strip()
    csz = raw.get("text_custom_size")
    if type(csz) is int:
        out["text_custom_size"] = 0 if csz <= 0 else max(MIN_TEXT_FONT_SIZE, min(MAX_TEXT_FONT_SIZE, csz))
    for bkey in ("text_bold", "text_italic", "text_outline", "text_background"):
        if type(raw.get(bkey)) is bool:
            out[bkey] = raw[bkey]
    ol_col = _valid_color_str(raw.get("text_outline_color"))
    if ol_col is not None:
        out["text_outline_color"] = ol_col
    bg_col = _valid_color_str(raw.get("text_background_color"))
    if bg_col is not None:
        out["text_background_color"] = bg_col
    return out


def load_mark_state() -> dict[str, object]:
    """Load persisted annotation color, last-tool, text style & subtool state from D-drive (REA 0x1401ad930)."""
    default_color = ANNOTATION_COLORS[0]
    tool_colors: dict[str, str] = {slot: default_color for slot in COLOR_TOOL_SLOTS}
    state: dict[str, object] = {
        "shared_color": default_color,
        "tool_colors": tool_colors,
        "last_screenshot_tool": None,
        "last_pin_tool": None,
        "eraser_rect_round_radius": 0.0,
        "subtool_selections": dict(_DEFAULT_SUBTOOL_SELECTIONS),
        "text_style": dict(_DEFAULT_TEXT_STYLE),
    }
    path = data_directory() / "mark_state.json"
    try:
        if not path.exists() or path.stat().st_size > 16384:
            return state
        raw = json.loads(path.read_text(encoding="utf-8"))
        if not isinstance(raw, dict):
            return state
        shared = _valid_color_str(raw.get("shared_color"))
        if shared is not None:
            state["shared_color"] = shared
        raw_tools = raw.get("tool_colors")
        if isinstance(raw_tools, dict):
            for slot in COLOR_TOOL_SLOTS:
                col = _valid_color_str(raw_tools.get(slot))
                if col is not None:
                    tool_colors[slot] = col
        last_tool = raw.get("last_screenshot_tool")
        if isinstance(last_tool, str) and last_tool in TOOL_SLOTS:
            state["last_screenshot_tool"] = last_tool
        last_pin = raw.get("last_pin_tool")
        if isinstance(last_pin, str) and last_pin in TOOL_SLOTS:
            state["last_pin_tool"] = last_pin
        er_rr = raw.get("eraser_rect_round_radius")
        if isinstance(er_rr, (int, float)) and not isinstance(er_rr, bool):
            state["eraser_rect_round_radius"] = max(0.0, min(500.0, float(er_rr)))
        state["subtool_selections"] = _sanitize_subtool_selections(raw.get("subtool_selections"))
        state["text_style"] = _sanitize_text_style(raw.get("text_style"))
    except (OSError, ValueError, TypeError):
        pass
    return state


def save_mark_state(
    *,
    shared_color: str | None = None,
    tool_colors: dict[str, str] | None = None,
    last_screenshot_tool: object = _UNSET,
    last_pin_tool: object = _UNSET,
    eraser_rect_round_radius: float | None = None,
    subtool_selections: dict[str, object] | None = None,
    text_style: dict[str, object] | None = None,
) -> None:
    current = load_mark_state()
    if shared_color is not None:
        valid_shared = _valid_color_str(shared_color)
        if valid_shared is not None:
            current["shared_color"] = valid_shared
    if isinstance(tool_colors, dict):
        merged = dict(current["tool_colors"])  # type: ignore[arg-type]
        for slot in COLOR_TOOL_SLOTS:
            col = _valid_color_str(tool_colors.get(slot))
            if col is not None:
                merged[slot] = col
        current["tool_colors"] = merged
    if last_screenshot_tool is not _UNSET:
        current["last_screenshot_tool"] = (
            last_screenshot_tool if isinstance(last_screenshot_tool, str) and last_screenshot_tool in TOOL_SLOTS else None
        )
    if last_pin_tool is not _UNSET:
        current["last_pin_tool"] = (
            last_pin_tool if isinstance(last_pin_tool, str) and last_pin_tool in TOOL_SLOTS else None
        )
    if eraser_rect_round_radius is not None:
        current["eraser_rect_round_radius"] = max(0.0, min(500.0, float(eraser_rect_round_radius)))
    if isinstance(subtool_selections, dict):
        merged_sub = dict(current["subtool_selections"])  # type: ignore[arg-type]
        merged_sub.update(subtool_selections)
        current["subtool_selections"] = _sanitize_subtool_selections(merged_sub)
    if isinstance(text_style, dict):
        merged_txt = dict(current["text_style"])  # type: ignore[arg-type]
        merged_txt.update(text_style)
        current["text_style"] = _sanitize_text_style(merged_txt)
    path = data_directory() / "mark_state.json"
    tmp = path.with_suffix(".json.tmp")
    try:
        tmp.write_text(json.dumps(current, ensure_ascii=False), encoding="utf-8")
        tmp.replace(path)
    except OSError:
        pass


def reset_mark_state() -> None:
    path = data_directory() / "mark_state.json"
    try:
        path.unlink(missing_ok=True)
    except OSError:
        pass


def erase_items_at(
    items: Sequence[AnnotationItem],
    point: tuple[int, int],
    radius: float = 10.0,
    *,
    auto_update_serial: bool = True,
) -> tuple[AnnotationItem, ...]:
    """Erase hit items and optionally shift subsequent SerialAnnotation numbers down (REA 0x1401a2300)."""
    kept: list[AnnotationItem] = []
    deleted_serial_nums: list[int] = []
    for item in items:
        if isinstance(item, AutoMosaicAnnotation):
            pt = QPointF(point[0] + 0.5, point[1] + 0.5)
            pad = max(2.0, float(radius))
            rem_rects = tuple(
                r
                for r in item.rects
                if not QRectF(r.x, r.y, r.width, r.height).adjusted(-pad, -pad, pad, pad).contains(pt)
            )
            if rem_rects:
                kept.append(replace(item, rects=rem_rects) if len(rem_rects) != len(item.rects) else item)
            continue
        if not isinstance(item, EraserRectAnnotation) and hit_test_annotation(item, point, radius):
            if isinstance(item, SerialAnnotation):
                deleted_serial_nums.append(item.number)
        else:
            kept.append(item)
    if not deleted_serial_nums or not auto_update_serial:
        return tuple(kept)
    adjusted: list[AnnotationItem] = []
    for item in kept:
        if isinstance(item, SerialAnnotation):
            dec = sum(1 for dn in deleted_serial_nums if dn < item.number)
            if dec > 0:
                item = replace(item, number=item.number - dec)
        adjusted.append(item)
    return tuple(adjusted)


def layout_text_annotation_lines(item: TextAnnotation) -> tuple[list[str], float, float]:
    """Return (visual_lines, max_line_width, total_height) honoring wrap_mode 0 / 3 / 4 (REA 0x14019ed30)."""
    font = annotation_font(item.font_size, bold=item.bold, family=item.font_family, italic=item.italic)
    metrics = QFontMetricsF(font)
    raw_paragraphs = item.text.splitlines() or [item.text]
    if item.wrap_mode not in (3, 4) or item.max_width <= 0:
        width = max((metrics.horizontalAdvance(line) for line in raw_paragraphs), default=0.0)
        return (list(raw_paragraphs), width, metrics.height() * len(raw_paragraphs))

    opt = QTextOption()
    opt.setWrapMode(
        QTextOption.WrapMode.WrapAnywhere
        if item.wrap_mode == 3
        else QTextOption.WrapMode.WrapAtWordBoundaryOrAnywhere
    )
    limit_w = max(8.0, float(item.max_width))
    visual_lines: list[str] = []
    max_used_w = 0.0
    total_h = 0.0
    for para in raw_paragraphs:
        if not para:
            visual_lines.append("")
            total_h += metrics.height()
            continue
        layout = QTextLayout(para, font)
        layout.setTextOption(opt)
        layout.beginLayout()
        while True:
            tl = layout.createLine()
            if not tl.isValid():
                break
            tl.setLineWidth(limit_w)
            start = tl.textStart()
            length = tl.textLength()
            visual_lines.append(para[start : start + length])
            max_used_w = max(max_used_w, tl.naturalTextWidth())
            total_h += tl.height()
        layout.endLayout()
    return (visual_lines or [item.text], max_used_w, max(metrics.height(), total_h))


def text_bounding_rect(item: TextAnnotation) -> QRectF:
    _, width, total_height = layout_text_annotation_lines(item)
    rect = QRectF(item.pos[0], item.pos[1], max(4.0, width + 4.0), max(4.0, total_height))
    if item.background:
        px = max(5.0, item.font_size * 0.30)
        py = max(3.0, item.font_size * 0.16)
        return rect.adjusted(-px, -py, px, py)
    return rect


def _points_path(points: Sequence[tuple[int, int]]) -> QPainterPath:
    path = QPainterPath()
    if not points:
        return path
    first = points[0]
    path.moveTo(first[0] + 0.5, first[1] + 0.5)
    if len(points) == 1:
        path.lineTo(first[0] + 0.51, first[1] + 0.5)
    else:
        for px, py in points[1:]:
            path.lineTo(px + 0.5, py + 0.5)
    return path


def snap_point_to_angle_step(
    start: tuple[int, int],
    end: tuple[int, int],
    step_degrees: float | None,
    canvas: PixelRect | None = None,
) -> tuple[int, int]:
    """Snap line endpoint to nearest multiple of step_degrees (or free line when None) (REA 0x140178ae0)."""
    if step_degrees is None or step_degrees <= 0.0:
        return clamp_point_to_selection(end, canvas) if canvas is not None else (int(end[0]), int(end[1]))
    dx = float(end[0] - start[0])
    dy = float(end[1] - start[1])
    dist = math.hypot(dx, dy)
    if dist < 1.0:
        return clamp_point_to_selection(end, canvas) if canvas is not None else (int(end[0]), int(end[1]))
    rad_step = math.radians(float(step_degrees))
    angle = round(math.atan2(dy, dx) / rad_step) * rad_step
    snapped = (round(start[0] + math.cos(angle) * dist), round(start[1] + math.sin(angle) * dist))
    return clamp_point_to_selection(snapped, canvas) if canvas is not None else snapped


def build_smooth_stroke_path(points: Sequence[tuple[int, int]]) -> QPainterPath:
    """Three-stage midpoint refinement + quadratic Bezier path for smooth handwriting (REA 0x140177990)."""
    if len(points) < 6:
        return _points_path(points)
    cur: list[tuple[float, float]] = [(p[0] + 0.5, p[1] + 0.5) for p in points]
    cur.append(cur[-1])
    for _ in range(3):
        nxt: list[tuple[float, float]] = [cur[0]]
        for idx in range(1, len(cur) - 1):
            nxt.append(((cur[idx][0] + cur[idx + 1][0]) * 0.5, (cur[idx][1] + cur[idx + 1][1]) * 0.5))
        cur = nxt
    path = QPainterPath()
    path.moveTo(cur[0][0], cur[0][1])
    for idx in range(1, len(cur) - 2):
        mid_x = (cur[idx][0] + cur[idx + 1][0]) * 0.5
        mid_y = (cur[idx][1] + cur[idx + 1][1]) * 0.5
        path.quadTo(QPointF(cur[idx][0], cur[idx][1]), QPointF(mid_x, mid_y))
    path.quadTo(QPointF(cur[-2][0], cur[-2][1]), QPointF(cur[-1][0], cur[-1][1]))
    return path


def _stroke_path(item: StrokeAnnotation) -> QPainterPath:
    return build_smooth_stroke_path(item.points) if item.smooth else _points_path(item.points)


_CAPTURE_CROSS_CURSOR_CACHE: dict[int, QCursor] = {}


def build_capture_cross_cursor(dpr: float = 1.0) -> QCursor:
    """Build original PixPin crisp black-outlined white crosshair cursor (`PixUtils.dll` `0x18008b790`)."""
    scale = max(1.0, min(4.0, float(dpr)))
    half = int(scale * 11.0 + 0.5) | 1
    cached = _CAPTURE_CROSS_CURSOR_CACHE.get(half)
    if cached is not None:
        return cached
    size = half * 2 + 1
    pixmap = QPixmap(size, size)
    pixmap.fill(Qt.GlobalColor.transparent)
    painter = QPainter(pixmap)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, False)
    painter.setPen(
        QPen(QColor(0, 0, 0), 1.0, Qt.PenStyle.SolidLine, Qt.PenCapStyle.SquareCap, Qt.PenJoinStyle.MiterJoin)
    )
    painter.setBrush(QColor(255, 255, 255))
    a = float(half - 1)
    b = float(half + 1)
    end = float(half * 2)
    path = QPainterPath()
    path.moveTo(0.0, a)
    path.lineTo(a, a)
    path.lineTo(a, 0.0)
    path.lineTo(b, 0.0)
    path.lineTo(b, a)
    path.lineTo(end, a)
    path.lineTo(end, b)
    path.lineTo(b, b)
    path.lineTo(b, end)
    path.lineTo(a, end)
    path.lineTo(a, b)
    path.lineTo(0.0, b)
    path.closeSubpath()
    painter.drawPath(path)
    painter.end()
    cursor = QCursor(pixmap, half, half)
    _CAPTURE_CROSS_CURSOR_CACHE[half] = cursor
    return cursor


def build_pencil_cursor(cursor_type: int, pen_width: float, color: str | QColor) -> QCursor:
    """Build custom pencil QCursor for mode bitmask 1=Cross, 2=Circle, 3=Cross+Circle (REA 0x1401c9200)."""
    mode = int(cursor_type) if int(cursor_type) in (1, 2, 3) else 3
    w = max(1.0, float(pen_width))
    span = max(23, int(w + 22.0 + 0.5))
    pixmap = QPixmap(span, span)
    pixmap.fill(Qt.GlobalColor.transparent)
    cx = span * 0.5
    cy = span * 0.5
    fill = QColor(color) if not isinstance(color, QColor) else QColor(color)
    if not fill.isValid():
        fill = QColor(ANNOTATION_COLORS[0])
    contrast = (
        QColor(0x1E, 0x1E, 0x1E, 0x80)
        if fill.toHsl().lightnessF() > 0.75
        else QColor(0xFF, 0xFF, 0xFF, 0x80)
    )
    painter = QPainter(pixmap)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    if mode & 2:
        painter.setBrush(fill)
        painter.setPen(QPen(contrast, 1.0, Qt.PenStyle.SolidLine, Qt.PenCapStyle.SquareCap, Qt.PenJoinStyle.BevelJoin))
        painter.drawEllipse(QPointF(cx, cy), w * 0.5, w * 0.5)
    if mode & 1:
        painter.setBrush(Qt.BrushStyle.NoBrush)
        for line_w, line_col in ((5.0, contrast), (3.0, fill)):
            painter.setPen(
                QPen(line_col, line_w, Qt.PenStyle.SolidLine, Qt.PenCapStyle.FlatCap, Qt.PenJoinStyle.BevelJoin)
            )
            painter.drawLine(QPointF(cx, 0.0), QPointF(cx, 6.0))
            painter.drawLine(QPointF(0.0, cy), QPointF(6.0, cy))
            painter.drawLine(QPointF(cx, span - 6.0), QPointF(cx, float(span)))
            painter.drawLine(QPointF(span - 6.0, cy), QPointF(float(span), cy))
    painter.end()
    return QCursor(pixmap, -1, -1)


def resolve_broken_line_pen_styles(join_style: int, cap_style: int) -> tuple[Qt.PenCapStyle, Qt.PenJoinStyle]:
    """Map `Broken line/brokenLineJoinStyle` & `brokenLineCapStyle` to Qt pen styles (REA 0x140173fd0)."""
    join = Qt.PenJoinStyle.RoundJoin if int(join_style) == 1 else Qt.PenJoinStyle.MiterJoin
    cap = Qt.PenCapStyle.RoundCap if int(cap_style) == 1 else Qt.PenCapStyle.SquareCap
    return cap, join


def compute_rect_corner_control_points(
    rect: PixelRect,
    corner_radius: float = 0.0,
    *,
    dragging: bool = False,
    min_offset: float = 16.0,
) -> tuple[tuple[float, float], ...]:
    """Compute 4 inner corner handle positions for a rectangle (REA 0x14017ad30)."""
    min_dim = float(min(rect.width, rect.height))
    if min_dim * 0.5 < float(min_offset):
        return ()
    max_r = min_dim * 0.5
    clamped_r = max(0.0, min(float(corner_radius), max_r))
    offset = clamped_r if dragging else max(clamped_r, float(min_offset))
    offset = min(offset, max_r)
    x0 = float(rect.x)
    y0 = float(rect.y)
    w = float(rect.width)
    h = float(rect.height)
    return (
        (x0 + offset, y0 + offset),
        (x0 + w - offset, y0 + offset),
        (x0 + w - offset, y0 + h - offset),
        (x0 + offset, y0 + h - offset),
    )


def compute_dragged_corner_radius(rect: PixelRect, point: tuple[int, int]) -> float:
    """Compute clamped corner radius from a dragged corner handle position."""
    in_x = min(float(point[0] - rect.x), float((rect.x + rect.width) - point[0]))
    in_y = min(float(point[1] - rect.y), float((rect.y + rect.height) - point[1]))
    max_r = float(min(rect.width, rect.height)) * 0.5
    return float(max(0.0, min(max_r, min(in_x, in_y))))


def should_show_corner_control_points(
    display_mode: int,
    *,
    has_focus: bool,
    is_hovered: bool,
) -> bool:
    """Gate rounded-corner control point visibility (REA 0x14017b440)."""
    mode = int(display_mode)
    if not has_focus or mode == 0:
        return False
    if mode == 1:
        return True
    return mode == 2 and bool(is_hovered)


def paint_geometry_corner_handles(
    painter: QPainter,
    item: GeometryAnnotation | SpotlightAnnotation,
    display_mode: int,
    *,
    has_focus: bool,
    is_hovered: bool,
    dragging: bool = False,
    accent_color: str | QColor = "#3388ff",
    handle_diameter: float = 9.0,
    min_offset: float = 16.0,
) -> int:
    """Paint bullseye rounded-corner control points on overlay only, never on exported image (REA 0x140179dd0 & 0x1401915c0)."""
    if item.shape != "rect":
        return 0
    if not should_show_corner_control_points(display_mode, has_focus=has_focus, is_hovered=is_hovered):
        return 0
    pts = compute_rect_corner_control_points(
        item.rect,
        item.corner_radius,
        dragging=dragging,
        min_offset=min_offset,
    )
    if not pts:
        return 0
    accent = QColor(accent_color) if not isinstance(accent_color, QColor) else QColor(accent_color)
    outer_d = max(6.0, float(handle_diameter))
    inner_d = max(2.2, outer_d * 0.25)
    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    ring_pen = QPen(accent, 1.5)
    for cx, cy in pts:
        painter.setPen(ring_pen)
        painter.setBrush(QColor("#ffffff"))
        painter.drawEllipse(QRectF(cx - outer_d * 0.5, cy - outer_d * 0.5, outer_d, outer_d))
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(accent)
        painter.drawEllipse(QRectF(cx - inner_d * 0.5, cy - inner_d * 0.5, inner_d, inner_d))
    painter.restore()
    return len(pts)


def compute_arrow_mid_control_point(item: LineAnnotation) -> tuple[float, float]:
    """Return `MidCtrlPoint` of an arrow, defaulting to the segment midpoint (REA 0x1401646e0)."""
    if item.mid_control_point is not None:
        return (float(item.mid_control_point[0]), float(item.mid_control_point[1]))
    return (
        (float(item.start[0]) + float(item.end[0])) * 0.5,
        (float(item.start[1]) + float(item.end[1])) * 0.5,
    )


def _arrow_quadratic_control(start: QPointF, end: QPointF, mid: QPointF) -> QPointF:
    """Solve quadratic Bezier control point C so B(0.5) passes through `mid`."""
    return QPointF(
        2.0 * mid.x() - 0.5 * (start.x() + end.x()),
        2.0 * mid.y() - 0.5 * (start.y() + end.y()),
    )


def arrow_comment_rect(item: LineAnnotation) -> QRectF:
    """Compute bounding box for optional tail comment text on an arrow (REA 0x140188840)."""
    text = (item.comment or "").strip()
    if not text:
        return QRectF()
    font_px = max(13, int(item.stroke_width) * 3 + 6)
    font = annotation_font(font_px, bold=True)
    metrics = QFontMetricsF(font)
    lines = text.splitlines() or [text]
    w = max(metrics.horizontalAdvance(line) for line in lines) + 8.0
    h = max(1.0, len(lines) * metrics.height() + 4.0)
    sx, sy = float(item.start[0]), float(item.start[1])
    ex, ey = float(item.end[0]), float(item.end[1])
    dx, dy = sx - ex, sy - ey
    dist = math.hypot(dx, dy)
    if dist > 1.0:
        ux, uy = dx / dist, dy / dist
    else:
        ux, uy = -1.0, 0.0
    cx = sx + ux * (w * 0.5 + 8.0)
    cy = sy + uy * (h * 0.5 + 6.0)
    return QRectF(cx - w * 0.5, cy - h * 0.5, w, h)


def paint_arrow_curve_handle(
    painter: QPainter,
    item: LineAnnotation,
    *,
    disable_curve_point: bool,
    visible: bool,
    radius: float = 6.0,
) -> bool:
    """Paint the dual-ring arrow curve control point when enabled & focused/hovered (REA 0x140165250)."""
    if item.mode != "arrow" or disable_curve_point or not visible:
        return False
    mx, my = compute_arrow_mid_control_point(item)
    r = max(4.0, float(radius))
    center = QPointF(mx + 0.5, my + 0.5)
    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    painter.setPen(QPen(QColor(0, 0, 0, 210), 2.6))
    painter.setBrush(QColor(255, 255, 255, 140))
    painter.drawEllipse(center, r, r)
    painter.setPen(QPen(QColor("#ffffff"), 1.2))
    painter.setBrush(Qt.BrushStyle.NoBrush)
    painter.drawEllipse(center, r, r)
    painter.restore()
    return True


def paint_eraser_rect_handles(
    painter: QPainter,
    item: EraserRectAnnotation,
    *,
    re_editing_enabled: bool,
    visible: bool,
    dragging: bool = False,
    include_corner_handles: bool = False,
    accent_color: str | QColor = "#3388ff",
) -> int:
    """Paint dashed selection frame & resize handles (and optional rounded-corner bullseye handles) (REA 0x14017eea0 & 0x14017f170)."""
    if not re_editing_enabled or not visible:
        return 0
    accent = QColor(accent_color) if not isinstance(accent_color, QColor) else QColor(accent_color)
    box = QRectF(item.rect.x, item.rect.y, item.rect.width, item.rect.height)
    cr = max(0.0, min(float(item.corner_radius), box.width() * 0.5, box.height() * 0.5))
    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    painter.setPen(QPen(accent, 1.4, Qt.PenStyle.DashLine))
    painter.setBrush(Qt.BrushStyle.NoBrush)
    if cr > 0.0:
        painter.drawRoundedRect(box, cr, cr)
    else:
        painter.drawRect(box)
    hs = 7.0
    painter.setPen(QPen(accent, 1.4))
    painter.setBrush(QColor("#ffffff"))
    for hx, hy in (
        (box.left(), box.top()),
        (box.right(), box.top()),
        (box.right(), box.bottom()),
        (box.left(), box.bottom()),
    ):
        painter.drawRect(QRectF(hx - hs * 0.5, hy - hs * 0.5, hs, hs))
    corner_pts = (
        compute_rect_corner_control_points(
            item.rect,
            item.corner_radius,
            dragging=dragging,
            min_offset=12.0,
        )
        if include_corner_handles
        else ()
    )
    outer_d = 8.0
    inner_d = 2.4
    ring_pen = QPen(accent, 1.4)
    for cx, cy in corner_pts:
        painter.setPen(ring_pen)
        painter.setBrush(QColor("#ffffff"))
        painter.drawEllipse(QRectF(cx - outer_d * 0.5, cy - outer_d * 0.5, outer_d, outer_d))
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(accent)
        painter.drawEllipse(QRectF(cx - inner_d * 0.5, cy - inner_d * 0.5, inner_d, inner_d))
    painter.restore()
    return 4 + len(corner_pts)


def _stroked_path(path: QPainterPath, width: float) -> QPainterPath:
    stroker = QPainterPathStroker()
    stroker.setWidth(max(1.0, float(width)))
    stroker.setCapStyle(Qt.PenCapStyle.RoundCap)
    stroker.setJoinStyle(Qt.PenJoinStyle.RoundJoin)
    return stroker.createStroke(path)


def hit_test_annotation(item: AnnotationItem, point: tuple[int, int], radius: float = 8.0) -> bool:
    pt = QPointF(point[0] + 0.5, point[1] + 0.5)
    pad = max(2.0, float(radius))
    if isinstance(item, GeometryAnnotation):
        rect = QRectF(item.rect.x, item.rect.y, item.rect.width, item.rect.height)
        cr = max(0.0, min(float(item.corner_radius), rect.width() * 0.5, rect.height() * 0.5))
        if item.filled:
            expanded = rect.adjusted(-pad, -pad, pad, pad)
            if item.shape == "ellipse":
                path = QPainterPath()
                path.addEllipse(expanded)
                return path.contains(pt)
            if cr > 0.0:
                path = QPainterPath()
                path.addRoundedRect(expanded, cr + pad, cr + pad)
                return path.contains(pt)
            return expanded.contains(pt)
        path = QPainterPath()
        if item.shape == "ellipse":
            path.addEllipse(rect)
        elif cr > 0.0:
            path.addRoundedRect(rect, cr, cr)
        else:
            path.addRect(rect)
        return _stroked_path(path, item.stroke_width + pad * 2.0).contains(pt)
    if isinstance(item, StrokeAnnotation):
        path = _stroke_path(item)
        return _stroked_path(path, item.stroke_width + pad * 2.0).contains(pt)
    if isinstance(item, LineAnnotation):
        if item.mode == "arrow" and item.mid_control_point is not None:
            p0 = QPointF(item.start[0] + 0.5, item.start[1] + 0.5)
            p2 = QPointF(item.end[0] + 0.5, item.end[1] + 0.5)
            m = QPointF(item.mid_control_point[0] + 0.5, item.mid_control_point[1] + 0.5)
            ctrl = _arrow_quadratic_control(p0, p2, m)
            path = QPainterPath(p0)
            path.quadTo(ctrl, p2)
        else:
            pts = item.points if len(item.points) >= 2 else (item.start, item.end)
            path = _points_path(pts)
        if _stroked_path(path, max(item.stroke_width * 2.5, item.stroke_width + pad * 2.0)).contains(pt):
            return True
        c_rect = arrow_comment_rect(item)
        return not c_rect.isEmpty() and c_rect.adjusted(-pad, -pad, pad, pad).contains(pt)
    if isinstance(item, TextAnnotation):
        return text_bounding_rect(item).adjusted(-pad, -pad, pad, pad).contains(pt)
    if isinstance(item, SerialAnnotation):
        dx = pt.x() - (item.center[0] + 0.5)
        dy = pt.y() - (item.center[1] + 0.5)
        if math.hypot(dx, dy) <= item.radius + pad:
            return True
        if item.arrow_end is not None:
            seg = _points_path((item.center, item.arrow_end))
            factor = SERIAL_ARROW_SIZE_FACTORS.get(int(item.arrow_size_level), 0.4)
            aw = max(1.5, float(item.radius) * factor)
            return _stroked_path(seg, max(aw * 2.5, aw + pad * 2.0)).contains(pt)
        return False
    if isinstance(item, MosaicAnnotation):
        if item.shape in ("rect", "ellipse") and item.rect is not None:
            expanded = QRectF(item.rect.x, item.rect.y, item.rect.width, item.rect.height).adjusted(
                -pad, -pad, pad, pad
            )
            if item.shape == "ellipse":
                path = QPainterPath()
                path.addEllipse(expanded)
                return path.contains(pt)
            return expanded.contains(pt)
        path = _points_path(item.points)
        return _stroked_path(path, item.brush_width + pad * 2.0).contains(pt)
    if isinstance(item, AutoMosaicAnnotation):
        return any(
            QRectF(r.x, r.y, r.width, r.height).adjusted(-pad, -pad, pad, pad).contains(pt)
            for r in item.rects
        )
    if isinstance(item, EraserRectAnnotation):
        box = QRectF(item.rect.x, item.rect.y, item.rect.width, item.rect.height)
        cr = max(0.0, min(float(item.corner_radius), box.width() * 0.5, box.height() * 0.5))
        expanded = box.adjusted(-pad, -pad, pad, pad)
        if cr > 0.0:
            path = QPainterPath()
            path.addRoundedRect(expanded, cr + pad, cr + pad)
            return path.contains(pt)
        return expanded.contains(pt)
    if isinstance(item, SpotlightAnnotation):
        box = QRectF(item.rect.x, item.rect.y, item.rect.width, item.rect.height)
        cr = max(0.0, min(float(item.corner_radius), box.width() * 0.5, box.height() * 0.5))
        expanded = box.adjusted(-pad, -pad, pad, pad)
        if item.shape == "ellipse":
            path = QPainterPath()
            path.addEllipse(expanded)
            return path.contains(pt)
        if cr > 0.0:
            path = QPainterPath()
            path.addRoundedRect(expanded, cr + pad, cr + pad)
            return path.contains(pt)
        return expanded.contains(pt)
    return False


def can_secondary_edit_annotation(
    mode: int,
    item: AnnotationItem,
    *,
    is_current_unblurred: bool = False,
) -> bool:
    """Evaluate `MarkSecondaryEditing` (`0x14062c540`) gate for an existing annotation item.

    Grounded in REA `0x14017d520` / `0x140186190` / `0x1401a3360` / `0x1401caee0` / `0x1401cf2b0`:
    - `2` (Completely Disable): clears focus immediately on finish; no secondary editing at all.
    - `0` (Disable): keeps focus while newly created & unblurred; once blurred, locked.
    - `4` (Only Text Annotation Available): once blurred, only `TextAnnotation` remains editable.
    - `1` (Enable, default): all items remain re-selectable and editable after losing focus.
    """
    if isinstance(item, (WatermarkAnnotation, AutoMosaicAnnotation, EraserRectAnnotation)):
        return False
    m = int(mode)
    if m == 2:
        return False
    if is_current_unblurred:
        return m in (0, 1, 4)
    if m == 1:
        return True
    if m == 4:
        return isinstance(item, TextAnnotation)
    return False


BOX_RESIZE_HANDLE_ORDER: tuple[str, ...] = ("nw", "ne", "se", "sw", "n", "w", "e", "s")


def _extract_editable_box_rect(item: AnnotationItem) -> PixelRect | None:
    if isinstance(item, (GeometryAnnotation, SpotlightAnnotation)):
        return item.rect
    if isinstance(item, MosaicAnnotation) and item.shape in ("rect", "ellipse") and item.rect is not None:
        return item.rect
    return None


def compute_box_resize_handles(rect: PixelRect) -> dict[str, tuple[float, float]]:
    """Compute 8 border resize control points matching `EditRectBase::updateControlPoints` (`0x140179ef0`)."""
    x0 = float(rect.x)
    y0 = float(rect.y)
    x1 = float(rect.x + rect.width)
    y1 = float(rect.y + rect.height)
    mx = (x0 + x1) * 0.5
    my = (y0 + y1) * 0.5
    return {
        "nw": (x0, y0),
        "ne": (x1, y0),
        "se": (x1, y1),
        "sw": (x0, y1),
        "n": (mx, y0),
        "w": (x0, my),
        "e": (x1, my),
        "s": (mx, y1),
    }


def cursor_for_secondary_handle(handle: str | None) -> Qt.CursorShape | None:
    if handle is None:
        return None
    mapping = {
        "nw": Qt.CursorShape.SizeFDiagCursor,
        "se": Qt.CursorShape.SizeFDiagCursor,
        "ne": Qt.CursorShape.SizeBDiagCursor,
        "sw": Qt.CursorShape.SizeBDiagCursor,
        "n": Qt.CursorShape.SizeVerCursor,
        "s": Qt.CursorShape.SizeVerCursor,
        "w": Qt.CursorShape.SizeHorCursor,
        "e": Qt.CursorShape.SizeHorCursor,
        "move": Qt.CursorShape.SizeAllCursor,
    }
    if handle in mapping:
        return mapping[handle]
    if handle in ("start", "end", "arrow_end") or handle.startswith("v"):
        return Qt.CursorShape.CrossCursor
    return Qt.CursorShape.PointingHandCursor


def hit_test_secondary_edit_handle(
    item: AnnotationItem,
    point: tuple[int, int],
    *,
    include_handles: bool = True,
    radius: float = 8.0,
) -> str | None:
    """Hit-test resize/vertex handles (when `include_handles=True`) or `'move'` body on `item`."""
    if isinstance(item, (WatermarkAnnotation, AutoMosaicAnnotation, EraserRectAnnotation)):
        return None
    px, py = float(point[0]), float(point[1])
    pad = max(4.0, float(radius))

    box_rect = _extract_editable_box_rect(item)
    if box_rect is not None:
        if include_handles:
            for key, (hx, hy) in compute_box_resize_handles(box_rect).items():
                if math.hypot(px - hx, py - hy) <= pad:
                    return key
        if hit_test_annotation(item, point, radius=pad):
            return "move"
        return None

    if isinstance(item, LineAnnotation):
        if include_handles:
            if item.mode == "polyline" and len(item.points) >= 2:
                for v_idx, (vx, vy) in enumerate(item.points):
                    if math.hypot(px - vx, py - vy) <= pad:
                        return f"v{v_idx}"
            else:
                if math.hypot(px - item.start[0], py - item.start[1]) <= pad:
                    return "start"
                if math.hypot(px - item.end[0], py - item.end[1]) <= pad:
                    return "end"
        if hit_test_annotation(item, point, radius=pad):
            return "move"
        return None

    if isinstance(item, SerialAnnotation):
        if include_handles and item.arrow_end is not None:
            if math.hypot(px - item.arrow_end[0], py - item.arrow_end[1]) <= pad:
                return "arrow_end"
        if hit_test_annotation(item, point, radius=pad):
            return "move"
        return None

    if hit_test_annotation(item, point, radius=pad):
        return "move"
    return None


def _clamp_delta_for_bounds(
    min_x: float,
    min_y: float,
    max_x: float,
    max_y: float,
    dx: int,
    dy: int,
    canvas: PixelRect | None,
) -> tuple[int, int]:
    if canvas is None:
        return dx, dy
    clamped_dx = max(int(math.ceil(canvas.x - min_x)), min(dx, int(math.floor((canvas.right - 1) - max_x))))
    clamped_dy = max(int(math.ceil(canvas.y - min_y)), min(dy, int(math.floor((canvas.bottom - 1) - max_y))))
    if clamped_dx > dx and (max_x - min_x) >= canvas.width:
        clamped_dx = 0
    if clamped_dy > dy and (max_y - min_y) >= canvas.height:
        clamped_dy = 0
    return clamped_dx, clamped_dy


def _resize_pixel_rect(
    orig: PixelRect,
    handle: str,
    current_point: tuple[int, int],
    canvas: PixelRect | None,
    *,
    shift_down: bool = False,
) -> PixelRect:
    pt = clamp_point_to_selection(current_point, canvas) if canvas is not None else (int(current_point[0]), int(current_point[1]))
    left = orig.x
    top = orig.y
    right = orig.x + orig.width
    bottom = orig.y + orig.height

    if "w" in handle:
        left = pt[0]
    if "e" in handle:
        right = pt[0]
    if "n" in handle:
        top = pt[1]
    if "s" in handle:
        bottom = pt[1]

    if shift_down and handle in ("nw", "ne", "se", "sw"):
        ax = (orig.x + orig.width) if "w" in handle else orig.x
        ay = (orig.y + orig.height) if "n" in handle else orig.y
        dx = pt[0] - ax
        dy = pt[1] - ay
        span = max(2, max(abs(dx), abs(dy)))
        sx = -1 if (dx < 0 or (dx == 0 and "w" in handle)) else 1
        sy = -1 if (dy < 0 or (dy == 0 and "n" in handle)) else 1
        nx = ax + sx * span
        ny = ay + sy * span
        if canvas is not None:
            nx = max(canvas.x, min(canvas.right, nx))
            ny = max(canvas.y, min(canvas.bottom, ny))
        left, right = sorted((ax, nx))
        top, bottom = sorted((ay, ny))
    else:
        left, right = sorted((left, right))
        top, bottom = sorted((top, bottom))

    width = max(2, right - left)
    height = max(2, bottom - top)
    if canvas is not None:
        if left + width > canvas.right:
            left = max(canvas.x, canvas.right - width)
            width = max(1, min(width, canvas.width))
        if top + height > canvas.bottom:
            top = max(canvas.y, canvas.bottom - height)
            height = max(1, min(height, canvas.height))
    return PixelRect(int(left), int(top), int(width), int(height))


def apply_secondary_edit_drag(
    item: AnnotationItem,
    handle: str,
    start_point: tuple[int, int],
    current_point: tuple[int, int],
    canvas: PixelRect | None = None,
    *,
    shift_down: bool = False,
) -> AnnotationItem:
    """Pure geometric transform for secondary-editing handles & body drag (`0x140179ef0` / `0x140185d40`)."""
    dx = int(current_point[0] - start_point[0])
    dy = int(current_point[1] - start_point[1])

    box_rect = _extract_editable_box_rect(item)
    if box_rect is not None:
        if handle == "move":
            nx = box_rect.x + dx
            ny = box_rect.y + dy
            if canvas is not None:
                nx = max(canvas.x, min(nx, max(canvas.x, canvas.right - box_rect.width)))
                ny = max(canvas.y, min(ny, max(canvas.y, canvas.bottom - box_rect.height)))
            new_rect = PixelRect(nx, ny, box_rect.width, box_rect.height)
        elif handle in BOX_RESIZE_HANDLE_ORDER:
            new_rect = _resize_pixel_rect(box_rect, handle, current_point, canvas, shift_down=shift_down)
        else:
            return item
        return replace(item, rect=new_rect)  # type: ignore[arg-type]

    if isinstance(item, LineAnnotation):
        pt = clamp_point_to_selection(current_point, canvas) if canvas is not None else (int(current_point[0]), int(current_point[1]))
        if handle == "move":
            pts = item.points if len(item.points) >= 2 else (item.start, item.end)
            xs = [p[0] for p in pts]
            ys = [p[1] for p in pts]
            if item.mid_control_point is not None:
                xs.append(item.mid_control_point[0])
                ys.append(item.mid_control_point[1])
            cdx, cdy = _clamp_delta_for_bounds(min(xs), min(ys), max(xs), max(ys), dx, dy, canvas)
            new_start = (item.start[0] + cdx, item.start[1] + cdy)
            new_end = (item.end[0] + cdx, item.end[1] + cdy)
            new_pts = tuple((p[0] + cdx, p[1] + cdy) for p in item.points) if item.points else ()
            new_mid = (
                (item.mid_control_point[0] + cdx, item.mid_control_point[1] + cdy)
                if item.mid_control_point is not None
                else None
            )
            return replace(item, start=new_start, end=new_end, points=new_pts, mid_control_point=new_mid)
        if handle == "start":
            target = snap_point_to_angle_step(item.end, pt, 45.0, canvas) if shift_down else pt
            return replace(item, start=target)
        if handle == "end":
            target = snap_point_to_angle_step(item.start, pt, 45.0, canvas) if shift_down else pt
            return replace(item, end=target)
        if handle.startswith("v") and len(item.points) >= 2:
            try:
                v_idx = int(handle[1:])
            except ValueError:
                return item
            if 0 <= v_idx < len(item.points):
                pts_list = list(item.points)
                pts_list[v_idx] = pt
                return replace(item, start=pts_list[0], end=pts_list[-1], points=tuple(pts_list))
        return item

    if isinstance(item, SerialAnnotation):
        pt = clamp_point_to_selection(current_point, canvas) if canvas is not None else (int(current_point[0]), int(current_point[1]))
        if handle == "arrow_end":
            target = snap_point_to_angle_step(item.center, pt, 45.0, canvas) if shift_down else pt
            if math.hypot(target[0] - item.center[0], target[1] - item.center[1]) <= max(3.0, float(item.radius) * 0.6):
                return replace(item, arrow_end=None)
            return replace(item, arrow_end=target)
        if handle == "move":
            xs = [item.center[0] - item.radius, item.center[0] + item.radius]
            ys = [item.center[1] - item.radius, item.center[1] + item.radius]
            if item.arrow_end is not None:
                xs.append(item.arrow_end[0])
                ys.append(item.arrow_end[1])
            cdx, cdy = _clamp_delta_for_bounds(min(xs), min(ys), max(xs), max(ys), dx, dy, canvas)
            new_center = (item.center[0] + cdx, item.center[1] + cdy)
            new_arrow = (item.arrow_end[0] + cdx, item.arrow_end[1] + cdy) if item.arrow_end is not None else None
            return replace(item, center=new_center, arrow_end=new_arrow)
        return item

    if isinstance(item, (StrokeAnnotation, MosaicAnnotation)):
        if handle == "move" and item.points:
            xs = [p[0] for p in item.points]
            ys = [p[1] for p in item.points]
            cdx, cdy = _clamp_delta_for_bounds(min(xs), min(ys), max(xs), max(ys), dx, dy, canvas)
            return replace(item, points=tuple((p[0] + cdx, p[1] + cdy) for p in item.points))
        return item

    if isinstance(item, TextAnnotation):
        if handle == "move":
            box = text_bounding_rect(item)
            cdx, cdy = _clamp_delta_for_bounds(box.left(), box.top(), box.right(), box.bottom(), dx, dy, canvas)
            new_pos = (item.pos[0] + cdx, item.pos[1] + cdy)
            new_max_w = (
                max(16, canvas.right - new_pos[0] - 4)
                if (item.wrap_mode in (3, 4) and canvas is not None and item.max_width > 0)
                else item.max_width
            )
            return replace(item, pos=new_pos, max_width=new_max_w)
        return item

    return item


def paint_focused_annotation_handles(
    painter: QPainter,
    item: AnnotationItem,
    *,
    accent_color: str | QColor = "#3388ff",
    scale: float = 1.0,
) -> int:
    """Paint dashed focus frame & square/endpoint handles on overlay only (`0x140179ef0` / `0x140185d40`)."""
    if isinstance(item, (WatermarkAnnotation, AutoMosaicAnnotation, EraserRectAnnotation)):
        return 0
    accent = QColor(accent_color) if not isinstance(accent_color, QColor) else QColor(accent_color)
    if not accent.isValid():
        accent = QColor("#3388ff")
    s = max(0.6, float(scale))
    hs = max(6.0, 7.0 * s)
    pen_w = max(1.0, 1.3 * s)

    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    dash_pen = QPen(accent, pen_w, Qt.PenStyle.DashLine)
    handle_pen = QPen(accent, pen_w)

    count = 0
    box_rect = _extract_editable_box_rect(item)
    if box_rect is not None:
        box = QRectF(box_rect.x, box_rect.y, box_rect.width, box_rect.height)
        painter.setPen(dash_pen)
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawRect(box)
        painter.setPen(handle_pen)
        painter.setBrush(QColor("#ffffff"))
        for hx, hy in compute_box_resize_handles(box_rect).values():
            painter.drawRect(QRectF(hx - hs * 0.5, hy - hs * 0.5, hs, hs))
            count += 1
        painter.restore()
        return count

    if isinstance(item, LineAnnotation):
        pts = item.points if (item.mode == "polyline" and len(item.points) >= 2) else (item.start, item.end)
        painter.setPen(handle_pen)
        painter.setBrush(QColor("#ffffff"))
        for vx, vy in pts:
            painter.drawRect(QRectF(vx + 0.5 - hs * 0.5, vy + 0.5 - hs * 0.5, hs, hs))
            count += 1
        painter.restore()
        return count

    if isinstance(item, SerialAnnotation):
        r = float(item.radius) + 3.0 * s
        cx, cy = item.center[0] + 0.5, item.center[1] + 0.5
        painter.setPen(dash_pen)
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawEllipse(QPointF(cx, cy), r, r)
        count = 1
        if item.arrow_end is not None:
            ax, ay = item.arrow_end[0] + 0.5, item.arrow_end[1] + 0.5
            painter.setPen(handle_pen)
            painter.setBrush(QColor("#ffffff"))
            painter.drawRect(QRectF(ax - hs * 0.5, ay - hs * 0.5, hs, hs))
            count += 1
        painter.restore()
        return count

    if isinstance(item, TextAnnotation):
        tbox = text_bounding_rect(item).adjusted(-2.0, -2.0, 2.0, 2.0)
        painter.setPen(dash_pen)
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawRect(tbox)
        painter.restore()
        return 1

    if isinstance(item, (StrokeAnnotation, MosaicAnnotation)) and item.points:
        xs = [p[0] for p in item.points]
        ys = [p[1] for p in item.points]
        pad = (item.stroke_width if isinstance(item, StrokeAnnotation) else item.brush_width) * 0.5 + 3.0
        sbox = QRectF(min(xs) - pad, min(ys) - pad, (max(xs) - min(xs)) + pad * 2.0, (max(ys) - min(ys)) + pad * 2.0)
        painter.setPen(dash_pen)
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawRect(sbox)
        painter.restore()
        return 1

    painter.restore()
    return 0


def _nearest_index(choices: Sequence[int], target: int) -> int:
    return min(range(len(choices)), key=lambda idx: abs(int(choices[idx]) - int(target)))


def sync_style_from_annotation(style: AnnotationStyle, item: AnnotationItem) -> tuple[str | None, AnnotationStyle]:
    """Reflect a focused annotation's visual properties into `(slot, AnnotationStyle)` (`0x1401caee0`)."""
    if isinstance(item, GeometryAnnotation):
        idx = _nearest_index(STROKE_WIDTHS, item.stroke_width)
        return (
            "geometry",
            replace(
                style,
                color=item.color,
                size_index=idx,
                geometry_shape=item.shape,
                geometry_filled=item.filled,
            ).normalized(),
        )
    if isinstance(item, LineAnnotation):
        idx = _nearest_index(STROKE_WIDTHS, item.stroke_width)
        return (
            "arrow",
            replace(style, color=item.color, size_index=idx, arrow_mode=item.mode).normalized(),
        )
    if isinstance(item, StrokeAnnotation):
        widths = MARKER_WIDTHS if item.mode == "marker" else STROKE_WIDTHS
        idx = _nearest_index(widths, item.stroke_width)
        base_w = widths[idx]
        extra = max(0, int(item.stroke_width) - base_w)
        return (
            "pencil",
            replace(
                style,
                color=item.color,
                size_index=idx,
                pencil_mode=item.mode,
                pencil_extra_width=extra,
            ).normalized(),
        )
    if isinstance(item, TextAnnotation):
        idx = _nearest_index(FONT_SIZES, item.font_size)
        return (
            "text",
            replace(
                style,
                color=item.color,
                size_index=idx,
                text_mode="text",
                text_font_family=item.font_family,
                text_custom_size=int(item.font_size),
                text_bold=item.bold,
                text_italic=item.italic,
                text_outline=item.outline,
                text_outline_color=item.outline_color,
                text_background=item.background,
                text_background_color=item.background_color,
            ).normalized(),
        )
    if isinstance(item, SerialAnnotation):
        idx = _nearest_index(SERIAL_RADII, item.radius)
        return ("serial", replace(style, color=item.color, size_index=idx).normalized())
    if isinstance(item, MosaicAnnotation):
        idx = _nearest_index(MOSAIC_STRENGTHS, item.strength)
        draw_m = item.shape if item.shape in ("rect", "ellipse", "brush") else "rect"
        return (
            "mosaic",
            replace(style, size_index=idx, mosaic_mode=item.mode, mosaic_draw_mode=draw_m).normalized(),
        )
    if isinstance(item, SpotlightAnnotation):
        idx = _nearest_index(STROKE_WIDTHS, item.stroke_width)
        return (
            "spotlight",
            replace(
                style,
                color=item.color,
                size_index=idx,
                spotlight_mode=item.mode,
                spotlight_shape=item.shape,
                spotlight_magnification=item.magnification,
                spotlight_shadow=item.show_shadow,
                spotlight_erase_mark=item.erase_mark,
                spotlight_round_radius=item.corner_radius,
            ).normalized(),
        )
    return (None, style)


def apply_style_to_annotation(
    item: AnnotationItem,
    prev_style: AnnotationStyle,
    new_style: AnnotationStyle,
    *,
    max_pencil_width: int = 50,
) -> AnnotationItem:
    """Apply changed fields from `AnnotationSubBar` onto a focused `AnnotationItem` (`0x1401caee0`)."""
    if isinstance(item, GeometryAnnotation):
        color = new_style.color if new_style.color != prev_style.color else item.color
        sw = new_style.stroke_width if new_style.size_index != prev_style.size_index else item.stroke_width
        filled = new_style.geometry_filled if new_style.geometry_filled != prev_style.geometry_filled else item.filled
        shape = new_style.geometry_shape if new_style.geometry_shape != prev_style.geometry_shape else item.shape
        return replace(item, color=color, stroke_width=sw, filled=filled, shape=shape)
    if isinstance(item, LineAnnotation):
        color = new_style.color if new_style.color != prev_style.color else item.color
        sw = new_style.stroke_width if new_style.size_index != prev_style.size_index else item.stroke_width
        return replace(item, color=color, stroke_width=sw)
    if isinstance(item, StrokeAnnotation):
        color = new_style.color if new_style.color != prev_style.color else item.color
        if new_style.size_index != prev_style.size_index or new_style.pencil_extra_width != prev_style.pencil_extra_width:
            probe = replace(new_style, pencil_mode=item.mode)
            sw = probe.effective_pencil_width(max_pencil_width)
        else:
            sw = item.stroke_width
        return replace(item, color=color, stroke_width=sw)
    if isinstance(item, TextAnnotation):
        color = new_style.color if new_style.color != prev_style.color else item.color
        fs = (
            new_style.font_size
            if (new_style.font_size != prev_style.font_size or new_style.size_index != prev_style.size_index)
            else item.font_size
        )
        fam = (
            new_style.text_font_family
            if new_style.text_font_family != prev_style.text_font_family
            else item.font_family
        )
        bold = new_style.text_bold if new_style.text_bold != prev_style.text_bold else item.bold
        italic = new_style.text_italic if new_style.text_italic != prev_style.text_italic else item.italic
        outline = new_style.text_outline if new_style.text_outline != prev_style.text_outline else item.outline
        ol_col = (
            new_style.text_outline_color
            if new_style.text_outline_color != prev_style.text_outline_color
            else item.outline_color
        )
        bg = new_style.text_background if new_style.text_background != prev_style.text_background else item.background
        bg_col = (
            new_style.text_background_color
            if new_style.text_background_color != prev_style.text_background_color
            else item.background_color
        )
        return replace(
            item,
            color=color,
            font_size=fs,
            font_family=fam,
            bold=bold,
            italic=italic,
            outline=outline,
            outline_color=ol_col,
            background=bg,
            background_color=bg_col,
        )
    if isinstance(item, SerialAnnotation):
        color = new_style.color if new_style.color != prev_style.color else item.color
        rad = new_style.serial_radius if new_style.size_index != prev_style.size_index else item.radius
        return replace(item, color=color, radius=rad)
    if isinstance(item, MosaicAnnotation):
        mode = new_style.mosaic_mode if new_style.mosaic_mode != prev_style.mosaic_mode else item.mode
        strength = new_style.mosaic_strength if new_style.size_index != prev_style.size_index else item.strength
        bw = new_style.mosaic_brush_width if new_style.size_index != prev_style.size_index else item.brush_width
        return replace(item, mode=mode, strength=strength, brush_width=bw)
    if isinstance(item, SpotlightAnnotation):
        color = new_style.color if new_style.color != prev_style.color else item.color
        sw = new_style.stroke_width if new_style.size_index != prev_style.size_index else item.stroke_width
        mode = new_style.spotlight_mode if new_style.spotlight_mode != prev_style.spotlight_mode else item.mode
        shape = new_style.spotlight_shape if new_style.spotlight_shape != prev_style.spotlight_shape else item.shape
        mag = (
            new_style.spotlight_magnification
            if new_style.spotlight_magnification != prev_style.spotlight_magnification
            else item.magnification
        )
        shd = new_style.spotlight_shadow if new_style.spotlight_shadow != prev_style.spotlight_shadow else item.show_shadow
        emk = (
            new_style.spotlight_erase_mark
            if new_style.spotlight_erase_mark != prev_style.spotlight_erase_mark
            else item.erase_mark
        )
        rr = (
            new_style.spotlight_round_radius
            if new_style.spotlight_round_radius != prev_style.spotlight_round_radius
            else item.corner_radius
        )
        return replace(
            item,
            color=color,
            stroke_width=sw,
            mode=mode,
            shape=shape,
            magnification=mag,
            show_shadow=shd,
            erase_mark=emk,
            corner_radius=rr,
        )
    return item


def delete_annotation_at_index(
    items: Sequence[AnnotationItem],
    index: int,
    *,
    auto_update_serial: bool = True,
) -> tuple[AnnotationItem, ...]:
    """Delete item at `index` and optionally shift subsequent `SerialAnnotation` numbers down."""
    if index < 0 or index >= len(items):
        return tuple(items)
    target = items[index]
    remaining = list(items[:index]) + list(items[index + 1 :])
    if isinstance(target, SerialAnnotation) and auto_update_serial:
        deleted_num = target.number
        remaining = [
            replace(it, number=it.number - 1)
            if isinstance(it, SerialAnnotation) and it.number > deleted_num
            else it
            for it in remaining
        ]
    return tuple(remaining)


class AnnotationStack:
    """Immutable snapshot undo/redo stack with undoable clear_all and auto-numbering serial badges."""

    def __init__(self) -> None:
        self._snapshots: list[tuple[AnnotationItem, ...]] = [()]
        self._cursor: int = 0

    @property
    def items(self) -> tuple[AnnotationItem, ...]:
        return self._snapshots[self._cursor]

    @property
    def can_undo(self) -> bool:
        return self._cursor > 0

    @property
    def can_redo(self) -> bool:
        return self._cursor < len(self._snapshots) - 1

    def __len__(self) -> int:
        return len(self.items)

    def next_serial_number(
        self,
        extra_items: Iterable[AnnotationItem] = (),
        *,
        start_from_zero: bool = False,
        global_floor: int | None = None,
    ) -> int:
        base = 0 if start_from_zero else 1
        candidate = max(base, int(global_floor)) if global_floor is not None else base
        for item in (*self.items, *extra_items):
            if isinstance(item, SerialAnnotation) and item.number >= candidate:
                candidate = item.number + 1
        return candidate

    def commit_snapshot(self, new_items: Iterable[AnnotationItem]) -> bool:
        snapshot = tuple(new_items)
        if snapshot == self.items:
            return False
        del self._snapshots[self._cursor + 1 :]
        self._snapshots.append(snapshot)
        self._cursor = len(self._snapshots) - 1
        return True

    def add(self, item: AnnotationItem) -> bool:
        return self.commit_snapshot(self.items + (item,))

    def erase_at(
        self,
        point: tuple[int, int],
        radius: float = 10.0,
        *,
        auto_update_serial: bool = True,
    ) -> bool:
        remaining = erase_items_at(self.items, point, radius, auto_update_serial=auto_update_serial)
        return self.commit_snapshot(remaining)

    def clear_all(self) -> bool:
        if not self.items:
            return False
        return self.commit_snapshot(())

    def undo(self) -> bool:
        if not self.can_undo:
            return False
        self._cursor -= 1
        return True

    def redo(self) -> bool:
        if not self.can_redo:
            return False
        self._cursor += 1
        return True

    def reset(self) -> None:
        self._snapshots = [()]
        self._cursor = 0


def build_mosaic_source(clean_selection_image: QImage, mode: str, strength: int) -> QImage:
    """Create a real pixelated or smooth-blurred mosaic image from the clean selection pixels."""
    width = max(1, clean_selection_image.width())
    height = max(1, clean_selection_image.height())
    block = max(2, int(strength))
    if width == 1 and height == 1:
        return clean_selection_image.copy()
    if mode == "blur":
        down_w = max(1, round(width / max(2.0, block * 0.75)))
        down_h = max(1, round(height / max(2.0, block * 0.75)))
        mid_w = max(1, round((width + down_w) * 0.5))
        mid_h = max(1, round((height + down_h) * 0.5))
        small = clean_selection_image.scaled(
            down_w, down_h, Qt.AspectRatioMode.IgnoreAspectRatio, Qt.TransformationMode.SmoothTransformation
        )
        mid = small.scaled(
            mid_w, mid_h, Qt.AspectRatioMode.IgnoreAspectRatio, Qt.TransformationMode.SmoothTransformation
        )
        return mid.scaled(
            width, height, Qt.AspectRatioMode.IgnoreAspectRatio, Qt.TransformationMode.SmoothTransformation
        )
    down_w = max(1, (width + block - 1) // block)
    down_h = max(1, (height + block - 1) // block)
    small = clean_selection_image.scaled(
        down_w, down_h, Qt.AspectRatioMode.IgnoreAspectRatio, Qt.TransformationMode.SmoothTransformation
    )
    return small.scaled(
        width, height, Qt.AspectRatioMode.IgnoreAspectRatio, Qt.TransformationMode.FastTransformation
    )


def _draw_arrow(painter: QPainter, item: LineAnnotation) -> None:
    color = QColor(item.color)
    cap, join = resolve_broken_line_pen_styles(item.join_style, item.cap_style)
    if item.mode == "polyline" or len(item.points) >= 2:
        pts = item.points if len(item.points) >= 2 else (item.start, item.end)
        pen = QPen(color, item.stroke_width, Qt.PenStyle.SolidLine, cap, join)
        if join == Qt.PenJoinStyle.MiterJoin:
            pen.setMiterLimit(4.0)
        painter.setPen(pen)
        painter.setBrush(Qt.BrushStyle.NoBrush)
        if len(pts) == 1 or all(p == pts[0] for p in pts):
            p0 = QPointF(pts[0][0] + 0.5, pts[0][1] + 0.5)
            painter.drawPoint(p0)
        else:
            painter.drawPath(_points_path(pts))
        return
    start = QPointF(item.start[0] + 0.5, item.start[1] + 0.5)
    end = QPointF(item.end[0] + 0.5, item.end[1] + 0.5)
    dx = end.x() - start.x()
    dy = end.y() - start.y()
    length = math.hypot(dx, dy)
    if item.mode == "line" or length < 2.0:
        pen = QPen(color, item.stroke_width, Qt.PenStyle.SolidLine, cap, join)
        painter.setPen(pen)
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawLine(start, end)
        return
    ux, uy = dx / length, dy / length
    head_len = min(length * 0.75, max(12.0, item.stroke_width * 3.8))
    head_half_w = max(4.8, item.stroke_width * 1.55)
    pen = QPen(color, item.stroke_width, Qt.PenStyle.SolidLine, cap, join)
    painter.setPen(pen)
    painter.setBrush(Qt.BrushStyle.NoBrush)
    if item.mid_control_point is not None:
        mid = QPointF(item.mid_control_point[0] + 0.5, item.mid_control_point[1] + 0.5)
        ctrl_full = _arrow_quadratic_control(start, end, mid)
        tdx = end.x() - ctrl_full.x()
        tdy = end.y() - ctrl_full.y()
        tlen = math.hypot(tdx, tdy)
        if tlen > 0.5:
            ux, uy = tdx / tlen, tdy / tlen
        shaft_end = QPointF(end.x() - ux * (head_len * 0.72), end.y() - uy * (head_len * 0.72))
        shaft_ctrl = _arrow_quadratic_control(start, shaft_end, mid)
        curve = QPainterPath(start)
        curve.quadTo(shaft_ctrl, shaft_end)
        painter.drawPath(curve)
    else:
        shaft_end = QPointF(end.x() - ux * (head_len * 0.72), end.y() - uy * (head_len * 0.72))
        painter.drawLine(start, shaft_end)
    px, py = -uy, ux
    left = QPointF(end.x() - ux * head_len + px * head_half_w, end.y() - uy * head_len + py * head_half_w)
    notch = QPointF(end.x() - ux * (head_len * 0.78), end.y() - uy * (head_len * 0.78))
    right = QPointF(end.x() - ux * head_len - px * head_half_w, end.y() - uy * head_len - py * head_half_w)
    painter.setPen(Qt.PenStyle.NoPen)
    painter.setBrush(color)
    painter.drawPolygon(QPolygonF([end, left, notch, right]))
    if (item.comment or "").strip():
        c_rect = arrow_comment_rect(item)
        if not c_rect.isEmpty():
            font_px = max(13, int(item.stroke_width) * 3 + 6)
            font = annotation_font(font_px, bold=True)
            painter.setFont(font)
            painter.setPen(color)
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawText(c_rect, Qt.AlignmentFlag.AlignCenter, item.comment.strip())


def _draw_serial_arrow(painter: QPainter, item: SerialAnnotation, fill_color: QColor) -> None:
    """Render pull-out pointer or scaled arrow from serial badge (REA 0x14019c590: 0=0.5, 1=0.4, 2=0.3)."""
    if item.arrow_end is None:
        return
    cx, cy = item.center[0] + 0.5, item.center[1] + 0.5
    tx, ty = item.arrow_end[0] + 0.5, item.arrow_end[1] + 0.5
    dx = tx - cx
    dy = ty - cy
    dist = math.hypot(dx, dy)
    r = float(item.radius)
    if dist <= max(0.1, r + 1.0):
        return
    ux, uy = dx / dist, dy / dist
    px, py = -uy, ux
    if dist <= 2.0 * r:
        base_half = min(r * 0.62, max(3.2, r * 0.44))
        base_dist = max(0.0, r * 0.72)
        b_left = QPointF(cx + ux * base_dist + px * base_half, cy + uy * base_dist + py * base_half)
        b_right = QPointF(cx + ux * base_dist - px * base_half, cy + uy * base_dist - py * base_half)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(fill_color)
        painter.drawPolygon(QPolygonF([QPointF(tx, ty), b_left, b_right]))
        return
    factor = SERIAL_ARROW_SIZE_FACTORS.get(int(item.arrow_size_level), 0.4)
    arrow_w = max(1.5, r * factor)
    start_dist = r + arrow_w * 1.5
    if start_dist >= dist - 2.0:
        start_dist = r + 1.0
    sx = cx + ux * start_dist
    sy = cy + uy * start_dist
    seg_len = max(1.0, dist - start_dist)
    head_len = min(seg_len * 0.82, max(6.5, arrow_w * 3.5))
    head_half_w = max(3.0, arrow_w * 1.55)
    shaft_end = QPointF(tx - ux * (head_len * 0.72), ty - uy * (head_len * 0.72))
    painter.setPen(
        QPen(fill_color, arrow_w, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
    )
    painter.setBrush(Qt.BrushStyle.NoBrush)
    painter.drawLine(QPointF(sx, sy), shaft_end)
    left = QPointF(tx - ux * head_len + px * head_half_w, ty - uy * head_len + py * head_half_w)
    notch = QPointF(tx - ux * (head_len * 0.78), ty - uy * (head_len * 0.78))
    right = QPointF(tx - ux * head_len - px * head_half_w, ty - uy * head_len - py * head_half_w)
    painter.setPen(Qt.PenStyle.NoPen)
    painter.setBrush(fill_color)
    painter.drawPolygon(QPolygonF([QPointF(tx, ty), left, notch, right]))


_SPOTLIGHT_SAMPLE_CACHE: "OrderedDict[tuple[object, ...], QImage]" = OrderedDict()
_SPOTLIGHT_SAMPLE_CACHE_MAX = 6


def _build_spotlight_sample_image(
    base_image: QImage | None,
    selection: PixelRect,
    prior_items: Sequence[AnnotationItem],
    mosaic_provider=None,
    *,
    erase_mark: bool = False,
) -> QImage | None:
    """Build cached physical-pixel sample image for `SpotlightAnnotation` honoring `EraserMark` (`0x1401915c0`)."""
    if base_image is None or base_image.isNull():
        return None
    filtered_prior = () if erase_mark else tuple(it for it in prior_items if not isinstance(it, WatermarkAnnotation))
    cache_key = (int(base_image.cacheKey()), selection, filtered_prior, bool(erase_mark))
    cached = _SPOTLIGHT_SAMPLE_CACHE.get(cache_key)
    if cached is not None:
        _SPOTLIGHT_SAMPLE_CACHE.move_to_end(cache_key)
        return cached

    if base_image.format() == QImage.Format.Format_ARGB32_Premultiplied and abs(base_image.devicePixelRatio() - 1.0) < 1e-4:
        clean = base_image
    else:
        clean = base_image.convertToFormat(QImage.Format.Format_ARGB32_Premultiplied)
        clean.setDevicePixelRatio(1.0)

    if not filtered_prior:
        result_img = clean
    else:
        composed = clean.copy()
        composed.setDevicePixelRatio(1.0)
        sp = QPainter(composed)
        try:
            sp.setClipRect(QRectF(0.0, 0.0, float(composed.width()), float(composed.height())))
            if composed.width() != selection.width or composed.height() != selection.height:
                sp.scale(
                    composed.width() / max(1.0, float(selection.width)),
                    composed.height() / max(1.0, float(selection.height)),
                )
            sp.translate(-float(selection.x), -float(selection.y))
            paint_annotation_items(
                sp,
                selection,
                filtered_prior,
                mosaic_provider=mosaic_provider,
                base_image=clean,
            )
        finally:
            sp.end()
        result_img = composed

    _SPOTLIGHT_SAMPLE_CACHE[cache_key] = result_img
    while len(_SPOTLIGHT_SAMPLE_CACHE) > _SPOTLIGHT_SAMPLE_CACHE_MAX:
        _SPOTLIGHT_SAMPLE_CACHE.popitem(last=False)
    return result_img


def _paint_spotlight_annotation(
    painter: QPainter,
    sel_rect: QRectF,
    selection: PixelRect,
    item: SpotlightAnnotation,
    prior_items: Sequence[AnnotationItem],
    mosaic_provider=None,
    base_image: QImage | None = None,
) -> None:
    """Render dark-surround spotlight mask, drop shadow, magnified pixels & stroke border (`0x1401915c0`)."""
    if item.rect.width < 2 or item.rect.height < 2:
        return
    box = QRectF(item.rect.x, item.rect.y, item.rect.width, item.rect.height)
    if item.mode != "spotlight" and painter.hasClipping():
        if not painter.clipBoundingRect().intersects(box.adjusted(-36.0, -36.0, 36.0, 36.0)):
            return

    cr = max(0.0, min(float(item.corner_radius), box.width() * 0.5, box.height() * 0.5))
    shape_path = QPainterPath()
    if item.shape == "ellipse":
        shape_path.addEllipse(box)
    elif cr > 0.0:
        shape_path.addRoundedRect(box, cr, cr)
    else:
        shape_path.addRect(box)

    if item.mode == "spotlight":
        mask_path = QPainterPath()
        mask_path.setFillRule(Qt.FillRule.OddEvenFill)
        mask_path.addRect(sel_rect)
        mask_path.addPath(shape_path)
        painter.save()
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setClipRect(sel_rect, Qt.ClipOperation.IntersectClip)
        painter.fillPath(mask_path, QColor(0, 0, 0, 128))
        painter.restore()

    if item.show_shadow:
        painter.save()
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        outside = QPainterPath()
        outside.setFillRule(Qt.FillRule.OddEvenFill)
        outside.addRect(box.adjusted(-32.0, -32.0, 32.0, 32.0))
        outside.addPath(shape_path)
        painter.setClipPath(outside, Qt.ClipOperation.IntersectClip)
        for spread, alpha in ((6.0, 22), (3.5, 40), (1.5, 64)):
            s_box = box.adjusted(-spread, -spread + 1.0, spread, spread + 1.5)
            s_path = QPainterPath()
            if item.shape == "ellipse":
                s_path.addEllipse(s_box)
            elif cr > 0.0:
                s_path.addRoundedRect(s_box, cr + spread, cr + spread)
            else:
                s_path.addRect(s_box)
            painter.fillPath(s_path, QColor(0, 0, 0, alpha))
        painter.restore()

    mag = max(1.0, min(4.0, float(item.magnification)))
    if mag > 1.001 or item.erase_mark:
        sample_img = _build_spotlight_sample_image(
            base_image,
            selection,
            prior_items,
            mosaic_provider=mosaic_provider,
            erase_mark=bool(item.erase_mark),
        )
        if sample_img is not None and not sample_img.isNull():
            sx = sample_img.width() / max(1.0, float(selection.width))
            sy = sample_img.height() / max(1.0, float(selection.height))
            cx_local = (box.center().x() - float(selection.x)) * sx
            cy_local = (box.center().y() - float(selection.y)) * sy
            src_w = max(1.0, (box.width() / mag) * sx)
            src_h = max(1.0, (box.height() / mag) * sy)
            src_x = max(0.0, min(max(0.0, float(sample_img.width()) - src_w), cx_local - src_w * 0.5))
            src_y = max(0.0, min(max(0.0, float(sample_img.height()) - src_h), cy_local - src_h * 0.5))
            src_sub = QRectF(src_x, src_y, min(float(sample_img.width()), src_w), min(float(sample_img.height()), src_h))
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
            painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, False)
            painter.setClipPath(shape_path, Qt.ClipOperation.IntersectClip)
            painter.drawImage(box, sample_img, src_sub)
            painter.restore()

    if item.stroke_width > 0:
        painter.save()
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        b_col = QColor(item.color)
        inset = min(
            item.stroke_width / 2.0,
            max(0.0, (box.width() - 1.0) / 2.0),
            max(0.0, (box.height() - 1.0) / 2.0),
        )
        b_rect = box.adjusted(inset, inset, -inset, -inset)
        b_cr = max(0.0, min(cr, b_rect.width() * 0.5, b_rect.height() * 0.5))
        join_st = (
            Qt.PenJoinStyle.RoundJoin
            if (item.shape == "ellipse" or b_cr > 0.0)
            else Qt.PenJoinStyle.MiterJoin
        )
        painter.setPen(
            QPen(b_col, item.stroke_width, Qt.PenStyle.SolidLine, Qt.PenCapStyle.SquareCap, join_st)
        )
        painter.setBrush(Qt.BrushStyle.NoBrush)
        if item.shape == "ellipse":
            painter.drawEllipse(b_rect)
        elif b_cr > 0.0:
            painter.drawRoundedRect(b_rect, b_cr, b_cr)
        else:
            painter.drawRect(b_rect)
        painter.restore()


_TEXT_HALO_CACHE: "OrderedDict[tuple[object, ...], tuple[QImage, int]]" = OrderedDict()
_TEXT_HALO_CACHE_MAX = 32


def _build_feathered_text_halo(
    item: TextAnnotation,
    lines: Sequence[str],
    font: QFont,
    metrics: QFontMetricsF,
    max_w: float,
    total_h: float,
    halo_color: QColor,
) -> tuple[QImage, int] | None:
    """Render cached offscreen Gaussian-blurred feathered halo (`PixPin.exe` `0x1401b6190` / `0x1401b3ce0`)."""
    if max_w <= 0.5 or total_h <= 0.5:
        return None
    cache_key = (
        item.text,
        item.font_family,
        int(item.font_size),
        bool(item.bold),
        bool(item.italic),
        int(item.wrap_mode),
        int(item.max_width),
        int(halo_color.rgba()),
    )
    cached = _TEXT_HALO_CACHE.get(cache_key)
    if cached is not None:
        _TEXT_HALO_CACHE.move_to_end(cache_key)
        return cached

    pad = 6
    w = max(4, int(math.ceil(max_w)) + pad * 2)
    h = max(4, int(math.ceil(total_h)) + pad * 2)
    mask_img = QImage(w, h, QImage.Format.Format_RGBA8888)
    mask_img.fill(Qt.GlobalColor.transparent)

    mp = QPainter(mask_img)
    mp.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    mp.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)
    glyph_path = QPainterPath()
    y_path = float(pad) + metrics.ascent()
    line_step = metrics.height()
    for line in lines:
        if line:
            glyph_path.addText(QPointF(float(pad), y_path), font, line)
        y_path += line_step
    # Match PixPin 0x1401b4e30 subtle ~2.0px outward soft feather (tight & crisp, never over-blurred)
    core_w = max(1.4, min(3.0, float(item.font_size) * 0.075))
    mp.setPen(
        QPen(
            QColor(255, 255, 255, 255),
            core_w,
            Qt.PenStyle.SolidLine,
            Qt.PenCapStyle.RoundCap,
            Qt.PenJoinStyle.RoundJoin,
        )
    )
    mp.setBrush(QColor(255, 255, 255, 255))
    mp.drawPath(glyph_path)
    mp.end()

    ptr = mask_img.bits()
    stride = mask_img.bytesPerLine() // 4
    arr = np.frombuffer(ptr, dtype=np.uint8).reshape((h, stride, 4))[:, :w, :].copy()
    alpha = arr[:, :, 3].astype(np.float32)
    sigma = max(1.05, min(1.85, float(item.font_size) * 0.055))
    if cv2 is not None:
        feathered = cv2.GaussianBlur(alpha, (0, 0), sigmaX=sigma, sigmaY=sigma)
        combined = np.clip(feathered * 1.32, 0.0, 232.0).astype(np.uint8)
    else:
        combined = alpha.astype(np.uint8)

    out = np.zeros((h, w, 4), dtype=np.uint8)
    out[:, :, 0] = halo_color.red()
    out[:, :, 1] = halo_color.green()
    out[:, :, 2] = halo_color.blue()
    out[:, :, 3] = combined
    halo_qimg = QImage(out.data, w, h, w * 4, QImage.Format.Format_RGBA8888).copy()
    result = (halo_qimg, pad)
    _TEXT_HALO_CACHE[cache_key] = result
    while len(_TEXT_HALO_CACHE) > _TEXT_HALO_CACHE_MAX:
        _TEXT_HALO_CACHE.popitem(last=False)
    return result


def _paint_text_annotation(painter: QPainter, item: TextAnnotation) -> None:
    if not item.text:
        return
    font = annotation_font(
        item.font_size,
        bold=item.bold,
        family=item.font_family,
        italic=item.italic,
    )
    metrics = QFontMetricsF(font)
    lines, max_w, total_h = layout_text_annotation_lines(item)
    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    painter.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)
    painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)
    if item.background:
        px = max(5.0, item.font_size * 0.30)
        py = max(3.0, item.font_size * 0.16)
        bg_box = QRectF(item.pos[0] - px, item.pos[1] - py, max_w + px * 2.0, total_h + py * 2.0)
        bg_col = QColor(item.background_color)
        if not bg_col.isValid():
            bg_col = QColor(24, 24, 27, 155)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(bg_col)
        painter.drawRoundedRect(bg_box, 5.0, 5.0)
    fg_col = QColor(item.color)
    if item.outline:
        ol_base = QColor(item.outline_color)
        if not ol_base.isValid():
            ol_base = QColor("#ffffff")
        if fg_col.lightnessF() > 0.86 and ol_base.lightnessF() > 0.85:
            ol_base = QColor(24, 24, 27)
        halo_res = _build_feathered_text_halo(item, lines, font, metrics, max_w, total_h, ol_base)
        if halo_res is not None:
            halo_img, pad = halo_res
            painter.drawImage(QPointF(float(item.pos[0] - pad), float(item.pos[1] - pad)), halo_img)
    painter.setFont(font)
    painter.setPen(fg_col)
    painter.setBrush(Qt.BrushStyle.NoBrush)
    y = float(item.pos[1]) + metrics.ascent()
    line_step = metrics.height()
    for line in lines:
        painter.drawText(QPointF(float(item.pos[0]), y), line)
        y += line_step
    painter.restore()


def _paint_single_annotation_list(
    painter: QPainter,
    sel_rect: QRectF,
    selection: PixelRect,
    items: Sequence[AnnotationItem],
    mosaic_provider=None,
    base_image: QImage | None = None,
) -> None:
    watermarks: list[WatermarkAnnotation] = []
    for idx, item in enumerate(items):
        if isinstance(item, WatermarkAnnotation):
            watermarks.append(item)
            continue
        if isinstance(item, EraserRectAnnotation):
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
            painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_DestinationOut)
            er_box = QRectF(item.rect.x, item.rect.y, item.rect.width, item.rect.height)
            cr = max(0.0, min(float(item.corner_radius), er_box.width() * 0.5, er_box.height() * 0.5))
            if cr > 0.0:
                er_path = QPainterPath()
                er_path.addRoundedRect(er_box, cr, cr)
                painter.fillPath(er_path, QColor(0, 0, 0, 255))
            else:
                painter.fillRect(er_box, QColor(0, 0, 0, 255))
            painter.restore()
            continue
        if isinstance(item, SpotlightAnnotation):
            _paint_spotlight_annotation(
                painter,
                sel_rect,
                selection,
                item,
                items[:idx],
                mosaic_provider=mosaic_provider,
                base_image=base_image,
            )
            continue
        if isinstance(item, AutoMosaicAnnotation):
            if not item.rects:
                continue
            if item.mode == "smart_erase":
                erased = _SHARED_SMART_ERASE_CACHE.resolve_auto_rects_patch(
                    base_image, selection, item.rects
                )
                if erased is None:
                    continue
                patch_img, patch_rect = erased
                painter.save()
                clip_path = QPainterPath()
                clip_path.setFillRule(Qt.FillRule.WindingFill)
                for r in item.rects:
                    if r.width > 0 and r.height > 0:
                        clip_path.addRect(QRectF(r.x - 1, r.y - 1, r.width + 2, r.height + 2))
                painter.setClipRect(sel_rect, Qt.ClipOperation.IntersectClip)
                painter.setClipPath(clip_path, Qt.ClipOperation.IntersectClip)
                painter.drawImage(QPointF(patch_rect.x, patch_rect.y), patch_img)
                painter.restore()
                continue
            if mosaic_provider is None:
                continue
            filtered = mosaic_provider(item.mode, item.strength)
            if filtered is None or filtered.isNull():
                continue
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, item.mode == "blur")
            clip_path = QPainterPath()
            clip_path.setFillRule(Qt.FillRule.WindingFill)
            for r in item.rects:
                if r.width > 0 and r.height > 0:
                    clip_path.addRect(QRectF(r.x, r.y, r.width, r.height))
            painter.setClipRect(sel_rect, Qt.ClipOperation.IntersectClip)
            painter.setClipPath(clip_path, Qt.ClipOperation.IntersectClip)
            painter.drawImage(QPointF(selection.x, selection.y), filtered)
            painter.restore()
            continue
        if isinstance(item, MosaicAnnotation):
            has_region = item.shape in ("rect", "ellipse") and item.rect is not None
            if not has_region and not item.points:
                continue
            if item.mode == "smart_erase":
                erased = _SHARED_SMART_ERASE_CACHE.resolve_mosaic_patch(
                    base_image,
                    selection,
                    shape=item.shape,
                    rect=item.rect,
                    points=item.points,
                    brush_width=item.brush_width,
                )
                if erased is None:
                    continue
                patch_img, patch_rect = erased
                painter.save()
                painter.setClipRect(sel_rect, Qt.ClipOperation.IntersectClip)
                if has_region and item.rect is not None:
                    region_rect = QRectF(item.rect.x, item.rect.y, item.rect.width, item.rect.height)
                    if item.shape == "ellipse":
                        ellipse_clip = QPainterPath()
                        ellipse_clip.addEllipse(region_rect)
                        painter.setClipPath(ellipse_clip, Qt.ClipOperation.IntersectClip)
                    else:
                        painter.setClipRect(region_rect, Qt.ClipOperation.IntersectClip)
                else:
                    stroke_clip = _stroked_path(_points_path(item.points), item.brush_width)
                    painter.setClipPath(stroke_clip, Qt.ClipOperation.IntersectClip)
                painter.drawImage(QPointF(patch_rect.x, patch_rect.y), patch_img)
                painter.restore()
                continue
            if mosaic_provider is None:
                continue
            filtered = mosaic_provider(item.mode, item.strength)
            if filtered is None or filtered.isNull():
                continue
            painter.save()
            painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, item.mode == "blur")
            painter.setClipRect(sel_rect, Qt.ClipOperation.IntersectClip)
            if has_region and item.rect is not None:
                region_rect = QRectF(item.rect.x, item.rect.y, item.rect.width, item.rect.height)
                if item.shape == "ellipse":
                    ellipse_clip = QPainterPath()
                    ellipse_clip.addEllipse(region_rect)
                    painter.setClipPath(ellipse_clip, Qt.ClipOperation.IntersectClip)
                else:
                    painter.setClipRect(region_rect, Qt.ClipOperation.IntersectClip)
            else:
                stroke_clip = _stroked_path(_points_path(item.points), item.brush_width)
                painter.setClipPath(stroke_clip, Qt.ClipOperation.IntersectClip)
            painter.drawImage(QPointF(selection.x, selection.y), filtered)
            painter.restore()
        elif isinstance(item, GeometryAnnotation):
            color = QColor(item.color)
            rect = QRectF(item.rect.x, item.rect.y, item.rect.width, item.rect.height)
            cr = max(0.0, min(float(item.corner_radius), rect.width() * 0.5, rect.height() * 0.5))
            if item.filled:
                painter.setPen(Qt.PenStyle.NoPen)
                painter.setBrush(color)
            else:
                inset = min(item.stroke_width / 2.0, max(0.0, (rect.width() - 1.0) / 2.0), max(0.0, (rect.height() - 1.0) / 2.0))
                rect = rect.adjusted(inset, inset, -inset, -inset)
                cr = max(0.0, min(cr, rect.width() * 0.5, rect.height() * 0.5))
                join_st = Qt.PenJoinStyle.RoundJoin if cr > 0.0 else Qt.PenJoinStyle.MiterJoin
                painter.setPen(
                    QPen(color, item.stroke_width, Qt.PenStyle.SolidLine, Qt.PenCapStyle.SquareCap, join_st)
                )
                painter.setBrush(Qt.BrushStyle.NoBrush)
            if item.shape == "ellipse":
                painter.drawEllipse(rect)
            elif cr > 0.0:
                painter.drawRoundedRect(rect, cr, cr)
            else:
                painter.drawRect(rect)
        elif isinstance(item, StrokeAnnotation):
            if not item.points:
                continue
            color = QColor(item.color)
            if item.mode == "marker":
                color.setAlpha(115)
            path = _stroke_path(item)
            pen = QPen(color, item.stroke_width, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap, Qt.PenJoinStyle.RoundJoin)
            painter.setPen(pen)
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawPath(path)
        elif isinstance(item, LineAnnotation):
            _draw_arrow(painter, item)
        elif isinstance(item, TextAnnotation):
            _paint_text_annotation(painter, item)
        elif isinstance(item, SerialAnnotation):
            bg = QColor(item.color)
            if item.outline_color_mode == "color" and QColor(item.outline_color).isValid():
                fg = QColor(item.outline_color)
                ring = QColor(item.outline_color)
            else:
                is_light = bg.lightnessF() > 0.82
                fg = QColor("#18181b") if is_light else QColor("#ffffff")
                ring = QColor("#27272a") if is_light else QColor("#ffffff")
            _draw_serial_arrow(painter, item, bg)
            cx, cy = item.center[0] + 0.5, item.center[1] + 0.5
            r = float(item.radius)
            badge_rect = QRectF(cx - r, cy - r, r * 2.0, r * 2.0)
            painter.setPen(QPen(ring, 1.5))
            painter.setBrush(bg)
            painter.drawEllipse(badge_rect)
            text_str = str(item.number)
            px_size = compute_serial_font_pixel_size(text_str, item.radius, item.text_size_level)
            font = annotation_font(px_size, bold=True)
            painter.setFont(font)
            painter.setPen(fg)
            painter.drawText(badge_rect, Qt.AlignmentFlag.AlignCenter, text_str)
    for wm in watermarks:
        paint_watermark_on_rect(painter, sel_rect, wm)


def paint_annotation_items(
    painter: QPainter,
    selection: PixelRect,
    items: Sequence[AnnotationItem],
    mosaic_provider=None,
    *,
    base_image: QImage | None = None,
) -> None:
    """Paint items expressed in physical desktop coordinates (caller sets clip & physical-to-target transform)."""
    if not items:
        return
    sel_rect = QRectF(selection.x, selection.y, selection.width, selection.height)
    has_eraser_rect = any(isinstance(it, EraserRectAnnotation) for it in items)
    if has_eraser_rect:
        bounds = QRectF(sel_rect)
        for it in items:
            if isinstance(it, (GeometryAnnotation, EraserRectAnnotation, SpotlightAnnotation)):
                bounds = bounds.united(QRectF(it.rect.x - 12, it.rect.y - 12, it.rect.width + 24, it.rect.height + 24))
            elif isinstance(it, LineAnnotation):
                pts = it.points if len(it.points) >= 2 else (it.start, it.end)
                for px, py in pts:
                    bounds = bounds.united(QRectF(px - 40, py - 40, 80, 80))
                if it.mid_control_point is not None:
                    bounds = bounds.united(QRectF(it.mid_control_point[0] - 40, it.mid_control_point[1] - 40, 80, 80))
                c_box = arrow_comment_rect(it)
                if not c_box.isEmpty():
                    bounds = bounds.united(c_box.adjusted(-8, -8, 8, 8))
            elif isinstance(it, StrokeAnnotation) and it.points:
                for px, py in it.points:
                    bounds = bounds.united(QRectF(px - 30, py - 30, 60, 60))
            elif isinstance(it, SerialAnnotation):
                bounds = bounds.united(QRectF(it.center[0] - 50, it.center[1] - 50, 100, 100))
                if it.arrow_end is not None:
                    bounds = bounds.united(QRectF(it.arrow_end[0] - 40, it.arrow_end[1] - 40, 80, 80))
            elif isinstance(it, TextAnnotation):
                bounds = bounds.united(text_bounding_rect(it).adjusted(-8, -8, 8, 8))
        lx = math.floor(bounds.left())
        ly = math.floor(bounds.top())
        lw = max(1, min(8192, math.ceil(bounds.right()) - lx))
        lh = max(1, min(8192, math.ceil(bounds.bottom()) - ly))
        layer = QImage(lw, lh, QImage.Format.Format_ARGB32_Premultiplied)
        layer.fill(Qt.GlobalColor.transparent)
        lp = QPainter(layer)
        try:
            lp.setRenderHint(QPainter.RenderHint.Antialiasing, True)
            lp.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)
            lp.translate(-lx, -ly)
            _paint_single_annotation_list(
                lp, sel_rect, selection, items, mosaic_provider=mosaic_provider, base_image=base_image
            )
        finally:
            lp.end()
        painter.save()
        painter.drawImage(QPointF(lx, ly), layer)
        painter.restore()
        return

    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    painter.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)
    _paint_single_annotation_list(
        painter, sel_rect, selection, items, mosaic_provider=mosaic_provider, base_image=base_image
    )
    painter.restore()


def render_annotations_on_image(
    base_image: QImage,
    selection: PixelRect,
    items: Sequence[AnnotationItem],
) -> QImage:
    """Composite physical-pixel annotations onto a composed selection QImage for copy/save/pin."""
    if not items:
        return base_image
    output = base_image.convertToFormat(QImage.Format.Format_ARGB32)
    mosaic_cache: dict[tuple[str, int], QImage] = {}

    def mosaic_provider(mode: str, strength: int) -> QImage:
        key = (mode, int(strength))
        cached = mosaic_cache.get(key)
        if cached is None:
            cached = build_mosaic_source(base_image, mode, strength)
            mosaic_cache[key] = cached
        return cached

    painter = QPainter(output)
    try:
        painter.setClipRect(QRectF(0, 0, selection.width, selection.height))
        painter.translate(-selection.x, -selection.y)
        paint_annotation_items(
            painter, selection, items, mosaic_provider=mosaic_provider, base_image=base_image
        )
    finally:
        painter.end()
    return output
