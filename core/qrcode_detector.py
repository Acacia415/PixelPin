"""Local clean-room QR code detection & overlay layout helpers for `Screenshot/qrCodeDetect` (`0x14062c298`).

Grounded in `docs/research/capture-qrcode-history-settings.md`:
- `0x140035f60` / `0x140072d00`:
  - `0`: `"Completely Disable"`
  - `1`: `"Manually Enable"`
  - `2`: `"Auto Enable"` (default)
  - `3`: `"Directly Show Content"`
- `0x140137c80` / `0x14020b030` / `0x14020b8d0` / `0x14020ba80`:
  initial layer enabled state is `mode in (2, 3)`; mode `3` expands decoded text cards directly without hover.
"""
from __future__ import annotations

from dataclasses import dataclass
from enum import IntEnum
import math
import re

import cv2
import numpy as np
from PySide6.QtCore import QPointF, QRectF, Qt, QUrl
from PySide6.QtGui import QColor, QFont, QFontMetricsF, QImage, QPainter, QPainterPath, QPen


class QRCodeDetectMode(IntEnum):
    DISABLE = 0
    MANUAL = 1
    AUTO = 2
    DIRECT_CONTENT = 3


QRCODE_DETECT_CHOICES: tuple[tuple[str, int], ...] = (
    ("完全禁用", int(QRCodeDetectMode.DISABLE)),
    ("手动启用", int(QRCodeDetectMode.MANUAL)),
    ("自动启用", int(QRCodeDetectMode.AUTO)),
    ("直接显示内容", int(QRCodeDetectMode.DIRECT_CONTENT)),
)


@dataclass(frozen=True)
class DetectedQRCode:
    text: str
    bbox: tuple[int, int, int, int]  # (x, y, width, height) in physical desktop coordinates
    center: tuple[int, int]


@dataclass(frozen=True)
class DetectedImageLink:
    text: str
    bbox: tuple[float, float, float, float]

    @property
    def center(self) -> tuple[float, float]:
        x, y, width, height = self.bbox
        return x + width / 2, y + height / 2


_LINK = re.compile(r"(?<![\w@])(?:https?://|www\.)[^\s<>“”‘’。！，；、]+", re.IGNORECASE)


def browser_url(text: str) -> QUrl:
    """Accept explicit web URLs for user-triggered browser actions."""
    raw = text.strip()
    if not raw or any(char.isspace() or ord(char) < 32 for char in raw):
        return QUrl()
    if raw.lower().startswith("www."):
        raw = "https://" + raw
    url = QUrl(raw, QUrl.ParsingMode.StrictMode)
    if url.isValid() and url.scheme().lower() in ("http", "https") and url.host() and not url.userInfo():
        return url
    return QUrl()


def ocr_image_links(selection_data) -> tuple[DetectedImageLink, ...]:
    links = []
    for row, (offset, text) in selection_data.rows.items():
        units = [selection_data.units[index] for index in selection_data.row_units[row]]
        for match in _LINK.finditer(text):
            literal = match.group().rstrip('.,;:!?').rstrip('"').rstrip("'")
            while literal.endswith(")") and literal.count("(") < literal.count(")"):
                literal = literal[:-1]
            if browser_url(literal).isEmpty():
                continue
            start, end = offset + match.start(), offset + match.start() + len(literal)
            rect = QRectF()
            for unit in units:
                if unit.start < end and start < unit.end:
                    rect = rect.united(unit.polygon.boundingRect())
            if not rect.isEmpty():
                links.append(DetectedImageLink(literal, (rect.x(), rect.y(), rect.width(), rect.height())))
    return tuple(links)


def initial_qrcode_layer_enabled(mode: int) -> bool:
    """Return initial enabled state `DAT_14062c298 - 2U < 2` (`0x140137f9b`)."""
    return int(mode) in (int(QRCodeDetectMode.AUTO), int(QRCodeDetectMode.DIRECT_CONTENT))


def _qimage_to_gray_numpy(image: QImage) -> np.ndarray | None:
    if image is None or image.isNull() or image.width() < 8 or image.height() < 8:
        return None
    gray_qimg = image.convertToFormat(QImage.Format.Format_Grayscale8)
    w = gray_qimg.width()
    h = gray_qimg.height()
    bpl = gray_qimg.bytesPerLine()
    ptr = gray_qimg.constBits()
    arr = np.frombuffer(ptr, dtype=np.uint8, count=bpl * h).reshape((h, bpl))
    return arr[:, :w].copy()


def _bbox_from_points(pts: np.ndarray, pad_offset: int, width_limit: int, height_limit: int) -> tuple[int, int, int, int]:
    xs = pts[:, 0] - float(pad_offset)
    ys = pts[:, 1] - float(pad_offset)
    x0 = max(0, min(width_limit - 1, int(math.floor(float(np.min(xs))))))
    y0 = max(0, min(height_limit - 1, int(math.floor(float(np.min(ys))))))
    x1 = max(x0 + 1, min(width_limit, int(math.ceil(float(np.max(xs))))))
    y1 = max(y0 + 1, min(height_limit, int(math.ceil(float(np.max(ys))))))
    return (x0, y0, max(1, x1 - x0), max(1, y1 - y0))


