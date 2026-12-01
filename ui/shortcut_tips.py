"""Screen-corner translucent shortcut tips panel (WA_TransparentForMouseEvents)."""
import math

from PySide6.QtCore import QEasingCurve, QPoint, QRectF, QVariantAnimation, Qt
from PySide6.QtGui import QColor, QFontMetricsF, QPainter
from PySide6.QtWidgets import QWidget

from core.geometry import PixelRect
from core.shortcut_tips import shortcut_tip_rows, shortcut_tips_corner_rect
from ui.theme import label_font


PANEL_BG = QColor(0, 0, 0, 200)
KEYCAP_BG = QColor("#EBEBEC")
KEYCAP_FG = QColor("#000000")
DESC_FG = QColor("#FFFFFF")
SEP_FG = QColor(220, 220, 220)

PAD_X = 10
PAD_Y = 8
COL_GAP = 12
ROW_HEIGHT = 22
KEYCAP_PAD_X = 5
KEYCAP_HEIGHT = 17
KEYCAP_RADIUS = 3.0
PANEL_RADIUS = 8.0


class ShortcutTipsWidget(QWidget):
    def __init__(self, overlay: QWidget) -> None:
        super().__init__(overlay)
        self.overlay = overlay
        self.rows: tuple[tuple[tuple[str, ...], str], ...] = ()
        self.target_rect: PixelRect | None = None
        self._key_font = label_font(8.5, bold=True)
        self._key_metrics = QFontMetricsF(self._key_font)
        self._text_font = label_font(9)
        self._text_metrics = QFontMetricsF(self._text_font)

        self.setObjectName("shortcutTipsWidget")
        self.setAccessibleName("快捷键提示")
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, True)

        self._move_anim = QVariantAnimation(self)
        self._move_anim.setDuration(220)
        self._move_anim.setEasingCurve(QEasingCurve.Type.OutCubic)
        self._move_anim.valueChanged.connect(self._on_anim_value)
        self.hide()

    def _on_anim_value(self, value) -> None:
        if isinstance(value, QPoint):
            self.move(value)

    def _keys_row_width(self, keys: tuple[str, ...]) -> float:
        if not keys:
            return 0.0
        sep_w = self._text_metrics.horizontalAdvance(" / ")
        total = sum(self._key_metrics.horizontalAdvance(k) + KEYCAP_PAD_X * 2 for k in keys)
        total += sep_w * (len(keys) - 1)
        return total

    def measure_size(self, rows: tuple[tuple[tuple[str, ...], str], ...]) -> tuple[int, int]:
        if not rows:
            return (0, 0)
        max_key_w = max(self._keys_row_width(keys) for keys, _ in rows)
        max_desc_w = max(self._text_metrics.horizontalAdvance(desc) for _, desc in rows)
        width = math.ceil(PAD_X * 2 + max_key_w + COL_GAP + max_desc_w)
        height = PAD_Y * 2 + ROW_HEIGHT * len(rows)
        return (width, height)

    def hide_panel(self) -> None:
        self._move_anim.stop()
        self.target_rect = None
        if self.isVisible():
            self.hide()

    def sync_placement(
        self,
        *,
        rows: tuple[tuple[tuple[str, ...], str], ...],
        screen_rect: PixelRect,
        cursor_local: tuple[int, int],
        avoid_rects: tuple[PixelRect, ...],
        avoid_enabled: bool,
        animate: bool,
    ) -> None:
        if not rows:
            self.rows = ()
            self.hide_panel()
            return
        rows_changed = rows != self.rows
        self.rows = rows
        panel_size = self.measure_size(rows)
        target = shortcut_tips_corner_rect(
            screen_rect,
            panel_size,
            cursor_local,
            avoid_rects,
            avoid_enabled=avoid_enabled,
        )
        if target is None:
            self.hide_panel()
            return

        same_size = self.isVisible() and self.width() == target.width and self.height() == target.height
        if animate and same_size and not rows_changed:
            if self.target_rect == target:
                if self._move_anim.state() == QVariantAnimation.State.Running:
                    return
                if self.x() == target.x and self.y() == target.y:
                    return
            self._move_anim.stop()
            self.target_rect = target
            if self.x() != target.x or self.y() != target.y:
                self._move_anim.setStartValue(self.pos())
                self._move_anim.setEndValue(QPoint(target.x, target.y))
                self._move_anim.start()
            self.raise_()
            return

        self._move_anim.stop()
        self.target_rect = target
        self.setGeometry(target.x, target.y, target.width, target.height)
        self.show()
        self.raise_()
        self.update()

    def paintEvent(self, event) -> None:
        if not self.rows:
            return
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(PANEL_BG)
        painter.drawRoundedRect(QRectF(0, 0, self.width(), self.height()), PANEL_RADIUS, PANEL_RADIUS)

        max_key_w = max(self._keys_row_width(keys) for keys, _ in self.rows)
        desc_x = PAD_X + max_key_w + COL_GAP
        sep_text = " / "
        sep_w = self._text_metrics.horizontalAdvance(sep_text)

        for idx, (keys, desc) in enumerate(self.rows):
            row_top = PAD_Y + idx * ROW_HEIGHT
            row_w = self._keys_row_width(keys)
            cur_x = PAD_X + (max_key_w - row_w)
            cap_top = row_top + (ROW_HEIGHT - KEYCAP_HEIGHT) * 0.5

            for k_idx, key_text in enumerate(keys):
                if k_idx > 0:
                    painter.setFont(self._text_font)
                    painter.setPen(SEP_FG)
                    painter.drawText(
                        QRectF(cur_x, row_top, sep_w, ROW_HEIGHT),
                        Qt.AlignmentFlag.AlignCenter,
                        sep_text,
                    )
                    cur_x += sep_w
                cap_w = self._key_metrics.horizontalAdvance(key_text) + KEYCAP_PAD_X * 2
                cap_rect = QRectF(cur_x, cap_top, cap_w, KEYCAP_HEIGHT)
                painter.setPen(Qt.PenStyle.NoPen)
                painter.setBrush(KEYCAP_BG)
                painter.drawRoundedRect(cap_rect, KEYCAP_RADIUS, KEYCAP_RADIUS)
                painter.setFont(self._key_font)
                painter.setPen(KEYCAP_FG)
                painter.drawText(cap_rect, Qt.AlignmentFlag.AlignCenter, key_text)
                cur_x += cap_w

            painter.setFont(self._text_font)
            painter.setPen(DESC_FG)
            painter.drawText(
                QRectF(desc_x, row_top, max(1.0, self.width() - desc_x - PAD_X), ROW_HEIGHT),
                Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft,
                desc,
            )
        painter.end()
