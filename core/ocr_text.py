"""Independent OCR text formatting from the bounded mechanism specification.

Implements smart paragraph merging, multi-column reading order, vertical column
sorting (right-to-left / left-to-right), contextual CJK/Latin punctuation, and
nested quote pairing per docs/research/ocr-layout-punctuation-and-languages.md.
"""
from __future__ import annotations

from dataclasses import dataclass
import re
from statistics import median
from typing import TYPE_CHECKING

from core.geometry import PixelRect

if TYPE_CHECKING:
    from core.ocr import OcrResult

_CJK = re.compile(
    r'[\u3040-\u30ff\u3100-\u312f\u31a0-\u31bf\u31f0-\u31ff\u3400-\u9fff\U00020000-\U0003134f]'
)
_WS = re.compile(r'\s+')
_HALF = dict(
    zip(
        '、。〈〉《》【】〔〕！（），．／：；＜＞？＠［＼］～',
        ',.<><>[][]!(),./:;<>?@[' + '\\' + ']~',
    )
)
_FULL = dict(zip('!(),.:;<>?[]~', '！（），。：；《》？【】～'))
_QUOTES = {'“': '"', '”': '"', '＂': '"', '‘': "'", '’': "'", '＇': "'"}
_CORNER_QUOTES_HALF = {'「': '"', '」': '"', '『': "'", '』': "'"}
_OPEN_QUOTE_CTX = set('([{\u3008\u300a\u300c\u300e\u3010\u3014\uff08\uff3b\uff5b\u201c\u2018')
_CLOSE_QUOTE_CTX = set(
    ')]}\u3009\u300b\u300d\u300f\u3011\u3015\uff09\uff3d\uff5d,.:;!?，。：；！？、'
)
_SENTENCE = set('!,.:;?。，：；？！')
_PARA_TERMINATORS = set('.!?。！？：:;；…')
_CLOSING_WRAPPERS = set('"\'”’」』）)]】》〉')
_TOKEN = re.compile(r'[^\s\u3040-\u30ff\u3100-\u312f\u31a0-\u31bf\u3400-\u9fff]+')
_VERSION_OR_IP = re.compile(r'^[vV]?\d+(?:[.。．]\d+){2,}(?:[:：]\d+)?$')


@dataclass(frozen=True)
class FormattedOcrText:
    text: str
    origins: tuple[int, ...] = ()


@dataclass(frozen=True)
class OcrParagraph:
    text: str
    rect: PixelRect | None
    line_height: int | None


def _join_runs(left: FormattedOcrText, right: FormattedOcrText, rendered: str) -> FormattedOcrText:
    if not left.origins and not right.origins:
        return FormattedOcrText(rendered)
    prefix = len(rendered) - len(right.text)
    retained = min(prefix, len(left.text))
    origins = left.origins[:retained] + (-1,) * (prefix - retained) + right.origins
    return FormattedOcrText(rendered, origins)


def _concat_runs(left: FormattedOcrText, right: FormattedOcrText, separator: str) -> FormattedOcrText:
    return _join_runs(left, right, left.text + separator + right.text)


def _wrap_runs(left: FormattedOcrText, right: FormattedOcrText) -> FormattedOcrText:
    return _join_runs(left, right, _join_wrapped_lines(left.text, right.text))


@dataclass(frozen=True)
class _LineBox:
    index: int
    text: str
    x: float
    y: float
    right: float
    bottom: float
    width: float
    height: float
    origins: tuple[int, ...] = ()

    @property
    def run(self) -> FormattedOcrText:
        return FormattedOcrText(self.text, self.origins)

    @property
    def cx(self) -> float:
        return (self.x + self.right) * 0.5

    @property
    def cy(self) -> float:
        return (self.y + self.bottom) * 0.5


def _protected_tokens(text):
    protected = set()
    for match in _TOKEN.finditer(text):
        token = match.group()
        stripped = token.strip('()（）[]【】"\'“”‘’「」『』,，;；')
        if (
            re.search(r'[:：]//|[:：][\\＼/]|[@＠]', token)
            or token.lower().startswith(('www.', 'www。'))
            or (stripped and _VERSION_OR_IP.match(stripped))
        ):
            protected.update(range(match.start(), match.end()))
    return protected


