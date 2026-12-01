"""Clean-room Strip Delete (`ImageEditWindow`) & proportional Image Printing (`QPrinter`) engine.

Grounded in `docs/research/image-edit-and-print.md`:
- `0x140002290`: `ScreenShot.ActBarFlag.Print` (ID `13`, `0x300`) & `ScreenShot.ActBarFlag.ImageEdit` (ID `17`, `0x300`).
- `0x14007da70` / `0x14007dc50`: horizontal (`mode=1`) and vertical (`mode=2`) strip removal + seamless stitching,
  preserving `devicePixelRatio` and rejecting full-span deletions that would leave an empty image.
- `0x1405bb984`..`0x1405bba7c`: `QPrinter` + `QPrintDialog` image printing.
"""
from __future__ import annotations

from enum import IntEnum
import math
from pathlib import Path
from typing import Callable

from PySide6.QtCore import QMargins, QRectF, Qt
from PySide6.QtGui import QColor, QImage, QPageLayout, QPainter, QTransform
from PySide6.QtPrintSupport import QPrintDialog, QPrinter
from PySide6.QtWidgets import QApplication, QDialog, QWidget

from core.geometry import PixelRect
from core.image_resize import DEFAULT_EDIT_PIXEL_BUDGET, copy_image_properties, validate_edit_size


class StripDeleteMode(IntEnum):
    NONE = 0
    HORIZONTAL = 1  # Remove horizontal band [y0, y1) across full width and stitch top + bottom
    VERTICAL = 2    # Remove vertical band [x0, x1) across full height and stitch left + right


def apply_strip_delete(
    image: QImage,
    strip_rect: QRectF | PixelRect,
    mode: int | StripDeleteMode,
) -> QImage | None:
    """Remove a horizontal (`mode=1`) or vertical (`mode=2`) strip and stitch remaining halves (`0x14007dc50`).

    `strip_rect` is expressed in logical image coordinates `(x, y, width, height)` (where `1.0 == 1px` when `dpr == 1`).
    Returns `None` if input is invalid or if removing the strip would delete the entire width/height.
    """
    if image is None or image.isNull():
        return None

    if isinstance(strip_rect, PixelRect):
        rx, ry, rw, rh = float(strip_rect.x), float(strip_rect.y), float(strip_rect.width), float(strip_rect.height)
    else:
        norm = strip_rect.normalized()
        rx, ry, rw, rh = norm.x(), norm.y(), norm.width(), norm.height()

    mode_val = int(mode)
    if rw <= 0.0 or rh <= 0.0 or mode_val not in (int(StripDeleteMode.HORIZONTAL), int(StripDeleteMode.VERTICAL)):
        return None

    dpr = float(image.devicePixelRatio())
    if dpr <= 1.0:
        dpr = 1.0

    src = image.convertToFormat(QImage.Format.Format_ARGB32_Premultiplied)
    src.setDevicePixelRatio(1.0)
    img_w = src.width()
    img_h = src.height()

    if mode_val == int(StripDeleteMode.HORIZONTAL):
        y0 = max(0, min(img_h, math.floor(ry * dpr)))
        y1 = max(0, min(img_h, math.ceil((ry + rh) * dpr)))
        del_h = y1 - y0
        if del_h <= 0 or del_h >= img_h:
            return None
        new_h = img_h - del_h
        result = QImage(img_w, new_h, QImage.Format.Format_ARGB32_Premultiplied)
        if result.isNull():
            return None
        result.fill(Qt.GlobalColor.transparent)
        painter = QPainter(result)
        painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_Source)
        if y0 > 0:
            painter.drawImage(QRectF(0, 0, img_w, y0), src, QRectF(0, 0, img_w, y0))
        bottom_h = img_h - y1
        if bottom_h > 0:
            painter.drawImage(QRectF(0, y0, img_w, bottom_h), src, QRectF(0, y1, img_w, bottom_h))
        painter.end()
        out = result.convertToFormat(QImage.Format.Format_ARGB32)
        return copy_image_properties(image, out)

    x0 = max(0, min(img_w, math.floor(rx * dpr)))
    x1 = max(0, min(img_w, math.ceil((rx + rw) * dpr)))
    del_w = x1 - x0
    if del_w <= 0 or del_w >= img_w:
        return None
    new_w = img_w - del_w
    result = QImage(new_w, img_h, QImage.Format.Format_ARGB32_Premultiplied)
    if result.isNull():
        return None
    result.fill(Qt.GlobalColor.transparent)
    painter = QPainter(result)
    painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_Source)
    if x0 > 0:
        painter.drawImage(QRectF(0, 0, x0, img_h), src, QRectF(0, 0, x0, img_h))
    right_w = img_w - x1
    if right_w > 0:
        painter.drawImage(QRectF(x0, 0, right_w, img_h), src, QRectF(x1, 0, right_w, img_h))
    painter.end()
    out = result.convertToFormat(QImage.Format.Format_ARGB32)
    return copy_image_properties(image, out)


def rotate_image_90(image: QImage, *, clockwise: bool) -> QImage:
    if image.isNull():
        raise ValueError("待旋转图像不能为空")
    transform = QTransform().rotate(90 if clockwise else -90)
    return copy_image_properties(image, image.transformed(transform), swap_axes=True)


def flip_image(image: QImage, *, horizontal: bool) -> QImage:
    if image.isNull():
        raise ValueError("待翻转图像不能为空")
    orientation = Qt.Orientation.Horizontal if horizontal else Qt.Orientation.Vertical
    return copy_image_properties(image, image.flipped(orientation))


