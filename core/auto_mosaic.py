"""Clean-room automatic privacy mosaic detector, state store, and interactive guide renderer.

Grounded in REA investigation `docs/research/auto-mosaic-settings.md`:
- `0x140023c80` / `0x140072d00`: `Auto Mosaic/autoProcessPrivacyMosaic` (`0x14062c589`, default `True`).
- `0x1401949d0` / `0x1401951c0`: `"AutoMosaic"` under `"Mosaic"` slot, shortcut `Shift+S` (`0x53`).
- `0x1401672d0` / `0x1401671a0` / `0x140167bf0`: SubBar mode (`Mosaic` / `Blur`), slider ranges
  (`2..28` for pixelate, `3..50` for blur), and `"Synchronous operation"` (`MarkBar.AutoMosaic.SyncEnabled`, default `True`).
- `0x140336b20` / `0x140168700` / `0x14016ca40` / `0x14016cfb0`: `CachedObject` classification (`type 0..9`),
  auto-masking `type in {2, 3, 4, 5, 6, 7, 9}` when `autoProcessPrivacyMosaic` is enabled, and click-to-toggle.
"""
from __future__ import annotations

from dataclasses import asdict, dataclass, replace
from enum import IntEnum
import json
import re
from typing import Callable, Iterable, Sequence

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QFontMetricsF, QImage, QPainter, QPen

from core.geometry import PixelRect
from core.ocr import OcrLine, OcrResult
from core.qrcode_detector import DetectedQRCode, detect_qrcodes_in_image
from ui.theme import label_font
from utils.settings import data_directory


class PrivacyObjectType(IntEnum):
    TEXT_LINE = 0
    TEXT_WORD = 1
    PHONE = 2
    EMAIL = 3
    ID_CARD = 4
    FINANCIAL_OR_NET = 5
    FACE_OR_AVATAR = 6
    SENSITIVE_REGION = 7
    VISUAL_BLOCK = 8
    QRCODE = 9


# REA 0x14016ca40 (`0x14016cc42`): types automatically masked when `autoProcessPrivacyMosaic != 0`
PRIVACY_AUTO_MASK_TYPES: frozenset[int] = frozenset(
    {
        PrivacyObjectType.PHONE,
        PrivacyObjectType.EMAIL,
        PrivacyObjectType.ID_CARD,
        PrivacyObjectType.FINANCIAL_OR_NET,
        PrivacyObjectType.FACE_OR_AVATAR,
        PrivacyObjectType.SENSITIVE_REGION,
        PrivacyObjectType.QRCODE,
    }
)

# REA 0x1401671a0: PixSlider range [2.0, 28.0] for Mosaic(0), [3.0, 50.0] for Blur(1)
MIN_AUTO_MOSAIC_PIXELATE = 2
MAX_AUTO_MOSAIC_PIXELATE = 28
DEFAULT_AUTO_MOSAIC_PIXELATE = 14

MIN_AUTO_MOSAIC_BLUR = 3
MAX_AUTO_MOSAIC_BLUR = 50
DEFAULT_AUTO_MOSAIC_BLUR = 18

AUTO_MOSAIC_HOVER_TIP = "点击添加/移除马赛克"

_EMAIL_RE = re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}")
_ID_CARD_RE = re.compile(
    r"(?<!\d)[1-9]\d{5}(?:19|20)\d{2}(?:0[1-9]|1[0-2])(?:0[1-9]|[12]\d|3[01])\d{3}[\dXx](?!\d)"
)
_CN_MOBILE_RE = re.compile(r"(?<!\d)(?:\+?86[-\s]?)?1[3-9]\d[-\s]?\d{4}[-\s]?\d{4}(?!\d)")
_LANDLINE_RE = re.compile(r"(?<!\d)0\d{2,3}-\d{7,8}(?!\d)")
_BANK_CARD_RE = re.compile(r"(?<!\d)[3-6]\d{3}(?:[-\s]?\d{4}){2,3}[-\s]?\d{1,4}(?!\d)")
_IPV4_RE = re.compile(
    r"(?<!\d)(?:(?:25[0-5]|2[0-4]\d|1?\d?\d)\.){3}(?:25[0-5]|2[0-4]\d|1?\d?\d)(?::\d{1,5})?(?!\d)"
)
_CN_PLATE_RE = re.compile(
    r"[京津沪渝冀豫云辽黑湘皖鲁新苏浙赣鄂桂甘晋蒙陕吉闽贵粤青藏川宁琼][A-HJ-NP-Z][-\s·]?[A-HJ-NP-Z0-9]{5,6}"
)
_WHITESPACE_RE = re.compile(r"\s+")


