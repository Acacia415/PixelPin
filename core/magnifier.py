"""Independent screenshot magnifier formatting, coordinate modes, and placement."""
from dataclasses import asdict, dataclass
from enum import IntFlag
import json
import math
import re

from core.geometry import PixelRect


ZOOM_COLUMNS = 15
ZOOM_ROWS = 7
ZOOM_SCALE = 11
ZOOM_WIDTH = ZOOM_COLUMNS * ZOOM_SCALE
ZOOM_HEIGHT = ZOOM_ROWS * ZOOM_SCALE
MAGNIFIER_WIDTH = ZOOM_WIDTH
CURSOR_OFFSET = (10, 20)
RELATIVE_COORD_COLOR = "#6ae459"


class MagnifierContent(IntFlag):
    GRID = 1
    CROSS = 2
    CENTER = 4
    SELECTION_BORDER = 8
    SELECTION_HANDLES = 16
    ANNOTATIONS = 32
    ANNOTATION_GUIDES = 64
    COORDINATES = 128
    SCENE_LAYERS = SELECTION_BORDER | SELECTION_HANDLES | ANNOTATIONS | ANNOTATION_GUIDES


DEFAULT_MAGNIFIER_CONTENT = 239
DEFAULT_MAGNIFIER_GRID = '#80808080'


@dataclass(frozen=True)
class ColorFormatSpec:
    name: str
    template: str
    enabled: bool = False


DEFAULT_COLOR_FORMATS = (
    ColorFormatSpec("RGB", "rgb(%Re, %Gr, %Bl)", True),
    ColorFormatSpec("BGR", "bgr(%Bl, %Gr, %Re)", False),
    ColorFormatSpec("HEX", "%Rex%Grx%Blx", False),
    ColorFormatSpec("#HEX", "#%Rex%Grx%Blx", True),
    ColorFormatSpec("HSV", "hsv(%Hu, %Sb%, %Va%)", False),
    ColorFormatSpec("HSL", "hsl(%Hu, %Sl%, %Ll%)", False),
)

KNOWN_COLOR_FORMATS = {item.name: item for item in DEFAULT_COLOR_FORMATS}


def parse_color_formats(value: str) -> tuple[ColorFormatSpec, ...]:
    if not value:
        return DEFAULT_COLOR_FORMATS
    if len(value) > 8192:
        raise ValueError('取色格式列表过长')
    try:
        rows = json.loads(value)
    except (ValueError, RecursionError) as exc:
        raise ValueError('取色格式列表无效') from exc
    if not isinstance(rows, list) or len(rows) > 32:
        raise ValueError('取色格式列表最多 32 行')
    formats, names = [], set()
    for row in rows:
        if not isinstance(row, dict) or set(row) != {'name', 'template', 'enabled'}:
            raise ValueError('取色格式行缺少名称、模板或启用状态')
        name, template, enabled = row['name'], row['template'], row['enabled']
        if (not isinstance(name, str) or not name.strip() or len(name) > 40
                or not isinstance(template, str) or not template.strip() or len(template) > 256
                or type(enabled) is not bool):
            raise ValueError('取色格式名称或模板为空、过长或无效')
        name = name.strip()
        if name.casefold() in names:
            raise ValueError(f'取色格式名称重复：{name}')
        names.add(name.casefold())
        formats.append(ColorFormatSpec(name, template, enabled))
    return tuple(formats)


def serialize_color_formats(formats):
    value = json.dumps([asdict(item) for item in formats], ensure_ascii=False, separators=(',', ':'))
    return '' if parse_color_formats(value) == DEFAULT_COLOR_FORMATS else value


def current_color_format(preferred: str, formats, *, include_disabled=False) -> str:
    names = [item.name for item in formats if include_disabled or item.enabled]
    return preferred if preferred in names else next(iter(names), '')


