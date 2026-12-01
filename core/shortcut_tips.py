"""Pure stage-aware shortcut tip rows and four-corner avoidance placement."""
from core.geometry import PixelRect


DEFAULT_CORNER_MARGIN = 10


def shortcut_tip_rows(
    preferences,
    *,
    has_selection: bool,
    active_tool: str | None = None,
    has_history_areas: bool = False,
    polygon_mode: bool = False,
) -> tuple[tuple[tuple[str, ...], str], ...]:
    """Return (key_caps, description) rows matching the current capture stage."""
    if not getattr(preferences, "capture_shortcut_tips", True):
        return ()

    rows: list[tuple[tuple[str, ...], str]] = []
    if not has_selection:
        if polygon_mode:
            rows.append((("左键",), "添加多边形顶点"))
            rows.append((("双击", "右键", "Enter"), "完成闭合多边形选区"))
            rows.append((("Backspace",), "撤销上一个顶点"))
            rows.append((("G",), "切换回矩形截图"))
            rows.append((("Esc",), "取消多边形 / 退出截图"))
            return tuple(rows)
        rows.append((("↑", "↓", "←", "→"), "微调光标位置"))
        if int(getattr(preferences, "element_detection", 2)) == 2 and (
            int(getattr(preferences, "capture_wheel_functions", 3)) & 1
        ):
            rows.append((("滚轮",), "切换父/子界面元素"))
        if has_history_areas and int(getattr(preferences, "capture_history_areas_limit", 100)) > 0:
            rows.append((("R", "Shift+R"), "使用历史截图区域"))
        if int(getattr(preferences, "capture_auxiliary_timing", 1)) == 1:
            rows.append((("Alt",), "显示/隐藏辅助线"))
        rows.append((("G",), "多边形截图模式"))
        rows.append((("Ctrl+A",), "选中当前屏 / 全屏"))
        rows.append((("Esc",), "退出截图"))
        return tuple(rows)

    if active_tool is None:
        rows.append((("↑", "↓", "←", "→"), "移动选区（Ctrl 扩展 / Shift 收缩）"))
        if int(getattr(preferences, "capture_wheel_functions", 3)) & 2:
            rows.append((("滚轮",), "调整选区大小"))
        rows.append((("Space",), "显示/隐藏工具栏"))
        rows.append((("Ctrl+T",), "贴图到屏幕"))
        rows.append((("Ctrl+C", "Enter"), "复制截图"))
        rows.append((("Ctrl+S",), "保存截图"))
        return tuple(rows)

    rows.append((("Ctrl+Z", "Ctrl+Y"), "撤销 / 重做标注"))
    rows.append((("Ctrl+Shift+Z",), "清空全部标注"))
    rows.append((("Space",), "显示/隐藏工具栏"))
    rows.append((("Ctrl+T",), "贴图到屏幕"))
    rows.append((("Ctrl+C", "Enter"), "复制截图"))
    return tuple(rows)


def shortcut_tips_corner_rect(
    screen_rect: PixelRect,
    panel_size: tuple[int, int],
    cursor_pos: tuple[int, int],
    avoid_rects: tuple[PixelRect, ...] = (),
    *,
    avoid_enabled: bool = False,
    margin: int = DEFAULT_CORNER_MARGIN,
) -> PixelRect | None:
    """Pick the first non-colliding corner in BL -> TL -> TR -> BR order."""
    pw, ph = int(panel_size[0]), int(panel_size[1])
    inner_w = screen_rect.width - 2 * margin
    inner_h = screen_rect.height - 2 * margin
    if pw < 1 or ph < 1 or inner_w < pw or inner_h < ph:
        return None

    left = screen_rect.x + margin
    top = screen_rect.y + margin
    right_x = screen_rect.right - margin - pw
    bottom_y = screen_rect.bottom - margin - ph
    candidates = (
        PixelRect(left, bottom_y, pw, ph),
        PixelRect(left, top, pw, ph),
        PixelRect(right_x, top, pw, ph),
        PixelRect(right_x, bottom_y, pw, ph),
    )

    obstacles = tuple(obs for obs in avoid_rects if obs is not None and obs.width > 0 and obs.height > 0)
    point = (int(cursor_pos[0]), int(cursor_pos[1]))
    for cand in candidates:
        if cand.contains(point):
            continue
        if avoid_enabled and any(cand.intersection(obs) is not None for obs in obstacles):
            continue
        return cand
    return None
