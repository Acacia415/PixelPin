"""Selection editing in physical pixels; no Qt or desktop input."""
import math

from core.geometry import PixelRect


def stays_in_hover_preselection(start: tuple[int, int], point: tuple[int, int]) -> bool:
    """Return True while press-move stays within PixPin's status-1 preselection gate (0x140152cf0).

    Per 0x140152cf0, preselection does NOT switch to manual drag selection when either axis
    delta is zero (`dx == 0` or `dy == 0`) or Euclidean `QLineF::length() < 3.0`.
    """
    dx = int(point[0]) - int(start[0])
    dy = int(point[1]) - int(start[1])
    if dx == 0 or dy == 0:
        return True
    return math.hypot(dx, dy) < 3.0


def fit_rect(rect, bounds):
    """Preserve entered dimensions when possible, moving them inside the desktop."""
    width, height = min(rect.width, bounds.width), min(rect.height, bounds.height)
    return PixelRect(max(bounds.x, min(rect.x, bounds.right - width)),
                     max(bounds.y, min(rect.y, bounds.bottom - height)), width, height)


def handle_at(rect, point, radius):
    x, y = point
    if not (rect.x - radius <= x <= rect.right - 1 + radius and
            rect.y - radius <= y <= rect.bottom - 1 + radius):
        return None
    horizontal = min(((abs(x - rect.x), "w"), (abs(x - (rect.right - 1)), "e")))
    vertical = min(((abs(y - rect.y), "n"), (abs(y - (rect.bottom - 1)), "s")))
    return ((vertical[1] if vertical[0] <= radius else "") +
            (horizontal[1] if horizontal[0] <= radius else "")) or None


def move_rect(rect, dx, dy, bounds, axis_lock=False):
    if axis_lock:
        if abs(dx) <= abs(dy):
            dx = 0
        else:
            dy = 0
    x = max(bounds.x, min(bounds.right - rect.width, rect.x + dx))
    y = max(bounds.y, min(bounds.bottom - rect.height, rect.y + dy))
    return PixelRect(x, y, rect.width, rect.height)


def drag_rect(start, point, bounds, aspect_ratio=None, symmetric=False):
    sx0 = max(bounds.x, min(bounds.right - 1, start[0]))
    sy0 = max(bounds.y, min(bounds.bottom - 1, start[1]))
    has_ratio = aspect_ratio is not None and aspect_ratio > 0
    if not symmetric and not has_ratio:
        px = max(bounds.x, min(bounds.right - 1, point[0]))
        py = max(bounds.y, min(bounds.bottom - 1, point[1]))
        return PixelRect.from_drag((sx0, sy0), (px, py))
    if not symmetric:
        return resize_rect(
            PixelRect(sx0, sy0, 1, 1),
            "se",
            point[0] - sx0,
            point[1] - sy0,
            bounds,
            aspect_ratio=aspect_ratio,
            symmetric=False,
        )
    dx = point[0] - sx0
    dy = point[1] - sy0
    rx = abs(dx)
    ry = abs(dy)
    max_rx = max(0, min(sx0 - bounds.x, bounds.right - 1 - sx0))
    max_ry = max(0, min(sy0 - bounds.y, bounds.bottom - 1 - sy0))
    if not has_ratio:
        cx_r = min(rx, max_rx)
        cy_r = min(ry, max_ry)
        return PixelRect(sx0 - cx_r, sy0 - cy_r, 2 * cx_r + 1, 2 * cy_r + 1)
    ratio = float(aspect_ratio)
    raw_w = 2 * rx + 1
    raw_h = 2 * ry + 1
    max_w = max(1, 2 * max_rx + 1)
    max_h = max(1, 2 * max_ry + 1)
    if abs(dx) <= abs(dy) * ratio:
        target_h = float(raw_h)
        target_w = target_h * ratio
    else:
        target_w = float(raw_w)
        target_h = target_w / ratio
    scale = min(1.0, max_w / max(1.0, target_w), max_h / max(1.0, target_h))
    w = max(1, min(max_w, round(target_w * scale)))
    h = max(1, min(max_h, round(target_h * scale)))
    left = max(bounds.x, min(bounds.right - w, round(sx0 - (w - 1) / 2.0)))
    top = max(bounds.y, min(bounds.bottom - h, round(sy0 - (h - 1) / 2.0)))
    return PixelRect(left, top, w, h)