@dataclass(frozen=True)
class MagnifierOptions:
    color_format: str = "RGB"
    relative_coordinates: bool = False
    content: int = DEFAULT_MAGNIFIER_CONTENT
    power: int = ZOOM_SCALE
    show_shortcut_tips: bool = True
    grid_color: str = DEFAULT_MAGNIFIER_GRID
    smooth_zoom: bool = False
    formats: tuple[ColorFormatSpec, ...] = DEFAULT_COLOR_FORMATS

    def __post_init__(self):
        names = {item.name for item in self.formats}
        if not isinstance(self.color_format, str) or (self.color_format not in names
                and (self.color_format or any(item.enabled for item in self.formats))):
            raise ValueError("未知放大镜颜色格式")
        if not isinstance(self.relative_coordinates, bool):
            raise ValueError("放大镜相对坐标开关必须为布尔值")
        if type(self.content) is not int or not 0 <= self.content <= 255:
            raise ValueError('放大镜内容无效')
        if type(self.power) is not int or not 1 <= self.power <= 100:
            raise ValueError('放大镜倍率必须在 1–100 之间')
        if type(self.show_shortcut_tips) is not bool or type(self.smooth_zoom) is not bool:
            raise ValueError('放大镜开关必须为布尔值')
        if not isinstance(self.grid_color, str) or re.fullmatch(r'#[0-9a-fA-F]{8}', self.grid_color) is None:
            raise ValueError('放大镜网格色必须为 #AARRGGBB')

    @classmethod
    def from_settings(cls, settings):
        formats = parse_color_formats(settings.magnifier_color_formats)
        active = settings.magnifier_color_format
        if settings.magnifier_color_formats:
            active = current_color_format(active, formats)
        return cls(
            color_format=active,
            relative_coordinates=settings.magnifier_relative_coords,
            content=settings.magnifier_content,
            power=settings.magnifier_power,
            show_shortcut_tips=settings.magnifier_shortcut_tips,
            grid_color=settings.magnifier_grid_color,
            smooth_zoom=settings.magnifier_smooth_zoom,
            formats=formats,
        )


def half_up_round(value: float) -> int:
    return math.floor(value + 0.5)


def enabled_color_formats(formats=DEFAULT_COLOR_FORMATS):
    enabled = tuple(item for item in formats if item.enabled)
    return enabled or (DEFAULT_COLOR_FORMATS[0],)


def resolve_color_format(name: str, formats=DEFAULT_COLOR_FORMATS) -> ColorFormatSpec:
    enabled = enabled_color_formats(formats)
    for item in enabled:
        if item.name == name:
            return item
    return enabled[0]


def next_color_format(current_name: str, formats=DEFAULT_COLOR_FORMATS) -> ColorFormatSpec:
    enabled = enabled_color_formats(formats)
    if len(enabled) <= 1:
        return enabled[0]
    for index, item in enumerate(enabled):
        if item.name == current_name:
            return enabled[(index + 1) % len(enabled)]
    return enabled[0]


def _rgb_to_hsv_degrees(red: int, green: int, blue: int):
    r, g, b = red / 255.0, green / 255.0, blue / 255.0
    maximum = max(r, g, b)
    minimum = min(r, g, b)
    delta = maximum - minimum
    if delta == 0.0:
        hue = 0.0
    elif maximum == r:
        hue = 60.0 * (((g - b) / delta) % 6.0)
    elif maximum == g:
        hue = 60.0 * (((b - r) / delta) + 2.0)
    else:
        hue = 60.0 * (((r - g) / delta) + 4.0)
    saturation = 0.0 if maximum == 0.0 else (delta / maximum) * 100.0
    value = maximum * 100.0
    return half_up_round(hue) % 360, half_up_round(saturation), half_up_round(value)


def _rgb_to_hsl_degrees(red: int, green: int, blue: int):
    r, g, b = red / 255.0, green / 255.0, blue / 255.0
    maximum = max(r, g, b)
    minimum = min(r, g, b)
    delta = maximum - minimum
    lightness = (maximum + minimum) * 0.5
    if delta == 0.0:
        hue = 0.0
        saturation = 0.0
    else:
        saturation = delta / (1.0 - abs(2.0 * lightness - 1.0))
        if maximum == r:
            hue = 60.0 * (((g - b) / delta) % 6.0)
        elif maximum == g:
            hue = 60.0 * (((b - r) / delta) + 2.0)
        else:
            hue = 60.0 * (((r - g) / delta) + 4.0)
    return half_up_round(hue) % 360, half_up_round(saturation * 100.0), half_up_round(lightness * 100.0)


def _format_channel(value: int, modifier: str) -> str:
    if modifier == "x":
        return f"{value:02x}"
    if modifier == "X":
        return f"{value:02X}"
    if modifier == "h":
        return f"{value >> 4:x}"
    if modifier == "H":
        return f"{value >> 4:X}"
    return str(value)