def _contextual_parentheses(text):
    chars = list(text)
    stack, pairs = [], []
    for index, char in enumerate(text):
        if char in '(（':
            stack.append(index)
        elif char in ')）':
            if stack:
                pairs.append((stack.pop(), index))
            else:
                pairs.append((index, index))
    pairs.extend((index, index) for index in stack)
    for start, end in pairs:
        before = text[:start].rstrip()[-1:]
        after = text[end + 1 :].lstrip()[:1]
        wide = bool(_CJK.search(text[start + 1 : end] + before + after))
        for index in {start, end}:
            opening = text[index] in '(（'
            chars[index] = ('（' if opening else '）') if wide else ('(' if opening else ')')
    return ''.join(chars)


def process_punctuation(text, mode):
    return _format_punctuation(FormattedOcrText(text), mode).text


def _format_punctuation(run: FormattedOcrText, mode: int) -> FormattedOcrText:
    text = run.text
    if mode not in (0, 1, 2):
        raise ValueError('未知标点模式')
    if mode == 0:
        return FormattedOcrText(_contextual_parentheses(text), run.origins)
    protected = _protected_tokens(text)
    result = []
    origins = []
    quote_open = {'"': True, "'": True}
    index = 0
    while index < len(text):
        char = text[index]
        origin = run.origins[index] if run.origins else -1
        before = text[index - 1 : index]
        after = text[index + 1 : index + 2]
        numeric = before.isdigit() and after.isdigit() and char in '.,:。，．：'
        domain = bool(
            before
            and after
            and before.isascii()
            and before.isalnum()
            and after.isalnum()
            and char in '.。．'
        )
        if numeric or domain or index in protected:
            converted = _HALF.get(char, char)
        elif char in _CORNER_QUOTES_HALF:
            converted = _CORNER_QUOTES_HALF[char] if mode == 1 else char
        elif char in '"\'“”‘’＂＇':
            quote = _QUOTES.get(char, char)
            apostrophe = (
                quote == "'"
                and before.isascii()
                and before.isalnum()
                and after.isascii()
                and after.isalnum()
            )
            if mode == 1 or apostrophe:
                converted = quote
            else:
                if char in '“‘':
                    opening = True
                elif char in '”’':
                    opening = False
                elif not before or before.isspace() or before in _OPEN_QUOTE_CTX:
                    opening = True
                elif not after or after.isspace():
                    opening = False
                elif not quote_open[quote] and after in _CLOSE_QUOTE_CTX:
                    opening = False
                else:
                    opening = quote_open[quote]
                converted = (
                    ('“' if opening else '”') if quote == '"' else ('‘' if opening else '’')
                )
                quote_open[quote] = not opening
        elif char == '…' or (mode == 2 and text.startswith('...', index)):
            match = re.match(r'…+|\.{3,}', text[index:])
            converted = '...' if mode == 1 else '……'
            index += len(match.group()) - 1
        elif char == '—':
            match = re.match('—+', text[index:])
            converted = '—' if mode == 1 else '——'
            index += len(match.group()) - 1
        else:
            converted = _HALF.get(char, char) if mode == 1 else _FULL.get(char, char)
        result.append(converted)
        if run.origins:
            origins.extend((origin,) * len(converted))
        if (
            converted != char
            and converted in _SENTENCE
            and index not in protected
            and not numeric
            and not domain
        ):
            if mode == 1 and after.isalnum():
                result.append(' ')
                if run.origins:
                    origins.append(-1)
            elif mode == 2 and after == ' ':
                index += 1
        index += 1
    return FormattedOcrText(''.join(result), tuple(origins))


def _ends_with_sentence_stop(text: str) -> bool:
    stripped = text.rstrip()
    while stripped and stripped[-1] in _CLOSING_WRAPPERS:
        stripped = stripped[:-1].rstrip()
    return bool(stripped and stripped[-1] in _PARA_TERMINATORS)