def resize_rect(rect, handle, dx, dy, bounds, aspect_ratio=None, symmetric=False):
    left, top, right, bottom = rect.x, rect.y, rect.right - 1, rect.bottom - 1
    has_ratio = aspect_ratio is not None and aspect_ratio > 0
    has_h = "w" in handle or "e" in handle
    has_v = "n" in handle or "s" in handle

    if symmetric:
        cx = left + (rect.width - 1) / 2.0
        cy = top + (rect.height - 1) / 2.0
        max_half_x = max(0.0, min(cx - bounds.x, (bounds.right - 1) - cx))
        max_half_y = max(0.0, min(cy - bounds.y, (bounds.bottom - 1) - cy))
        if not has_ratio:
            if has_h:
                mx = (right + dx) if "e" in handle else (left + dx)
                half_x = min(abs(mx - cx), max_half_x)
                left = round(cx - half_x)
                right = round(cx + half_x)
            if has_v:
                my = (bottom + dy) if "s" in handle else (top + dy)
                half_y = min(abs(my - cy), max_half_y)
                top = round(cy - half_y)
                bottom = round(cy + half_y)
            return PixelRect.from_drag((left, top), (right, bottom))

        ratio = float(aspect_ratio)
        max_w = max(1, round(2 * max_half_x + 1))
        max_h = max(1, round(2 * max_half_y + 1))
        if has_h and has_v:
            mx = (right + dx) if "e" in handle else (left + dx)
            my = (bottom + dy) if "s" in handle else (top + dy)
            raw_w = 2.0 * abs(mx - cx) + 1.0
            raw_h = 2.0 * abs(my - cy) + 1.0
            if abs(dx) <= abs(dy) * ratio:
                target_h = raw_h
                target_w = target_h * ratio
            else:
                target_w = raw_w
                target_h = target_w / ratio
        elif has_h:
            mx = (right + dx) if "e" in handle else (left + dx)
            target_w = 2.0 * abs(mx - cx) + 1.0
            target_h = target_w / ratio
        else:
            my = (bottom + dy) if "s" in handle else (top + dy)
            target_h = 2.0 * abs(my - cy) + 1.0
            target_w = target_h * ratio
        scale = min(1.0, max_w / max(1.0, target_w), max_h / max(1.0, target_h))
        w = max(1, min(max_w, round(target_w * scale)))
        h = max(1, min(max_h, round(target_h * scale)))
        nx = max(bounds.x, min(bounds.right - w, round(cx - (w - 1) / 2.0)))
        ny = max(bounds.y, min(bounds.bottom - h, round(cy - (h - 1) / 2.0)))
        return PixelRect(nx, ny, w, h)

    if not has_ratio:
        if "w" in handle:
            left = max(bounds.x, min(bounds.right - 1, left + dx))
        if "e" in handle:
            right = max(bounds.x, min(bounds.right - 1, right + dx))
        if "n" in handle:
            top = max(bounds.y, min(bounds.bottom - 1, top + dy))
        if "s" in handle:
            bottom = max(bounds.y, min(bounds.bottom - 1, bottom + dy))
        return PixelRect.from_drag((left, top), (right, bottom))

    ratio = float(aspect_ratio)
    if has_h and has_v:
        ax = left if "e" in handle else right
        ay = top if "s" in handle else bottom
        mx = (right + dx) if "e" in handle else (left + dx)
        my = (bottom + dy) if "s" in handle else (top + dy)
        default_sx = 1 if "e" in handle else -1
        default_sy = 1 if "s" in handle else -1
        sx = (1 if mx > ax else -1) if mx != ax else default_sx
        sy = (1 if my > ay else -1) if my != ay else default_sy
        max_w = (bounds.right - ax) if sx > 0 else (ax - bounds.x + 1)
        max_h = (bounds.bottom - ay) if sy > 0 else (ay - bounds.y + 1)
        raw_w = abs(mx - ax) + 1
        raw_h = abs(my - ay) + 1
        if abs(dx) <= abs(dy) * ratio:
            target_h = float(raw_h)
            target_w = target_h * ratio
        else:
            target_w = float(raw_w)
            target_h = target_w / ratio
        scale = min(1.0, max_w / max(1.0, target_w), max_h / max(1.0, target_h))
        w = max(1, min(max_w, round(target_w * scale)))
        h = max(1, min(max_h, round(target_h * scale)))
        return PixelRect.from_drag((ax, ay), (ax + sx * (w - 1), ay + sy * (h - 1)))

    if handle in ("e", "w"):
        ax = left if handle == "e" else right
        mx = (right + dx) if handle == "e" else (left + dx)
        default_sx = 1 if handle == "e" else -1
        sx = (1 if mx > ax else -1) if mx != ax else default_sx
        max_w = (bounds.right - ax) if sx > 0 else (ax - bounds.x + 1)
        raw_w = abs(mx - ax) + 1
        target_w = float(min(raw_w, max_w))
        target_h = target_w / ratio
        if target_h > bounds.height:
            target_w *= bounds.height / target_h
            target_h = float(bounds.height)
        w = max(1, min(max_w, round(target_w)))
        h = max(1, min(bounds.height, round(w / ratio)))
        x = ax if sx > 0 else ax - w + 1
        cy = rect.y + (rect.height - 1) / 2.0
        y = max(bounds.y, min(bounds.bottom - h, round(cy - (h - 1) / 2.0)))
        return PixelRect(x, y, w, h)

    ay = top if handle == "s" else bottom
    my = (bottom + dy) if handle == "s" else (top + dy)
    default_sy = 1 if handle == "s" else -1
    sy = (1 if my > ay else -1) if my != ay else default_sy
    max_h = (bounds.bottom - ay) if sy > 0 else (ay - bounds.y + 1)
    raw_h = abs(my - ay) + 1
    target_h = float(min(raw_h, max_h))
    target_w = target_h * ratio
    if target_w > bounds.width:
        target_h *= bounds.width / target_w
        target_w = float(bounds.width)
    h = max(1, min(max_h, round(target_h)))
    w = max(1, min(bounds.width, round(h * ratio)))
    y = ay if sy > 0 else ay - h + 1
    cx = rect.x + (rect.width - 1) / 2.0
    x = max(bounds.x, min(bounds.right - w, round(cx - (w - 1) / 2.0)))
    return PixelRect(x, y, w, h)