def format_color_value(rgb, format_or_template="RGB", cursor=(0, 0), selection=None, formats=DEFAULT_COLOR_FORMATS) -> str:
    red, green, blue = (max(0, min(255, int(channel))) for channel in rgb[:3])
    spec = next((item for item in formats if item.name == format_or_template), None)
    if spec is not None:
        template = spec.template
    elif "%" in format_or_template:
        template = format_or_template
    elif format_or_template in KNOWN_COLOR_FORMATS:
        template = KNOWN_COLOR_FORMATS[format_or_template].template
    else:
        template = resolve_color_format(format_or_template, formats).template

    hsv = None
    hsl = None
    output = []
    index = 0
    length = len(template)
    while index < length:
        if template[index] != "%" or index + 2 >= length:
            output.append(template[index])
            index += 1
            continue
        token = template[index + 1:index + 3]
        modifier = template[index + 3] if index + 3 < length and template[index + 3] in "xXhH" else ""
        step = 3 + len(modifier)
        if token in ("Re", "Gr", "Bl"):
            channel = {"Re": red, "Gr": green, "Bl": blue}[token]
            output.append(_format_channel(channel, modifier))
            index += step
        elif token in ("Hu", "Sb", "Va"):
            if hsv is None:
                hsv = _rgb_to_hsv_degrees(red, green, blue)
            output.append(str({"Hu": hsv[0], "Sb": hsv[1], "Va": hsv[2]}[token]))
            index += 3
        elif token in ("Sl", "Ll"):
            if hsl is None:
                hsl = _rgb_to_hsl_degrees(red, green, blue)
            output.append(str({"Sl": hsl[1], "Ll": hsl[2]}[token]))
            index += 3
        elif token == "Mx":
            output.append(str(int(cursor[0])))
            index += 3
        elif token == "My":
            output.append(str(int(cursor[1])))
            index += 3
        elif token in ("Rx", "Ry", "Rw", "Rh"):
            rect_values = (
                {"Rx": selection.x, "Ry": selection.y, "Rw": selection.width, "Rh": selection.height}
                if selection is not None else {"Rx": 0, "Ry": 0, "Rw": 0, "Rh": 0}
            )
            output.append(str(rect_values[token]))
            index += 3
        else:
            output.append("%")
            index += 1
    return "".join(output)


def can_use_relative_coordinates(selection: PixelRect | None, screen_physical: PixelRect | None = None) -> bool:
    if selection is None or selection.width <= 0 or selection.height <= 0:
        return False
    if screen_physical is not None and selection == screen_physical:
        return False
    if selection.x == 0 and selection.y == 0:
        return False
    return True


def magnifier_coordinate(cursor, selection: PixelRect | None, screen_physical: PixelRect | None = None,
                         relative_enabled: bool = False):
    available = can_use_relative_coordinates(selection, screen_physical)
    use_relative = bool(relative_enabled and available)
    if use_relative:
        point = (int(cursor[0]) - selection.x, int(cursor[1]) - selection.y)
    else:
        point = (int(cursor[0]), int(cursor[1]))
    return point, use_relative, available


def format_magnifier_coordinate(x: int, y: int) -> str:
    return f"({int(x):4d} , {int(y):4d})"


def magnifier_grid(power):
    return (max(1, half_up_round(ZOOM_WIDTH / power)), max(1, half_up_round(ZOOM_HEIGHT / power)))


def magnifier_hints(options: MagnifierOptions, relative_available: bool):
    if not options.show_shortcut_tips:
        return ()
    hints = []
    if sum(item.enabled for item in options.formats) > 1:
        hints.append("Shift: 切换颜色格式")
    if options.color_format:
        hints.append("C: 复制颜色值")
    if relative_available:
        hints.append("P: 切换全局/相对坐标")
    return tuple(hints)


def magnifier_dimensions(show_relative_hint: bool, options: MagnifierOptions | None = None) -> tuple[int, int]:
    options = options or MagnifierOptions()
    columns, rows = magnifier_grid(options.power)
    coordinates = 24 if options.content & MagnifierContent.COORDINATES else 0
    rows_height = coordinates + (21 if options.color_format else 0)
    rows_height += 20 * len(magnifier_hints(options, show_relative_hint))
    info_height = rows_height + (5 if rows_height else 0)
    return columns * options.power, rows * options.power + info_height


def magnifier_position(cursor_local, panel_size, screen_size, avoid_rect: PixelRect | None = None,
                       offset=CURSOR_OFFSET) -> tuple[int, int]:
    cx, cy = round(cursor_local[0]), round(cursor_local[1])
    width, height = int(panel_size[0]), int(panel_size[1])
    screen_w, screen_h = max(1, int(screen_size[0])), max(1, int(screen_size[1]))
    ox, oy = int(offset[0]), int(offset[1])

    x = cx + ox
    y = cy + oy
    if y + height > screen_h:
        y = cy - oy - height
    if x + width > screen_w:
        x = cx - ox - width
    x = max(0, min(x, max(0, screen_w - width)))
    y = max(0, min(y, max(0, screen_h - height)))

    if avoid_rect is not None:
        candidate = PixelRect(x, y, width, height)
        if candidate.intersection(avoid_rect) is not None:
            shifted_y = avoid_rect.y - 4 - height
            y = max(0, min(shifted_y, max(0, screen_h - height)))
    return x, y