@dataclass(frozen=True)
class AutoMosaicState:
    """Toolbar state for `AutoMosaicActions` (`0x1401672d0` / `0x1401671a0` / `0x140167bf0` / `0x140198620`)."""

    mode: str = "pixelate"  # "pixelate" | "blur" | "smart_erase"
    pixelate_strength: int = DEFAULT_AUTO_MOSAIC_PIXELATE
    blur_strength: int = DEFAULT_AUTO_MOSAIC_BLUR
    sync_enabled: bool = True

    def normalized(self) -> "AutoMosaicState":
        mode = self.mode if self.mode in ("pixelate", "blur", "smart_erase") else "pixelate"
        px = max(MIN_AUTO_MOSAIC_PIXELATE, min(MAX_AUTO_MOSAIC_PIXELATE, int(self.pixelate_strength)))
        bl = max(MIN_AUTO_MOSAIC_BLUR, min(MAX_AUTO_MOSAIC_BLUR, int(self.blur_strength)))
        return AutoMosaicState(
            mode=mode,
            pixelate_strength=px,
            blur_strength=bl,
            sync_enabled=bool(self.sync_enabled),
        )

    @property
    def active_strength(self) -> int:
        return self.blur_strength if self.mode == "blur" else self.pixelate_strength

    def with_active_strength(self, value: int) -> "AutoMosaicState":
        if self.mode == "blur":
            return replace(self, blur_strength=int(value)).normalized()
        return replace(self, pixelate_strength=int(value)).normalized()


@dataclass(frozen=True)
class AutoMosaicCandidate:
    """Clean-room representation of `PixMosaicObjDetGraphicItem::CachedObject` (`0x140336b20`)."""

    rect: PixelRect
    obj_type: int
    normalized_text: str = ""
    group_id: int = 0

    @property
    def is_privacy(self) -> bool:
        return int(self.obj_type) in PRIVACY_AUTO_MASK_TYPES

    @property
    def area(self) -> int:
        return max(1, self.rect.width * self.rect.height)


def load_auto_mosaic_state() -> AutoMosaicState:
    path = data_directory() / "auto_mosaic_state.json"
    try:
        if not path.is_file() or path.stat().st_size > 8192:
            return AutoMosaicState()
        raw = json.loads(path.read_text(encoding="utf-8"))
        if not isinstance(raw, dict):
            return AutoMosaicState()
        return AutoMosaicState(
            mode=str(raw.get("mode", "pixelate")),
            pixelate_strength=int(raw.get("pixelate_strength", DEFAULT_AUTO_MOSAIC_PIXELATE)),
            blur_strength=int(raw.get("blur_strength", DEFAULT_AUTO_MOSAIC_BLUR)),
            sync_enabled=bool(raw.get("sync_enabled", True)),
        ).normalized()
    except (OSError, ValueError, TypeError):
        return AutoMosaicState()


def save_auto_mosaic_state(state: AutoMosaicState) -> AutoMosaicState:
    normalized = state.normalized()
    path = data_directory() / "auto_mosaic_state.json"
    tmp = path.with_suffix(".json.tmp")
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        tmp.write_text(json.dumps(asdict(normalized), ensure_ascii=False, indent=2), encoding="utf-8")
        tmp.replace(path)
    except OSError:
        pass
    return normalized


def normalize_candidate_text(text: str) -> str:
    if not isinstance(text, str):
        return ""
    return _WHITESPACE_RE.sub(" ", text).strip()


def _char_visual_weight(ch: str) -> float:
    if ch.isspace():
        return 0.5
    code = ord(ch)
    if (
        0x2E80 <= code <= 0x9FFF
        or 0x3040 <= code <= 0x30FF
        or 0xAC00 <= code <= 0xD7AF
        or 0xFF01 <= code <= 0xFF60
    ):
        return 2.0
    return 1.0


