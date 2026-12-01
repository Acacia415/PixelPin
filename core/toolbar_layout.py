"""Independent floating-toolbar placement; all inputs use the caller's coordinate unit."""
from core.geometry import PixelRect


def toolbar_position(primary, size, limit, secondary=None, gap=12):
    """Place a toolbar near a selection, inside limits, avoiding a secondary panel."""
    width, height = size
    x = max(limit.x, min(primary.right - width, limit.right - width))
    below, above = primary.bottom + gap, primary.y - gap - height
    preferred = below if below + height <= limit.bottom else above
    candidates = [preferred, above, below]
    if secondary is not None:
        candidates += [secondary.y - gap - height, secondary.bottom + gap]
    candidates += [limit.bottom - height, limit.y]
    positions = []
    for y in candidates:
        y = max(limit.y, min(y, limit.bottom - height))
        point = (x, y)
        if point in positions:
            continue
        positions.append(point)
        if secondary is None or PixelRect(x, y, width, height).intersection(secondary) is None:
            return point
    # Some screen/panel combinations cannot fit without overlap. Keep the least
    # obstructed candidate on screen instead of using an unbounded search.
    def overlap_area(point):
        overlap = PixelRect(*point, width, height).intersection(secondary)
        return overlap.width * overlap.height if overlap else 0
    return min(positions, key=overlap_area)