def pad_image(
    image: QImage, margins: QMargins, color: QColor,
    *, max_pixels: int = DEFAULT_EDIT_PIXEL_BUDGET,
) -> QImage:
    if image.isNull() or not color.isValid():
        raise ValueError("图像或边框颜色无效")
    left, top, right, bottom = margins.left(), margins.top(), margins.right(), margins.bottom()
    if min(left, top, right, bottom) < 0:
        raise ValueError("扩边距离必须大于等于零")
    if not any((left, top, right, bottom)):
        return QImage(image)
    width, height = image.width() + left + right, image.height() + top + bottom
    validate_edit_size(width, height, max_pixels)
    padded = QImage(width, height, QImage.Format.Format_ARGB32)
    if padded.isNull():
        raise ValueError("无法分配扩边后的图像")
    padded.fill(color)
    source = QImage(image)
    source.setDevicePixelRatio(1)
    painter = QPainter(padded)
    try:
        painter.setCompositionMode(QPainter.CompositionMode.CompositionMode_Source)
        painter.drawImage(left, top, source)
    finally:
        painter.end()
    return copy_image_properties(image, padded)


class StripEditHistory:
    """Bounded undo/redo stack shared by all pixel edits."""

    def __init__(self, initial_image: QImage, *, max_steps: int = 25) -> None:
        if initial_image is None or initial_image.isNull():
            raise ValueError("图像编辑初始图像不能为空")
        self._initial = initial_image.copy()
        self._current = QImage(self._initial)
        self._undo_stack: list[QImage] = []
        self._redo_stack: list[QImage] = []
        self._max_steps = max(2, int(max_steps))

    @property
    def current(self) -> QImage:
        return QImage(self._current)

    @property
    def is_modified(self) -> bool:
        return self._current.cacheKey() != self._initial.cacheKey()

    @property
    def can_undo(self) -> bool:
        return bool(self._undo_stack)

    @property
    def can_redo(self) -> bool:
        return bool(self._redo_stack)

    @property
    def edit_count(self) -> int:
        return len(self._undo_stack)

    def commit(self, updated_image: QImage) -> QImage:
        if updated_image is None or updated_image.isNull():
            raise ValueError("提交的编辑结果图像不能为空")
        if updated_image.cacheKey() != self._current.cacheKey():
            self._commit(updated_image.copy())
        return self.current

    def _commit(self, image: QImage) -> None:
        self._undo_stack.append(self._current)
        if len(self._undo_stack) > self._max_steps:
            self._undo_stack.pop(0)
        self._redo_stack.clear()
        self._current = image

    def undo(self) -> QImage | None:
        if not self._undo_stack:
            return None
        self._redo_stack.append(self._current)
        self._current = self._undo_stack.pop()
        return self.current

    def redo(self) -> QImage | None:
        if not self._redo_stack:
            return None
        self._undo_stack.append(self._current)
        self._current = self._redo_stack.pop()
        return self.current

    def reset_to_initial(self) -> QImage:
        if self.is_modified:
            self._commit(QImage(self._initial))
        return self.current


def compute_print_target_rect(image_size: tuple[int, int], page_rect: QRectF) -> QRectF:
    """Compute aspect-ratio-preserving centered destination rect inside `page_rect`."""
    iw, ih = int(image_size[0]), int(image_size[1])
    if iw <= 0 or ih <= 0 or page_rect.width() <= 0.0 or page_rect.height() <= 0.0:
        return QRectF()
    scale = min(page_rect.width() / float(iw), page_rect.height() / float(ih))
    tw = float(iw) * scale
    th = float(ih) * scale
    tx = page_rect.x() + (page_rect.width() - tw) * 0.5
    ty = page_rect.y() + (page_rect.height() - th) * 0.5
    return QRectF(tx, ty, tw, th)


def render_image_to_printer(image: QImage, printer: QPrinter) -> QRectF:
    """Render `image` centered and aspect-fitted onto `printer`, returning painted `QRectF`."""
    if image is None or image.isNull():
        raise ValueError("待打印图像不能为空")
    output = printer.outputFileName()
    if output:
        from utils.storage_policy import require_storage_path
        require_storage_path(output, "打印文件")
    layout = printer.pageLayout()
    layout.setMode(QPageLayout.Mode.StandardMode)
    page_px = QRectF(layout.paintRectPixels(printer.resolution()))
    if page_px.width() <= 0.0 or page_px.height() <= 0.0:
        page_px = QRectF(0.0, 0.0, float(max(1, printer.width())), float(max(1, printer.height())))
    target = compute_print_target_rect((image.width(), image.height()), page_px)
    device_target = QRectF(target)
    if not printer.fullPage():
        device_target.translate(-page_px.x(), -page_px.y())
    painter = QPainter()
    if not painter.begin(printer):
        raise RuntimeError("无法初始化打印设备画布")
    try:
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform, True)
        painter.drawImage(device_target, image)
    finally:
        painter.end()
    return target


def print_qimage(
    image: QImage,
    parent: QWidget | None = None,
    *,
    dialog_runner: Callable[[QPrinter, QWidget | None], bool] | None = None,
) -> bool:
    """Open system print dialog (or invoke `dialog_runner` in tests) and print `image`.

    Never opens a blocking native dialog or touches hardware printers when running under `offscreen`.
    """
    if image is None or image.isNull():
        return False
    app = QApplication.instance()
    if dialog_runner is None and app is not None and app.platformName() == 'offscreen':
        return False
    printer = QPrinter(QPrinter.PrinterMode.HighResolution)
    if dialog_runner is not None:
        accepted = bool(dialog_runner(printer, parent))
    else:
        dlg = QPrintDialog(printer, parent)
        dlg.setWindowTitle("PixPin 打印图像")
        accepted = dlg.exec() == int(QDialog.DialogCode.Accepted)
    if not accepted:
        return False
    render_image_to_printer(image, printer)
    return True