def wheel_resize_rect(rect, delta, bounds):
    """Expand (+1px each side) or shrink (-1px each side, min 5x5) symmetrically."""
    if delta == 0:
        return rect
    if delta > 0:
        candidate = PixelRect(rect.x - 1, rect.y - 1, rect.width + 2, rect.height + 2)
        if (
            candidate.x < bounds.x
            or candidate.y < bounds.y
            or candidate.right > bounds.right
            or candidate.bottom > bounds.bottom
        ):
            return rect
        return candidate
    new_width = rect.width - 2
    new_height = rect.height - 2
    if new_width < 5 or new_height < 5:
        return rect
    return PixelRect(rect.x + 1, rect.y + 1, new_width, new_height)


def nudge_rect(rect, dx, dy, mode, bounds):
    if mode == "move":
        return move_rect(rect, dx, dy, bounds)
    handle = "w" if dx < 0 else "e" if dx > 0 else "n" if dy < 0 else "s"
    if mode == "shrink":
        if (dx and rect.width == 1) or (dy and rect.height == 1):
            return rect
        dx, dy = -dx, -dy
    return resize_rect(rect, handle, dx, dy, bounds)


def outside_expand_target(rect, point, bounds):
    """Expand an existing selection toward an outside click point and return (rect, handle)."""
    px = max(bounds.x, min(bounds.right - 1, int(point[0])))
    py = max(bounds.y, min(bounds.bottom - 1, int(point[1])))
    if rect.contains((px, py)):
        return None
    tx = px + 1 if px >= rect.x + rect.width * 0.5 else px
    ty = py + 1 if py >= rect.y + rect.height * 0.5 else py
    new_left, new_right = rect.x, rect.right
    new_top, new_bottom = rect.y, rect.bottom
    h_handle = ""
    v_handle = ""
    if ty < rect.y:
        v_handle = "n"
        new_top = ty
    elif ty > rect.bottom:
        v_handle = "s"
        new_bottom = ty
    if tx < rect.x:
        h_handle = "w"
        new_left = tx
    elif tx > rect.right:
        h_handle = "e"
        new_right = tx
    handle = v_handle + h_handle
    if not handle:
        return None
    expanded = PixelRect(new_left, new_top, new_right - new_left, new_bottom - new_top).intersection(bounds)
    if expanded is None:
        return None
    return expanded, handle