def _join_wrapped_lines(prev_text: str, next_text: str) -> str:
    if not prev_text:
        return next_text
    if not next_text:
        return prev_text
    if (
        len(prev_text) >= 2
        and prev_text[-1] == '-'
        and prev_text[-2].isascii()
        and prev_text[-2].isalpha()
        and next_text[0].isascii()
        and next_text[0].islower()
    ):
        return prev_text[:-1] + next_text
    last_ch = prev_text[-1]
    first_ch = next_text[0]
    if _CJK.search(last_ch) or _CJK.search(first_ch):
        return prev_text + next_text
    if last_ch in '（([【《〈「『“‘' or first_ch in '）)]】》〉」』”’，。！？；：、':
        return prev_text + next_text
    return f'{prev_text} {next_text}'


def _extract_line_boxes(result, *, mapped: bool = False) -> tuple[list[_LineBox], bool]:
    boxes: list[_LineBox] = []
    has_geometry = True
    source_position = 0
    for idx, line in enumerate(getattr(result, 'lines', ()) or ()):
        if not line.text:
            continue
        source_position += bool(source_position)
        start = source_position + len(line.text) - len(line.text.lstrip())
        source_position += len(line.text)
        text = line.text.strip()
        if not text:
            continue
        origins = tuple(range(start, start + len(text))) if mapped else ()
        rect = getattr(line, 'rect', None)
        if rect is None or getattr(rect, 'width', 0) <= 0 or getattr(rect, 'height', 0) <= 0:
            has_geometry = False
            boxes.append(_LineBox(idx, text, 0.0, float(idx * 24), 100.0, float(idx * 24 + 20), 0.0, 0.0, origins))
        else:
            x = float(rect.x)
            y = float(rect.y)
            w = float(rect.width)
            h = float(rect.height)
            boxes.append(_LineBox(idx, text, x, y, x + w, y + h, w, h, origins))
    return boxes, has_geometry


def _is_vertical_box(box: _LineBox) -> bool:
    if box.width <= 0 or box.height <= 0:
        return False
    compact_len = len(_WS.sub('', box.text))
    return compact_len >= 2 and box.height > box.width * 1.6


def _vertical_overlap_exists(left_group: list[_LineBox], right_group: list[_LineBox]) -> bool:
    l_top = min(b.y for b in left_group)
    l_bottom = max(b.bottom for b in left_group)
    r_top = min(b.y for b in right_group)
    r_bottom = max(b.bottom for b in right_group)
    return min(l_bottom, r_bottom) > max(l_top, r_top)


def _split_horizontal_columns(boxes: list[_LineBox]) -> list[list[_LineBox]]:
    if len(boxes) < 3:
        return [boxes] if boxes else []
    heights = [b.height for b in boxes if b.height > 0]
    med_h = float(median(heights)) if heights else 20.0
    min_gutter = max(1.8 * med_h, 24.0)

    best_cut = None
    best_gap = 0.0
    candidate_rights = sorted({b.right for b in boxes})
    for gx0 in candidate_rights:
        right_candidates = [b.x for b in boxes if b.x >= gx0 + min_gutter]
        if not right_candidates:
            continue
        gx1 = min(right_candidates)
        gap = gx1 - gx0
        if gap < min_gutter:
            continue
        left_part = [b for b in boxes if b.right <= gx0 + 1e-3]
        right_part = [b for b in boxes if b.x >= gx1 - 1e-3]
        spanning = [b for b in boxes if b.x < gx0 + 1e-3 and b.right > gx1 - 1e-3]
        if not left_part or not right_part:
            continue
        if len(left_part) < 2 and len(right_part) < 2:
            continue
        if not _vertical_overlap_exists(left_part, right_part):
            continue
        if len(spanning) >= min(len(left_part), len(right_part)):
            continue
        col_top = min(min(b.y for b in left_part), min(b.y for b in right_part))
        col_bottom = max(max(b.bottom for b in left_part), max(b.bottom for b in right_part))
        if any(col_top < s.cy < col_bottom for s in spanning):
            continue
        if gap > best_gap:
            best_gap = gap
            best_cut = (gx0, gx1, left_part, right_part, spanning)

    if best_cut is None:
        return [boxes]

    _, _, left_part, right_part, spanning = best_cut
    col_top = min(min(b.y for b in left_part), min(b.y for b in right_part))
    header = [s for s in spanning if s.cy <= col_top]
    footer = [s for s in spanning if s.cy > col_top]
    ordered_columns: list[list[_LineBox]] = []
    if header:
        ordered_columns.append(sorted(header, key=lambda b: (b.y, b.x)))
    ordered_columns.extend(_split_horizontal_columns(left_part))
    ordered_columns.extend(_split_horizontal_columns(right_part))
    if footer:
        ordered_columns.append(sorted(footer, key=lambda b: (b.y, b.x)))
    return ordered_columns


