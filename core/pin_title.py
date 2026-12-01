"""Clean-room geometry and sizing helpers for `PinTitle` and `Pin/TitlePosition` (`0x14062c328`).

Grounded in `docs/research/pin-title-position-settings.md`:
- `0x14002a280` / `0x1400733af`: `Pin/TitlePosition` default `0` (`Bottom center`)
- `0x1400bde80`: floating `PinTitle` placement relative to parent pin outer geometry & shadow margin
- `0x1400bdd80` / `0x1400d99c0`: adaptive width for read-only display vs. editing (`>= 17` `'x'` glyphs)
"""

from __future__ import annotations

from enum import IntEnum

from PySide6.QtCore import QRect, QSize


class PinTitlePosition(IntEnum):
    BOTTOM_CENTER = 0
    TOP_CENTER = 1


PIN_TITLE_POSITION_CHOICES = (
    ("底部居中", int(PinTitlePosition.BOTTOM_CENTER)),
    ("顶部居中", int(PinTitlePosition.TOP_CENTER)),
)

PIN_TITLE_PLACEHOLDER = "输入标题"
MIN_EDIT_GLYPH_COUNT = 17


def compute_pin_title_width(
    *,
    base_size_hint_width: int,
    x_glyph_advance: int,
    text_pixel_advance: int,
    text_char_len: int,
    editing: bool,
) -> int:
    """Compute adaptive `QLineEdit` width matching `0x1400bdd80` (display) & `0x1400d99c0` (edit).

    Qt's `QLineEdit::sizeHint()` assumes 17 `'x'` characters plus frame/padding margins.
    Subtracting `17 * x_glyph_advance` isolates the chrome padding:
    - In read-only display mode (`0x1400bdd80`), width wraps `text_pixel_advance` tightly.
    - In editing mode (`0x1400d99c0`), width guarantees at least 17 `'x'` glyphs or `text_pixel_advance`.
    """
    chrome_padding = max(16, int(base_size_hint_width) - MIN_EDIT_GLYPH_COUNT * max(1, int(x_glyph_advance)))
    if editing:
        min_edit_body = max(
            int(text_pixel_advance),
            max(MIN_EDIT_GLYPH_COUNT, int(text_char_len)) * max(1, int(x_glyph_advance)),
        )
        return max(48, chrome_padding + min_edit_body)
    return max(32, chrome_padding + max(1, int(text_pixel_advance)))


def place_pin_title_rect(
    pin_window_rect: QRect,
    title_size: QSize,
    position_mode: int,
    margin: int = 14,
) -> QRect:
    """Place floating `PinTitle` relative to `pin_window_rect` (`0x1400bde80`).

    - Horizontal: centered on `pin_window_rect`
    - `BOTTOM_CENTER (0)`: `top = pin_bottom - margin // 2`
    - `TOP_CENTER (1)`: `bottom = pin_top + margin // 2` -> `top = bottom - height + 1`
    """
    title_w = max(1, int(title_size.width()))
    title_h = max(1, int(title_size.height()))
    win_left = int(pin_window_rect.left())
    win_top = int(pin_window_rect.top())
    win_right = int(pin_window_rect.right())
    win_bottom = int(pin_window_rect.bottom())
    half_margin = int(margin) // 2

    x = win_left + ((win_right - win_left + 1) // 2) - (title_w // 2)
    if int(position_mode) == PinTitlePosition.TOP_CENTER:
        bottom = win_top + half_margin
        y = bottom - (title_h - 1)
    else:
        y = win_bottom - half_margin
    return QRect(x, y, title_w, title_h)
