"""Bounded, read-only accessibility probes. Imported only by a disposable worker."""
import ctypes
from ctypes import wintypes
import time

from core.geometry import PixelRect


def _rect(left, top, width, height):
    values = tuple(map(int, (left, top, width, height)))
    return PixelRect(*values) if values[2] > 0 and values[3] > 0 else None


def _contains_rect(outer: PixelRect, inner: PixelRect) -> bool:
    return (
        outer.x <= inner.x
        and outer.y <= inner.y
        and inner.right <= outer.right
        and inner.bottom <= outer.bottom
    )


def normalize_hierarchy(rects, point, window: PixelRect) -> list[PixelRect]:
    """Filter, clip, and sort nested rects from outer container down to deepest leaf."""
    valid = []
    for raw in rects:
        if raw is None:
            continue
        clipped = raw.intersection(window)
        if clipped is not None and clipped.contains(point) and clipped != window:
            valid.append(clipped)
    if not valid:
        return []
    smallest = min(valid, key=lambda r: (r.width * r.height, r.width, r.height))
    enclosing = [r for r in valid if _contains_rect(r, smallest)]
    enclosing.sort(key=lambda r: (-r.width * r.height, r.x, r.y))
    chain: list[PixelRect] = []
    for item in enclosing:
        if not chain or item != chain[-1]:
            if not chain or _contains_rect(chain[-1], item):
                chain.append(item)
    if not chain or chain[-1] != smallest:
        chain.append(smallest)
    return chain


def msaa_hierarchy(hwnd, point) -> list[PixelRect]:
    from comtypes import GUID
    from comtypes.automation import IDispatch, VARIANT

    class IAccessible(IDispatch):
        _iid_ = GUID("{618736e0-3c3d-11cf-810c-00aa00389b71}")
        _methods_ = []

    oleacc = ctypes.WinDLL("oleacc")
    oleacc.AccessibleObjectFromWindow.argtypes = [
        wintypes.HWND,
        wintypes.DWORD,
        ctypes.POINTER(GUID),
        ctypes.POINTER(ctypes.POINTER(IAccessible)),
    ]
    oleacc.AccessibleObjectFromWindow.restype = ctypes.c_long
    current = ctypes.POINTER(IAccessible)()
    iid = IAccessible._iid_
    if oleacc.AccessibleObjectFromWindow(hwnd, 0, ctypes.byref(iid), ctypes.byref(current)) < 0 or not current:
        return []

    def invoke(obj, index, argument_types, *args):
        table = ctypes.cast(obj, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
        method = ctypes.WINFUNCTYPE(ctypes.c_long, ctypes.c_void_p, *argument_types)(table[index])
        return method(obj, *args)

    def location_of(obj, child_var):
        values = [wintypes.LONG() for _ in range(4)]
        if (
            invoke(
                obj,
                22,
                [ctypes.POINTER(wintypes.LONG)] * 4 + [VARIANT],
                *(ctypes.byref(value) for value in values),
                child_var,
            )
            < 0
        ):
            return None
        return _rect(*(value.value for value in values))

    rects: list[PixelRect] = []
    child = VARIANT(0)
    seen = set()
    for _ in range(20):
        identity = int(ctypes.cast(current, ctypes.c_void_p).value)
        if identity in seen:
            break
        seen.add(identity)
        current_rect = location_of(current, VARIANT(0))
        if current_rect is not None:
            rects.append(current_rect)
        result = VARIANT()
        if (
            invoke(
                current,
                24,
                [wintypes.LONG, wintypes.LONG, ctypes.POINTER(VARIANT)],
                point[0],
                point[1],
                ctypes.byref(result),
            )
            < 0
        ):
            break
        if result.vt == 3:  # VT_I4: child id (zero means the object itself).
            child = VARIANT(int(result.value))
            break
        if result.vt == 9 and result.value:  # VT_DISPATCH: another accessible object.
            current = result.value.QueryInterface(IAccessible)
            child = VARIANT(0)
        else:
            break

    leaf_rect = location_of(current, child)
    if leaf_rect is not None:
        rects.append(leaf_rect)

    # Walk get_accParent (vtable slot 7) in case root accHitTest jumped directly to a deep node.
    parent_cursor = current
    parent_seen = set()
    for _ in range(20):
        ptr_val = int(ctypes.cast(parent_cursor, ctypes.c_void_p).value or 0)
        if not ptr_val or ptr_val in parent_seen:
            break
        parent_seen.add(ptr_val)
        parent_disp = ctypes.POINTER(IDispatch)()
        if invoke(parent_cursor, 7, [ctypes.POINTER(ctypes.POINTER(IDispatch))], ctypes.byref(parent_disp)) < 0:
            break
        if not parent_disp:
            break
        try:
            parent_cursor = parent_disp.QueryInterface(IAccessible)
        except Exception:
            break
        parent_rect = location_of(parent_cursor, VARIANT(0))
        if parent_rect is not None:
            rects.append(parent_rect)

    return rects


def msaa_rect(hwnd, point):
    rects = msaa_hierarchy(hwnd, point)
    return rects[-1] if rects else None


def uia_hierarchy(hwnd, point) -> list[PixelRect]:
    import uiautomation as auto

    root = auto.ControlFromHandle(hwnd)
    if root is None:
        return []
    stack = [(root, 0)]
    rects: list[PixelRect] = []
    visited = 0
    deadline = time.monotonic() + 0.12
    # The parent process also enforces a hard deadline around blocked provider calls.
    while stack and visited < 160 and time.monotonic() < deadline:
        control, depth = stack.pop()
        visited += 1
        box = control.BoundingRectangle
        rect = _rect(box.left, box.top, box.right - box.left, box.bottom - box.top)
        if rect is None or not rect.contains(point) or control.IsOffscreen:
            continue
        rects.append(rect)
        if depth < 10:
            # No global ElementFromPoint: it would select the screenshot overlay.
            children = control.GetChildren()
            stack.extend((child, depth + 1) for child in reversed(children[: 160 - visited]))
    return rects


def uia_rect(hwnd, point):
    rects = uia_hierarchy(hwnd, point)
    if not rects:
        return None
    return min(rects, key=lambda r: r.width * r.height)


def probe_hierarchy(hwnd, point, window) -> tuple[list[PixelRect], str]:
    best_chain: list[PixelRect] = []
    backend = "window"
    for name, probe in [("MSAA", msaa_hierarchy), ("UIA", uia_hierarchy)]:
        try:
            chain = normalize_hierarchy(probe(hwnd, point), point, window)
            if chain:
                leaf = chain[-1]
                best_leaf = best_chain[-1] if best_chain else None
                if best_leaf is None or leaf.width * leaf.height < best_leaf.width * best_leaf.height:
                    best_chain, backend = chain, name
                elif leaf == best_leaf and len(chain) > len(best_chain):
                    best_chain, backend = chain, name
            if best_chain and best_chain[-1].width * best_chain[-1].height < window.width * window.height * 0.95:
                break
        except Exception:
            # Unsupported/denied/self-drawn providers are normal. Keep the HWND result.
            continue
    return best_chain, backend


def probe_control(hwnd, point, window):
    chain, backend = probe_hierarchy(hwnd, point, window)
    return (chain[-1] if chain else None), backend