def _build_visual_rows(col_boxes: list[_LineBox]) -> list[_LineBox]:
    if not col_boxes:
        return []
    sorted_boxes = sorted(col_boxes, key=lambda b: (b.y, b.x, b.index))
    row_clusters: list[list[_LineBox]] = []
    for box in sorted_boxes:
        placed = False
        for cluster in reversed(row_clusters[-3:]):
            ref_y = sum(item.cy for item in cluster) / len(cluster)
            ref_h = sum(item.height for item in cluster) / len(cluster)
            min_h = min(box.height, ref_h)
            if min_h > 0 and abs(box.cy - ref_y) <= 0.45 * min_h:
                if all(
                    min(box.right, other.right) - max(box.x, other.x) <= 0.25 * min_h
                    for other in cluster
                ):
                    cluster.append(box)
                    placed = True
                    break
        if not placed:
            row_clusters.append([box])

    visual_rows: list[_LineBox] = []
    for idx, cluster in enumerate(row_clusters):
        cluster.sort(key=lambda b: (b.x, b.index))
        merged = cluster[0].run
        for prev_item, curr_item in zip(cluster, cluster[1:]):
            gap = curr_item.x - prev_item.right
            avg_h = (prev_item.height + curr_item.height) * 0.5
            if (
                gap <= 0.35 * avg_h
                and (_CJK.search(prev_item.text[-1:]) or _CJK.search(curr_item.text[:1]))
            ):
                merged = _concat_runs(merged, curr_item.run, '')
            else:
                merged = _concat_runs(merged, curr_item.run, ' ')
        x0 = min(b.x for b in cluster)
        y0 = min(b.y for b in cluster)
        x1 = max(b.right for b in cluster)
        y1 = max(b.bottom for b in cluster)
        visual_rows.append(_LineBox(idx, merged.text, x0, y0, x1, y1, x1 - x0, y1 - y0, merged.origins))
    return visual_rows


def _group_paragraph_rows(rows: list[_LineBox]) -> list[list[_LineBox]]:
    if not rows:
        return []
    if len(rows) == 1:
        return [rows]
    heights = [r.height for r in rows if r.height > 0]
    if not heights:
        return [[r] for r in rows]
    med_h = float(median(heights))
    col_left = min(r.x for r in rows)
    col_right = max(r.right for r in rows)
    if col_right - col_left < 3.0 * med_h:
        return [[r] for r in rows]

    paragraphs = [[rows[0]]]
    prev = rows[0]
    for curr in rows[1:]:
        avg_h = (prev.height + curr.height) * 0.5
        v_gap = curr.y - prev.bottom
        similar_height = max(prev.height, curr.height) <= 1.35 * max(min(prev.height, curr.height), 1.0)
        compact_spacing = -0.25 * avg_h <= v_gap <= 0.45 * avg_h
        reaches_margin = prev.right >= col_right - 1.8 * avg_h
        not_indented_new_para = curr.x <= col_left + 1.2 * avg_h
        if (
            similar_height
            and compact_spacing
            and reaches_margin
            and not_indented_new_para
            and not _ends_with_sentence_stop(prev.text)
        ):
            paragraphs[-1].append(curr)
        else:
            paragraphs.append([curr])
        prev = curr
    return paragraphs


def _join_paragraph_rows(rows: list[_LineBox]) -> FormattedOcrText:
    paragraph = rows[0].run
    for row in rows[1:]:
        paragraph = _wrap_runs(paragraph, row.run)
    return paragraph


