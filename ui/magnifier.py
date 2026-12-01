"""Independent screenshot magnifier widget (WA_TransparentForMouseEvents)."""
from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QFontMetricsF, QImage, QPainter, QPen
from PySide6.QtWidgets import QWidget

from core.geometry import PixelRect
from core.magnifier import (
    MagnifierContent,
    RELATIVE_COORD_COLOR,
    ZOOM_COLUMNS,
    ZOOM_ROWS,
    format_magnifier_coordinate,
    magnifier_grid,
    magnifier_hints,
)
from ui.selection_info import SELECTION_BLUE
from ui.theme import label_font


def _draw_double_border(painter: QPainter, x, y, width, height):
    if width < 4 or height < 4:
        return
    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, False)
    painter.setBrush(Qt.BrushStyle.NoBrush)
    painter.setPen(QPen(QColor("#000000"), 1))
    painter.drawRect(QRectF(x, y, width - 1, height - 1))
    painter.setPen(QPen(QColor("#ffffff"), 1))
    painter.drawRect(QRectF(x + 1, y + 1, width - 3, height - 3))
    painter.restore()


class MagnifierWidget(QWidget):
    def __init__(self, overlay):
        super().__init__(overlay)
        self.overlay = overlay
        self._value_font = label_font(9)
        self._value_metrics = QFontMetricsF(self._value_font)
        self._hint_font = label_font(8.5)
        self.setObjectName("magnifierWidget")
        self.setAccessibleName("像素放大镜")
        self.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents, True)
        self.hide()

    @staticmethod
    def _sample_patch(session, px, py, columns=ZOOM_COLUMNS, rows=ZOOM_ROWS):
        area = PixelRect(px - columns//2, py - rows//2, columns, rows)
        for frame in session.frames:
            physical = frame.mapping.physical
            if area.intersection(physical) == area:
                patch = frame.image.copy(area.x - physical.x, area.y - physical.y, columns, rows)
                patch.setDevicePixelRatio(1)
                return patch
        patch = QImage(columns, rows, QImage.Format.Format_RGB32)
        patch.fill(QColor("#1e1e1e"))
        painter = QPainter(patch)
        try:
            for frame in session.frames:
                physical = frame.mapping.physical
                overlap = area.intersection(physical)
                if overlap is not None:
                    source = QRectF(overlap.x - physical.x, overlap.y - physical.y,
                                    overlap.width, overlap.height)
                    target = QRectF(overlap.x - area.x, overlap.y - area.y,
                                    overlap.width, overlap.height)
                    painter.drawImage(target, frame.image, source)
        finally:
            painter.end()
        return patch

    def _scene_patch(self, columns, rows):
        session = self.overlay.session
        px, py = session.cursor
        # For an even span, retain a full center pixel and crop the two sides at paint time.
        patch = self._sample_patch(session, px, py, columns | 1, rows | 1)
        if (session.magnifier_options.content & MagnifierContent.SCENE_LAYERS
                and session.display_selection() is not None):
            painter = QPainter(patch)
            try:
                half_w = patch.width() // 2
                half_h = patch.height() // 2
                painter.translate(half_w - px, half_h - py)
                painter.setClipRect(QRectF(px - half_w - 2, py - half_h - 2, patch.width() + 4, patch.height() + 4))
                self.overlay.paint_magnifier_layers(painter)
            finally:
                painter.end()
        return patch

    def sample_color(self):
        columns, rows = magnifier_grid(self.overlay.session.magnifier_options.power)
        image = self._scene_patch(columns, rows)
        return image.pixelColor(image.width()//2, image.height()//2)

    def paintEvent(self, event):
        session = self.overlay.session
        if not session.active:
            return
        options = session.magnifier_options
        flags = options.content
        scale = options.power
        columns, rows = magnifier_grid(scale)
        zoom_w, zoom_h = columns * scale, rows * scale
        panel_w, panel_h = self.width(), self.height()
        patch = self._scene_patch(columns, rows)
        patch_w, patch_h = patch.width()*scale, patch.height()*scale
        x0, y0 = (zoom_w - patch_w)/2, (zoom_h - patch_h)/2
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, False)
        painter.save()
        painter.setClipRect(QRectF(0, 0, zoom_w, zoom_h))
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, options.smooth_zoom)
        painter.drawImage(QRectF(x0, y0, patch_w, patch_h), patch)

        center_x, center_y = (zoom_w - scale)/2, (zoom_h - scale)/2
        if flags & MagnifierContent.CROSS:
            crosshair = QColor(SELECTION_BLUE)
            crosshair.setAlpha(128)
            painter.fillRect(QRectF(0, center_y, center_x, scale), crosshair)
            painter.fillRect(QRectF(center_x + scale, center_y, center_x, scale), crosshair)
            painter.fillRect(QRectF(center_x, 0, scale, center_y), crosshair)
            painter.fillRect(QRectF(center_x, center_y + scale, scale, center_y), crosshair)
        if flags & MagnifierContent.GRID:
            painter.setPen(QPen(QColor(options.grid_color), 1))
            for col in range(1, patch.width()):
                x = x0 + col*scale
                painter.drawLine(QPointF(x, 0), QPointF(x, zoom_h - 1))
            for row in range(1, patch.height()):
                y = y0 + row*scale
                painter.drawLine(QPointF(0, y), QPointF(zoom_w - 1, y))
        if flags & MagnifierContent.CENTER:
            _draw_double_border(painter, center_x - 1, center_y - 1, scale + 2, scale + 2)
            _draw_double_border(painter, 0, 0, zoom_w, zoom_h)
        painter.restore()

        painter.fillRect(QRectF(0, zoom_h, panel_w, panel_h - zoom_h), QColor(18, 18, 18, 232))

        painter.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)
        coord_point, is_relative, can_relative = session.magnifier_coordinates()
        top = zoom_h + 4
        painter.setFont(self._value_font)
        if flags & MagnifierContent.COORDINATES:
            painter.setPen(QColor(RELATIVE_COORD_COLOR if is_relative else "#ffffff"))
            painter.drawText(QRectF(4, top, panel_w - 8, 20), Qt.AlignmentFlag.AlignCenter,
                             format_magnifier_coordinate(*coord_point))
            top += 24

        if options.color_format:
            color = patch.pixelColor(patch.width()//2, patch.height()//2)
            color_text = session.magnifier_color_text(color)
            text_w = min(panel_w - 30, self._value_metrics.horizontalAdvance(color_text))
            group_w = 16 + 6 + text_w
            start_x = max(6.0, (panel_w - group_w) / 2.0)
            painter.setPen(QPen(QColor("#ffffff"), 1))
            painter.setBrush(color)
            painter.drawRect(round(start_x), top, 15, 15)
            painter.setBrush(Qt.BrushStyle.NoBrush)
            painter.drawText(
                QRectF(start_x + 22, top - 2, max(10.0, panel_w - (start_x + 22) - 4), 20),
                Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft,
                color_text,
            )
            top += 21

        painter.setFont(self._hint_font)
        painter.setPen(QColor("#ebebeb"))
        for idx, hint in enumerate(magnifier_hints(options, can_relative)):
            painter.drawText(
                QRectF(4, top + idx * 20, panel_w - 8, 19),
                Qt.AlignmentFlag.AlignCenter,
                hint,
            )
        painter.end()