def _substring_rect_in_line(line: OcrLine, start_idx: int, end_idx: int, origin_x: int, origin_y: int) -> PixelRect:
    text = line.text
    n = len(text)
    base_x = line.rect.x + origin_x
    base_y = line.rect.y + origin_y
    if n <= 0 or start_idx <= 0 and end_idx >= n:
        return PixelRect(base_x, base_y, max(2, line.rect.width), max(2, line.rect.height))

    # Try exact word-level span alignment when word boxes are available
    if line.words:
        cursor = 0
        hit_rects: list[PixelRect] = []
        for word in line.words:
            if not word.text:
                continue
            pos = text.find(word.text, cursor)
            if pos < 0:
                continue
            w_end = pos + len(word.text)
            cursor = w_end
            if w_end > start_idx and pos < end_idx:
                hit_rects.append(word.rect)
        if hit_rects and len(hit_rects) < len(line.words):
            min_x = min(r.x for r in hit_rects) + origin_x
            min_y = min(r.y for r in hit_rects) + origin_y
            max_r = max(r.right for r in hit_rects) + origin_x
            max_b = max(r.bottom for r in hit_rects) + origin_y
            if max_r - min_x >= 2 and max_b - min_y >= 2:
                # If the matched word still has extra prefix/suffix characters around the privacy span,
                # refine horizontally when all hits sit inside one single word token.
                if len(hit_rects) == 1:
                    pass
                else:
                    return PixelRect(min_x, min_y, max_r - min_x, max_b - min_y)

    weights = [_char_visual_weight(ch) for ch in text]
    total_w = sum(weights) or 1.0
    left_ratio = sum(weights[: max(0, start_idx)]) / total_w
    right_ratio = sum(weights[: min(n, end_idx)]) / total_w
    x0 = base_x + int(round(line.rect.width * left_ratio))
    x1 = base_x + int(round(line.rect.width * right_ratio))
    width = max(4, x1 - x0)
    if x0 + width > base_x + line.rect.width:
        width = max(2, base_x + line.rect.width - x0)
    return PixelRect(x0, base_y, max(2, width), max(2, line.rect.height))


def find_privacy_spans(text: str) -> list[tuple[int, int, int]]:
    """Return non-overlapping `(start, end, PrivacyObjectType)` spans in `text`."""
    if not text:
        return []
    raw_matches: list[tuple[int, int, int, int]] = []  # (priority, start, end, obj_type)
    for m in _EMAIL_RE.finditer(text):
        raw_matches.append((4, m.start(), m.end(), int(PrivacyObjectType.EMAIL)))
    for m in _ID_CARD_RE.finditer(text):
        raw_matches.append((4, m.start(), m.end(), int(PrivacyObjectType.ID_CARD)))
    for m in _CN_MOBILE_RE.finditer(text):
        raw_matches.append((3, m.start(), m.end(), int(PrivacyObjectType.PHONE)))
    for m in _LANDLINE_RE.finditer(text):
        raw_matches.append((3, m.start(), m.end(), int(PrivacyObjectType.PHONE)))
    for m in _IPV4_RE.finditer(text):
        raw_matches.append((2, m.start(), m.end(), int(PrivacyObjectType.FINANCIAL_OR_NET)))
    for m in _CN_PLATE_RE.finditer(text):
        raw_matches.append((2, m.start(), m.end(), int(PrivacyObjectType.FINANCIAL_OR_NET)))
    for m in _BANK_CARD_RE.finditer(text):
        digits_only = re.sub(r"\D", "", m.group(0))
        if 13 <= len(digits_only) <= 19:
            raw_matches.append((1, m.start(), m.end(), int(PrivacyObjectType.FINANCIAL_OR_NET)))

    # Sort by higher priority first, then longer span, then earlier start
    raw_matches.sort(key=lambda item: (-item[0], -(item[2] - item[1]), item[1]))
    accepted: list[tuple[int, int, int]] = []
    for _prio, s, e, obj_type in raw_matches:
        if any(not (e <= a_s or s >= a_e) for a_s, a_e, _ in accepted):
            continue
        accepted.append((s, e, obj_type))
    accepted.sort(key=lambda item: item[0])
    return accepted


def _rect_iou(a: PixelRect, b: PixelRect) -> float:
    inter = a.intersection(b)
    if inter is None:
        return 0.0
    inter_area = float(inter.width * inter.height)
    union_area = float(a.width * a.height + b.width * b.height) - inter_area
    return inter_area / union_area if union_area > 0.0 else 0.0


def _priority_weight(obj_type: int) -> int:
    """Match priority weights in `0x140336b20` (`{2,3,4,5,9}->4`, `{6,7}->3`, `{8}->1`, `{0,1}->0`)."""
    t = int(obj_type)
    if t in (2, 3, 4, 5, 9):
        return 4
    if t in (6, 7):
        return 3
    if t == 8:
        return 1
    return 0