def located_ocr_paragraphs(result: OcrResult) -> tuple[OcrParagraph, ...]:
    """Group wrapped horizontal OCR rows while retaining their image coordinates."""
    boxes, has_geometry = _extract_line_boxes(result)
    if not has_geometry:
        return tuple(
            OcrParagraph(line.text, line.rect, line.rect.height if line.rect else None)
            for line in result.lines if line.text.strip()
        )

    horizontal = [box for box in boxes if not _is_vertical_box(box)]
    vertical = [box for box in boxes if _is_vertical_box(box)]
    groups = [
        group
        for column in _split_horizontal_columns(horizontal)
        for group in _group_paragraph_rows(sorted(column, key=lambda box: (box.y, box.x, box.index)))
    ]
    groups.extend([box] for box in vertical)

    paragraphs = []
    for group in groups:
        rect = PixelRect.union(
            PixelRect(int(row.x), int(row.y), int(row.width), int(row.height))
            for row in group
        )
        text = _join_paragraph_rows(group).text
        paragraphs.append(OcrParagraph(text, rect, int(median(row.height for row in group))))
    return tuple(paragraphs)


def _format_vertical_boxes(boxes: list[_LineBox], layout: int, vertical_order: int) -> list[FormattedOcrText]:
    if not boxes:
        return []
    widths = [b.width for b in boxes if b.width > 0]
    med_w = float(median(widths)) if widths else 24.0
    sorted_by_x = sorted(boxes, key=lambda b: (b.cx, b.y))
    col_clusters: list[list[_LineBox]] = []
    for box in sorted_by_x:
        placed = False
        for cluster in col_clusters:
            ref_cx = sum(item.cx for item in cluster) / len(cluster)
            ref_w = sum(item.width for item in cluster) / len(cluster)
            min_w = min(box.width, ref_w)
            overlap = min(box.right, max(i.right for i in cluster)) - max(
                box.x, min(i.x for i in cluster)
            )
            if overlap >= 0.35 * min_w or abs(box.cx - ref_cx) <= 0.55 * max(min_w, 1.0):
                cluster.append(box)
                placed = True
                break
        if not placed:
            col_clusters.append([box])

    for cluster in col_clusters:
        cluster.sort(key=lambda b: (b.y, b.index))

    if vertical_order == 0:
        col_clusters.sort(
            key=lambda c: (-(sum(i.cx for i in c) / len(c)), min(i.y for i in c))
        )
    else:
        col_clusters.sort(
            key=lambda c: (sum(i.cx for i in c) / len(c), min(i.y for i in c))
        )

    if layout == 2:
        return [item.run for cluster in col_clusters for item in cluster]

    merged_cols: list[_LineBox] = []
    for idx, cluster in enumerate(col_clusters):
        col = cluster[0].run
        prev_item = cluster[0]
        for curr_item in cluster[1:]:
            v_gap = curr_item.y - prev_item.bottom
            if v_gap <= 0.6 * med_w and not _ends_with_sentence_stop(prev_item.text):
                col = _wrap_runs(col, curr_item.run)
            else:
                col = _concat_runs(col, curr_item.run, '\n' if layout == 0 else ' ')
            prev_item = curr_item
        x0 = min(i.x for i in cluster)
        y0 = min(i.y for i in cluster)
        x1 = max(i.right for i in cluster)
        y1 = max(i.bottom for i in cluster)
        merged_cols.append(_LineBox(idx, col.text, x0, y0, x1, y1, x1 - x0, y1 - y0, col.origins))

    if layout == 1 or len(merged_cols) <= 1:
        return [c.run for c in merged_cols]

    block_top = min(c.y for c in merged_cols)
    block_bottom = max(c.bottom for c in merged_cols)
    paragraphs = [merged_cols[0].run]
    prev_col = merged_cols[0]
    for curr_col in merged_cols[1:]:
        h_gap = (
            prev_col.x - curr_col.right if vertical_order == 0 else curr_col.x - prev_col.right
        )
        prev_chars = len(_WS.sub('', prev_col.text))
        reaches_bottom = prev_col.bottom >= block_bottom - 1.5 * med_w
        not_indented_top = curr_col.y <= block_top + 1.2 * med_w
        if (
            -0.25 * med_w <= h_gap <= 1.6 * med_w
            and prev_chars >= 4
            and reaches_bottom
            and not_indented_top
            and '\n' not in prev_col.text
            and not _ends_with_sentence_stop(prev_col.text)
        ):
            paragraphs[-1] = _wrap_runs(paragraphs[-1], curr_col.run)
        else:
            paragraphs.append(curr_col.run)
        prev_col = curr_col
    return paragraphs