def detect_qrcodes_in_image(
    image: QImage,
    *,
    origin_x: int = 0,
    origin_y: int = 0,
) -> tuple[DetectedQRCode, ...]:
    """Detect one or more QR codes inside `image` using local OpenCV `QRCodeDetector`."""
    gray = _qimage_to_gray_numpy(image)
    if gray is None:
        return ()
    h, w = gray.shape[:2]
    detector = cv2.QRCodeDetector()
    results: list[DetectedQRCode] = []

    def _collect(mat: np.ndarray, pad: int) -> None:
        try:
            ok, decoded_info, points, _ = detector.detectAndDecodeMulti(mat)
        except (cv2.error, UnicodeError):
            ok, decoded_info, points = False, (), None
        if ok and points is not None:
            for text, quad in zip(decoded_info, points):
                if text:
                    bx, by, bw, bh = _bbox_from_points(np.asarray(quad, dtype=np.float64), pad, w, h)
                    px = int(origin_x) + bx
                    py = int(origin_y) + by
                    results.append(
                        DetectedQRCode(
                            text=str(text),
                            bbox=(px, py, bw, bh),
                            center=(px + bw // 2, py + bh // 2),
                        )
                    )
        if not results:
            try:
                single_text, single_pts, _ = detector.detectAndDecode(mat)
            except (cv2.error, UnicodeError):
                single_text, single_pts = "", None
            if single_text and single_pts is not None:
                quad = np.asarray(single_pts, dtype=np.float64).reshape((-1, 2))
                bx, by, bw, bh = _bbox_from_points(quad, pad, w, h)
                px = int(origin_x) + bx
                py = int(origin_y) + by
                results.append(
                    DetectedQRCode(
                        text=str(single_text),
                        bbox=(px, py, bw, bh),
                        center=(px + bw // 2, py + bh // 2),
                    )
                )

    _collect(gray, 0)
    if not results:
        padded = cv2.copyMakeBorder(gray, 16, 16, 16, 16, cv2.BORDER_CONSTANT, value=255)
        _collect(padded, 16)
    return tuple(results)


def qrcode_marker_rect(center_local: QPointF) -> QRectF:
    """Return 28x28 logical rect centered at QR code center (`0x14020ba80`)."""
    return QRectF(center_local.x() - 14.0, center_local.y() - 14.0, 28.0, 28.0)


def qrcode_card_rect(center_local: QPointF, text: str, bounds_local: QRectF) -> QRectF:
    """Compute floating decoded-content card rect clamped inside overlay bounds."""
    font = QFont("Microsoft YaHei UI")
    font.setPixelSize(12)
    metrics = QFontMetricsF(font)
    display = text.strip().replace("\r\n", " ").replace("\n", " ")
    if len(display) > 56:
        display = display[:55] + "…"
    card_w = min(max(96.0, metrics.horizontalAdvance(display) + 28.0), max(120.0, bounds_local.width() - 16.0))
    card_h = 30.0
    x = max(bounds_local.left() + 8.0, min(center_local.x() - card_w * 0.5, bounds_local.right() - card_w - 8.0))
    y = center_local.y() + 18.0
    if y + card_h > bounds_local.bottom() - 8.0:
        y = max(bounds_local.top() + 8.0, center_local.y() - card_h - 18.0)
    return QRectF(x, y, card_w, card_h)


def paint_qrcode_overlay_item(
    painter: QPainter,
    center_local: QPointF,
    text: str,
    bounds_local: QRectF,
    *,
    direct_content: bool,
    hovered: bool,
) -> tuple[QRectF, QRectF]:
    """Paint QR code badge and/or content card on `ScreenOverlay` (`0x14020b8d0`)."""
    painter.save()
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    marker = QRectF()
    card = QRectF()
    if not direct_content:
        marker = qrcode_marker_rect(center_local)
        painter.setPen(QPen(QColor("#ffffff"), 1.8))
        painter.setBrush(QColor(22, 119, 255, 232 if hovered else 210))
        painter.drawRoundedRect(marker, 8.0, 8.0)
        # Crisp mini QR finder-pattern icon inside badge
        ix, iy = marker.left() + 6.5, marker.top() + 6.5
        painter.setPen(QPen(QColor("#ffffff"), 1.4))
        painter.setBrush(Qt.BrushStyle.NoBrush)
        painter.drawRect(QRectF(ix, iy, 5.5, 5.5))
        painter.drawRect(QRectF(ix + 9.5, iy, 5.5, 5.5))
        painter.drawRect(QRectF(ix, iy + 9.5, 5.5, 5.5))
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor("#ffffff"))
        painter.drawRect(QRectF(ix + 9.5, iy + 9.5, 2.6, 2.6))
        painter.drawRect(QRectF(ix + 12.6, iy + 12.6, 2.6, 2.6))

    if direct_content or hovered:
        card = qrcode_card_rect(center_local, text, bounds_local)
        path = QPainterPath()
        path.addRoundedRect(card, 7.0, 7.0)
        painter.setPen(QPen(QColor(22, 119, 255, 210), 1.3))
        painter.setBrush(QColor(28, 32, 38, 236))
        painter.drawPath(path)
        font = QFont("Microsoft YaHei UI")
        font.setPixelSize(12)
        painter.setFont(font)
        painter.setPen(QColor("#ffffff"))
        metrics = QFontMetricsF(font)
        single_line = text.strip().replace("\r\n", " ").replace("\n", " ")
        elided = metrics.elidedText(single_line, Qt.TextElideMode.ElideRight, max(24.0, card.width() - 20.0))
        painter.drawText(card.adjusted(10.0, 0.0, -10.0, 0.0), Qt.AlignmentFlag.AlignCenter, elided)
    painter.restore()
    return marker, card