def build_auto_mosaic_candidates(
    ocr_result: OcrResult | None,
    *,
    qrcodes: Sequence[DetectedQRCode] = (),
    selection: PixelRect,
) -> tuple[AutoMosaicCandidate, ...]:
    """Build clipped, deduplicated `AutoMosaicCandidate` list inside `selection` (`0x140336b20` + `0x140168700`)."""
    group_map: dict[str, int] = {}
    next_positive_group = 1
    next_unique_group = -1

    def assign_group(norm_text: str) -> int:
        nonlocal next_positive_group, next_unique_group
        key = norm_text.casefold()
        if not key:
            gid = next_unique_group
            next_unique_group -= 1
            return gid
        existing = group_map.get(key)
        if existing is not None:
            return existing
        gid = next_positive_group
        next_positive_group += 1
        group_map[key] = gid
        return gid

    raw_items: list[AutoMosaicCandidate] = []
    origin_x = selection.x
    origin_y = selection.y

    if ocr_result is not None:
        for line in ocr_result.lines:
            norm_line = normalize_candidate_text(line.text)
            if not norm_line:
                continue
            world_line = PixelRect(
                line.rect.x + origin_x,
                line.rect.y + origin_y,
                max(2, line.rect.width),
                max(2, line.rect.height),
            )
            clipped_line = world_line.intersection(selection)
            if clipped_line is not None and clipped_line.width >= 2 and clipped_line.height >= 2:
                raw_items.append(
                    AutoMosaicCandidate(
                        rect=clipped_line,
                        obj_type=int(PrivacyObjectType.TEXT_LINE),
                        normalized_text=norm_line,
                        group_id=assign_group(norm_line),
                    )
                )
            for s, e, p_type in find_privacy_spans(line.text):
                sub_text = normalize_candidate_text(line.text[s:e])
                sub_rect = _substring_rect_in_line(line, s, e, origin_x, origin_y).intersection(selection)
                if sub_rect is not None and sub_rect.width >= 2 and sub_rect.height >= 2:
                    raw_items.append(
                        AutoMosaicCandidate(
                            rect=sub_rect,
                            obj_type=int(p_type),
                            normalized_text=sub_text,
                            group_id=assign_group(sub_text),
                        )
                    )

    for qr in qrcodes:
        qx, qy, qw, qh = qr.bbox
        if qw < 2 or qh < 2:
            continue
        clipped_qr = PixelRect(int(qx), int(qy), int(qw), int(qh)).intersection(selection)
        if clipped_qr is not None and clipped_qr.width >= 2 and clipped_qr.height >= 2:
            norm_qr = normalize_candidate_text(qr.text)
            raw_items.append(
                AutoMosaicCandidate(
                    rect=clipped_qr,
                    obj_type=int(PrivacyObjectType.QRCODE),
                    normalized_text=norm_qr,
                    group_id=assign_group(norm_qr),
                )
            )

    # Deduplicate near-identical boxes keeping higher-priority privacy candidates (`0x140336b20` lines 729-893)
    kept: list[AutoMosaicCandidate] = []
    for cand in raw_items:
        replaced = False
        skip = False
        for idx, prev in enumerate(kept):
            if _rect_iou(cand.rect, prev.rect) >= 0.88:
                w_new = _priority_weight(cand.obj_type)
                w_old = _priority_weight(prev.obj_type)
                if w_new > w_old or (w_new == w_old and len(cand.normalized_text) > len(prev.normalized_text)):
                    kept[idx] = cand
                    replaced = True
                else:
                    skip = True
                break
        if not replaced and not skip:
            kept.append(cand)
    return tuple(kept)


def detect_auto_mosaic_candidates(
    selection_image: QImage,
    selection: PixelRect,
    *,
    ocr_detector: Callable[[QImage], OcrResult | None] | None = None,
    qrcode_detector: Callable[[QImage, int, int], Sequence[DetectedQRCode]] | None = None,
) -> tuple[AutoMosaicCandidate, ...]:
    """Run local OCR + QR detection on `selection_image` and build candidate blocks."""
    if selection_image.isNull() or selection.width < 2 or selection.height < 2:
        return ()
    ocr_res: OcrResult | None = None
    if ocr_detector is not None:
        ocr_res = ocr_detector(selection_image)
    else:
        from core.ocr_backend import recognize_text

        try:
            ocr_res = recognize_text(selection_image, "auto", normalize_text=False, strict_language=False)
        except Exception:
            ocr_res = None

    if qrcode_detector is not None:
        qrs = tuple(qrcode_detector(selection_image, selection.x, selection.y))
    else:
        try:
            qrs = tuple(detect_qrcodes_in_image(selection_image, origin_x=selection.x, origin_y=selection.y))
        except Exception:
            qrs = ()

    return build_auto_mosaic_candidates(ocr_res, qrcodes=qrs, selection=selection)


