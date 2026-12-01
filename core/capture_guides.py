"""Independent capture auxiliary guide timing, magnifier rules, and geometry."""
from dataclasses import dataclass
from enum import IntEnum, IntFlag
import math

from core.geometry import PixelRect


class AuxiliaryTiming(IntEnum):
    NEVER = 0
    PRESS_ALT = 1
    ALWAYS = 2


class AuxiliaryItem(IntFlag):
    MOUSE_LINE = 1
    SELECTION_CENTER = 2
    SELECTION_BORDER = 4
    MAGNIFIER = 8
    THIRDS_GRID = 16


DEFAULT_AUXILIARY_TIMING = int(AuxiliaryTiming.PRESS_ALT)
DEFAULT_AUXILIARY_ITEMS = int(
    AuxiliaryItem.MOUSE_LINE
    | AuxiliaryItem.SELECTION_CENTER
    | AuxiliaryItem.SELECTION_BORDER
    | AuxiliaryItem.MAGNIFIER
)
ALL_AUXILIARY_ITEMS = 31
MIN_DASH_WIDTH = 3.0


@dataclass(frozen=True)
class GuideLines:
    dashed_lines: tuple[tuple[float, float, float, float], ...] = ()
    mouse_lines: tuple[tuple[float, float, float, float], ...] = ()
    dash_width: float = MIN_DASH_WIDTH


def initial_show_auxiliary(timing: int) -> bool:
    return timing == AuxiliaryTiming.ALWAYS


def can_toggle_auxiliary(timing: int) -> bool:
    return timing in (AuxiliaryTiming.PRESS_ALT, AuxiliaryTiming.ALWAYS)


def should_enable_magnifier(
    capture_show_magnifier: bool,
    show_auxiliary: bool,
    auxiliary_items: int,
    active_tool_selected: bool = False,
) -> bool:
    if show_auxiliary and not active_tool_selected:
        return bool(auxiliary_items & AuxiliaryItem.MAGNIFIER)
    return bool(capture_show_magnifier)


def auxiliary_border_rect(selection: PixelRect, border_width: float) -> tuple[float, float, float, float]:
    width_int = max(0, math.floor(float(border_width) + 0.5))
    half = width_int // 2
    offset = -half if (width_int & 1) == 0 else -(half + 1)
    return (
        float(selection.x + offset),
        float(selection.y + offset),
        float(selection.width + half - offset),
        float(selection.height + half - offset),
    )


def build_guide_lines(
    bounds: PixelRect,
    cursor: tuple[int, int],
    selection: PixelRect | None,
    auxiliary_items: int,
    border_width: float = 4.0,
) -> GuideLines:
    bx0 = float(bounds.x)
    by0 = float(bounds.y)
    bx1 = float(bounds.right)
    by1 = float(bounds.bottom)
    dashed: list[tuple[float, float, float, float]] = []
    dashed_mask = (
        AuxiliaryItem.SELECTION_BORDER
        | AuxiliaryItem.SELECTION_CENTER
        | AuxiliaryItem.THIRDS_GRID
    )
    if selection is not None and selection.width > 0 and selection.height > 0 and (auxiliary_items & dashed_mask):
        rx, ry, rw, rh = auxiliary_border_rect(selection, border_width)
        cx = rx + rw * 0.5
        cy = ry + rh * 0.5
        if auxiliary_items & AuxiliaryItem.SELECTION_BORDER:
            dashed.extend((
                (rx, by0, rx, by1),
                (rx + rw, by0, rx + rw, by1),
                (bx0, ry, bx1, ry),
                (bx0, ry + rh, bx1, ry + rh),
            ))
        if auxiliary_items & AuxiliaryItem.SELECTION_CENTER:
            dashed.extend((
                (cx, by0, cx, by1),
                (bx0, cy, bx1, cy),
            ))
        if auxiliary_items & AuxiliaryItem.THIRDS_GRID:
            sx = float(selection.x)
            sy = float(selection.y)
            sw = float(selection.width)
            sh = float(selection.height)
            x1 = sx + sw / 3.0
            x2 = sx + (2.0 * sw) / 3.0
            y1 = sy + sh / 3.0
            y2 = sy + (2.0 * sh) / 3.0
            dashed.extend((
                (x1, sy, x1, sy + sh),
                (x2, sy, x2, sy + sh),
                (sx, y1, sx + sw, y1),
                (sx, y2, sx + sw, y2),
            ))

    mouse: list[tuple[float, float, float, float]] = []
    if auxiliary_items & AuxiliaryItem.MOUSE_LINE:
        mx = float(cursor[0])
        my = float(cursor[1])
        mouse.extend((
            (bx0, my, bx1, my),
            (mx, by0, mx, by1),
        ))

    return GuideLines(
        dashed_lines=tuple(dashed),
        mouse_lines=tuple(mouse),
        dash_width=max(float(border_width), MIN_DASH_WIDTH),
    )
