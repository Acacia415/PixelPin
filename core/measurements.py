"""Selection display values; capture geometry always remains in physical pixels."""
from dataclasses import dataclass
import math


@dataclass(frozen=True)
class MeasurementOptions:
    unit: str = "px"
    show_position: bool = True
    show_unit: bool = True

    def __post_init__(self):
        if self.unit not in ("px", "dp"):
            raise ValueError("信息栏单位必须是 px 或 dp")
        if not isinstance(self.show_position, bool) or not isinstance(self.show_unit, bool):
            raise ValueError("信息栏显示开关必须为布尔值")


def measurement_scale(rect, mappings):
    # PixelRect has exclusive edges. Match the physical center of its pixel
    # endpoints, truncating the signed midpoint toward zero.
    center = (int((rect.x + rect.right - 1) / 2), int((rect.y + rect.bottom - 1) / 2))
    mappings = tuple(mappings)
    mapping = next((item for item in mappings if item.physical.contains(center)), None)
    if mapping is None:
        mapping = next((item for item in mappings if rect.intersection(item.physical)), None)
    scale = mapping.dpr if mapping is not None else 1.0
    return scale if math.isfinite(scale) and scale > 0 else 1.0


def measurement_text(rect, options=None, mappings=()):
    options = options or MeasurementOptions()
    scale = measurement_scale(rect, mappings) if options.unit == "dp" else 1.0

    def display(value):
        # Half values round upward, including signed origins; Python round()
        # would instead round ties to an even integer.
        return math.floor(value / scale + .5)

    text = f"{display(rect.x)},{display(rect.y)}  " if options.show_position else ""
    text += f"{display(rect.width)} × {display(rect.height)} "
    if options.show_unit:
        text += f" {options.unit}"
    return text