def initial_masked_rects(
    candidates: Sequence[AutoMosaicCandidate],
    *,
    auto_process_privacy: bool,
) -> tuple[PixelRect, ...]:
    """Compute initial masked rect list per `0x14016ca40` (`if (DAT_14062c589 != 0)`)."""
    if not auto_process_privacy:
        return ()
    seen: set[PixelRect] = set()
    ordered: list[PixelRect] = []
    for cand in candidates:
        if cand.is_privacy and cand.rect not in seen:
            seen.add(cand.rect)
            ordered.append(cand.rect)
    return tuple(ordered)


def hit_test_auto_mosaic_candidate(
    candidates: Sequence[AutoMosaicCandidate],
    point: tuple[int, int],
) -> int | None:
    """Return index of best-matching candidate under `point` (preferring tighter/higher-priority boxes)."""
    px, py = int(point[0]), int(point[1])
    hits: list[tuple[int, int, int]] = []  # (-priority_weight, area, index)
    for idx, cand in enumerate(candidates):
        if cand.rect.x <= px < cand.rect.right and cand.rect.y <= py < cand.rect.bottom:
            hits.append((-_priority_weight(cand.obj_type), cand.area, idx))
    if not hits:
        return None
    hits.sort()
    return hits[0][2]


def toggle_auto_mosaic_candidate(
    candidates: Sequence[AutoMosaicCandidate],
    current_masked: Sequence[PixelRect],
    clicked_index: int,
    *,
    sync_enabled: bool = True,
) -> tuple[PixelRect, ...]:
    """Toggle mask on `clicked_index` (and identical-text peers when `sync_enabled` is True, `0x14016cfb0`)."""
    if clicked_index < 0 or clicked_index >= len(candidates):
        return tuple(current_masked)
    target = candidates[clicked_index]
    masked_set = set(current_masked)
    turn_on = target.rect not in masked_set

    if sync_enabled and target.group_id > 0:
        affected = [c.rect for c in candidates if c.group_id == target.group_id]
    else:
        affected = [target.rect]

    updated: list[PixelRect] = list(current_masked)
    if turn_on:
        for r in affected:
            if r not in masked_set:
                masked_set.add(r)
                updated.append(r)
    else:
        remove_set = set(affected)
        updated = [r for r in updated if r not in remove_set]
    return tuple(updated)


def paint_auto_mosaic_guides(
    painter: QPainter,
    candidates: Sequence[AutoMosaicCandidate],
    masked_rects: Iterable[PixelRect],
    *,
    hovered_index: int | None = None,
) -> None:
    """Paint interactive candidate frames & hover tooltip on overlay/pin only (never on exported image)."""
    if not candidates:
        return
    masked_set = set(masked_rects)
    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)

    for idx, cand in enumerate(candidates):
        box = QRectF(cand.rect.x, cand.rect.y, cand.rect.width, cand.rect.height)
        is_masked = cand.rect in masked_set
        is_hovered = idx == hovered_index

        if cand.is_privacy:
            base_color = QColor("#f97316")  # Warm orange for privacy entities (`0x140168d70`)
        else:
            base_color = QColor("#1677ff")  # Accent blue for general text blocks

        pen = QPen(
            base_color,
            1.8 if is_hovered else 1.2,
            Qt.PenStyle.SolidLine if (is_masked or is_hovered) else Qt.PenStyle.DashLine,
        )
        painter.setPen(pen)
        if is_hovered:
            fill = QColor(base_color)
            fill.setAlpha(42)
            painter.setBrush(fill)
        else:
            painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawRoundedRect(box, 2.5, 2.5)

    if hovered_index is not None and 0 <= hovered_index < len(candidates):
        hc = candidates[hovered_index]
        font = label_font(9)
        metrics = QFontMetricsF(font)
        tw = metrics.horizontalAdvance(AUTO_MOSAIC_HOVER_TIP) + 14.0
        th = max(20.0, metrics.height() + 6.0)
        tx = float(hc.rect.x)
        ty = float(hc.rect.y) - th - 4.0
        if ty < 0.0:
            ty = float(hc.rect.bottom) + 4.0
        tip_rect = QRectF(tx, ty, tw, th)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor(24, 24, 27, 216))
        painter.drawRoundedRect(tip_rect, 4.0, 4.0)
        painter.setFont(font)
        painter.setPen(QColor("#ffffff"))
        painter.drawText(tip_rect, Qt.AlignmentFlag.AlignCenter, AUTO_MOSAIC_HOVER_TIP)

    painter.restore()