def format_ocr_result(result, layout=0, punctuation=0, remove_spaces=False, vertical_order=0):
    return _format_result(result, layout, punctuation, remove_spaces, vertical_order, mapped=False).text


def format_ocr_with_sources(result, layout=0, punctuation=0, remove_spaces=False, vertical_order=0):
    """Format OCR while retaining offsets into the raw source text for each output character."""
    return _format_result(result, layout, punctuation, remove_spaces, vertical_order, mapped=True)


def _format_result(result, layout, punctuation, remove_spaces, vertical_order, *, mapped):
    if layout not in (0, 1, 2):
        raise ValueError('未知文本布局')
    if vertical_order not in (0, 1):
        raise ValueError('未知竖排方向')
    boxes, has_geometry = _extract_line_boxes(result, mapped=mapped)
    if not boxes:
        return FormattedOcrText('')

    if not has_geometry:
        segments = [b.run for b in boxes]
    else:
        h_boxes = [b for b in boxes if not _is_vertical_box(b)]
        v_boxes = [b for b in boxes if _is_vertical_box(b)]
        segments: list[FormattedOcrText] = []
        for col in _split_horizontal_columns(h_boxes):
            rows = _build_visual_rows(col)
            if layout == 0:
                segments.extend(
                    _join_paragraph_rows(group) for group in _group_paragraph_rows(rows)
                )
            else:
                segments.extend(r.run for r in rows)
        segments.extend(_format_vertical_boxes(v_boxes, layout, vertical_order))

    separator = ' ' if layout == 1 else '\n'
    text = separator.join(segment.text for segment in segments)
    origins = []
    if mapped:
        for index, segment in enumerate(segments):
            if index:
                origins.append(-1)
            origins.extend(segment.origins)
    output = _format_punctuation(FormattedOcrText(text, tuple(origins)), punctuation)
    if not remove_spaces:
        return output
    keep = [index for index, char in enumerate(output.text) if not char.isspace() or char in '\r\n']
    return FormattedOcrText(
        ''.join(output.text[index] for index in keep),
        tuple(output.origins[index] for index in keep) if mapped else (),
    )


class OcrTextAlignment:
    """Maps UTF-16 editor positions back to the actual OCR selection polygons."""

    def __init__(self, positions=()):
        self.positions = list(positions)

    @classmethod
    def from_formatted(cls, result: FormattedOcrText, selection_data):
        source_units = [-1] * len(selection_data.text)
        for index, unit in enumerate(selection_data.units):
            source_units[unit.start:unit.end] = [index] * (unit.end - unit.start)
        aligned = []
        for char, origin in zip(result.text, result.origins):
            unit = source_units[origin] if 0 <= origin < len(source_units) else -1
            aligned.extend((unit,) * (2 if ord(char) > 0xffff else 1))
        return cls(aligned)

    def replace(self, start: int, removed: int, added: int) -> None:
        self.positions[start:start + removed] = [-1] * added

    def units_at(self, start: int, end: int, *, caret: bool = False) -> tuple[int, ...]:
        if start == end and caret and self.positions:
            start = min(start, len(self.positions) - 1)
            end = start + 1
        return tuple(sorted({index for index in self.positions[start:end] if index >= 0}))

    def editor_ranges(self, selected: tuple[int, ...]) -> tuple[tuple[int, int], ...]:
        candidates = set(selected)
        ranges = []
        start = end = None
        for pos, index in enumerate(self.positions):
            if index in candidates:
                if start is None:
                    start = pos
                end = pos + 1
            elif index >= 0 and start is not None:
                ranges.append((start, end))
                start = end = None
        if start is not None:
            ranges.append((start, end))
        return tuple(ranges)


def selected_editor_text(editor):
    cursor = editor.textCursor()
    text = cursor.selectedText() if cursor.hasSelection() else editor.toPlainText()
    return text.replace('\u2028', '\n').replace('\u2029', '\n'), cursor.hasSelection()
