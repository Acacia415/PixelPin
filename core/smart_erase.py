"""Phase 6 local-first Smart Erase (`Smart Erase` / `PixInpaint`) engine and LRU patch cache.

Grounded in `docs/research/smart-erase-inpainting.md`:
- `0x140198620` (`MosaicModeComboBox`): mode `2 = "Smart Erase"` alongside `0 = "Mosaic"` and `1 = "Blur"`.
- `0x14032af80` (`PixInpaint`): takes clean selection `QImage` and binary mask `QImage`, converts via OpenCV
  `cv::Mat` and inpaints masked foreground text/clutter seamlessly into surrounding background.
"""
from __future__ import annotations

from collections import OrderedDict
from typing import Sequence

import cv2
import numpy as np
from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QImage, QPainter, QPainterPath, QPainterPathStroker

from core.geometry import PixelRect

VALID_MOSAIC_MODES: tuple[str, ...] = ("pixelate", "blur", "smart_erase")

_LAMA_ENGINE_STATE: dict[str, object] = {"probed": False, "engine": None}


def _get_optional_simple_lama():
    """Lazily load `simple_lama_inpainting.SimpleLama` if installed by the user."""
    if _LAMA_ENGINE_STATE["probed"]:
        return _LAMA_ENGINE_STATE["engine"]
    _LAMA_ENGINE_STATE["probed"] = True
    try:
        from simple_lama_inpainting import SimpleLama  # type: ignore

        _LAMA_ENGINE_STATE["engine"] = SimpleLama()
    except Exception:
        _LAMA_ENGINE_STATE["engine"] = None
    return _LAMA_ENGINE_STATE["engine"]


def qimage_to_rgba_array(image: QImage) -> np.ndarray:
    """Convert `QImage` into contiguous `(H, W, 4)` RGBA `uint8` numpy array."""
    converted = image.convertToFormat(QImage.Format.Format_RGBA8888)
    w, h = converted.width(), converted.height()
    bpl = converted.bytesPerLine()
    raw = np.frombuffer(converted.constBits(), dtype=np.uint8).reshape((h, bpl))
    return raw[:, : w * 4].reshape((h, w, 4)).copy()


def rgba_array_to_qimage(rgba: np.ndarray) -> QImage:
    """Convert `(H, W, 4)` RGBA `uint8` numpy array into an independent `QImage`."""
    contiguous = np.ascontiguousarray(rgba, dtype=np.uint8)
    h, w = contiguous.shape[:2]
    qimg = QImage(contiguous.data, w, h, w * 4, QImage.Format.Format_RGBA8888)
    return qimg.copy()


def inpaint_rgba_roi(roi_rgba: np.ndarray, roi_mask: np.ndarray) -> np.ndarray:
    """Inpaint foreground pixels (`roi_mask > 0`) inside `roi_rgba` using optional LaMa or adaptive OpenCV."""
    h, w = roi_rgba.shape[:2]
    if h < 2 or w < 2 or not np.any(roi_mask > 0):
        return roi_rgba.copy()

    # Dilate mask slightly to swallow anti-aliased / ClearType text fringes around glyph strokes
    dilate_k = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (5, 5))
    dilated_mask = cv2.dilate((roi_mask > 0).astype(np.uint8) * 255, dilate_k, iterations=1)

    rgb = roi_rgba[:, :, :3]
    alpha_ch = roi_rgba[:, :, 3:4]

    # 1) Optional local `simple-lama-inpainting` when installed
    lama = _get_optional_simple_lama()
    if lama is not None:
        try:
            from PIL import Image

            pil_img = Image.fromarray(rgb, mode="RGB")
            pil_msk = Image.fromarray(dilated_mask, mode="L")
            out_pil = lama(pil_img, pil_msk).convert("RGB")
            if out_pil.size != (w, h):
                out_pil = out_pil.resize((w, h), Image.Resampling.BILINEAR)
            repaired_rgb = np.asarray(out_pil, dtype=np.uint8)
            return np.concatenate([repaired_rgb, alpha_ch], axis=2)
        except Exception:
            pass

    # 2) Zero-dependency adaptive local OpenCV background reconstruction
    bgr = cv2.cvtColor(rgb, cv2.COLOR_RGB2BGR)

    # Sample surrounding unmasked ring to distinguish clean UI / document backgrounds from natural textures
    outer_k = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (11, 11))
    ring_mask = cv2.subtract(cv2.dilate(dilated_mask, outer_k, iterations=1), dilated_mask)
    ring_pixels = bgr[ring_mask > 0]

    if ring_pixels.shape[0] == 0:
        unmasked = bgr[dilated_mask == 0]
        ring_pixels = unmasked if unmasked.shape[0] > 0 else bgr.reshape((-1, 3))

    channel_stds = np.std(ring_pixels.astype(np.float32), axis=0)
    max_std = float(np.max(channel_stds)) if ring_pixels.shape[0] > 0 else 0.0

    if max_std <= 3.5 and ring_pixels.shape[0] >= 8:
        # Uniform flat background (e.g. white paper, light-gray dialog, dark IDE background):
        # exact median color fill eliminates 100% of stroke residue with zero blur halo.
        median_bgr = np.median(ring_pixels, axis=0).round().astype(np.uint8)
        inpainted_bgr = bgr.copy()
        inpainted_bgr[dilated_mask > 0] = median_bgr
    elif max_std <= 16.0:
        # Smooth UI gradient / subtle shadow card: Navier-Stokes PDE preserves smooth color ramps
        inpainted_bgr = cv2.inpaint(bgr, dilated_mask, inpaintRadius=5.0, flags=cv2.INPAINT_NS)
        smoothed = cv2.bilateralFilter(inpainted_bgr, d=5, sigmaColor=18, sigmaSpace=18)
        inner = cv2.erode(dilated_mask, cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (3, 3)), iterations=1)
        inpainted_bgr[inner > 0] = smoothed[inner > 0]
    else:
        # Textured / photographic background: Telea fast marching propagation
        inpainted_bgr = cv2.inpaint(bgr, dilated_mask, inpaintRadius=6.0, flags=cv2.INPAINT_TELEA)

    # Soft feather blend on 1px boundary to avoid hard seam transitions
    soft_alpha = cv2.GaussianBlur(dilated_mask.astype(np.float32) / 255.0, (3, 3), 0.8)[:, :, None]
    soft_alpha = np.maximum(soft_alpha, (roi_mask > 0).astype(np.float32)[:, :, None])
    blended_bgr = np.clip(
        bgr.astype(np.float32) * (1.0 - soft_alpha) + inpainted_bgr.astype(np.float32) * soft_alpha,
        0.0,
        255.0,
    ).round().astype(np.uint8)
    repaired_rgb = cv2.cvtColor(blended_bgr, cv2.COLOR_BGR2RGB)
    return np.concatenate([repaired_rgb, alpha_ch], axis=2)


def inpaint_selection_mask(
    base_image: QImage,
    selection: PixelRect,
    mask_image: QImage,
) -> tuple[QImage, PixelRect] | None:
    """Inpaint `mask_image` (sized `selection.width x selection.height`) over `base_image`.

    Returns `(repaired_patch_qimage, patch_world_rect)` cropped to the active ROI for fast compositing.
    """
    if (
        base_image is None
        or base_image.isNull()
        or mask_image.isNull()
        or base_image.width() < 2
        or base_image.height() < 2
    ):
        return None

    gray_qimg = mask_image.convertToFormat(QImage.Format.Format_Grayscale8)
    mw, mh = gray_qimg.width(), gray_qimg.height()
    if (mw, mh) != (base_image.width(), base_image.height()):
        gray_qimg = gray_qimg.scaled(
            base_image.width(),
            base_image.height(),
            Qt.AspectRatioMode.IgnoreAspectRatio,
            Qt.TransformationMode.FastTransformation,
        )
        mw, mh = gray_qimg.width(), gray_qimg.height()

    bpl = gray_qimg.bytesPerLine()
    mask_buf = np.frombuffer(gray_qimg.constBits(), dtype=np.uint8).reshape((mh, bpl))
    mask_arr = mask_buf[:, :mw].copy()

    ys, xs = np.nonzero(mask_arr > 0)
    if ys.size == 0:
        return None

    x0, x1 = int(xs.min()), int(xs.max()) + 1
    y0, y1 = int(ys.min()), int(ys.max()) + 1
    pad = max(14, min(48, round(max(x1 - x0, y1 - y0) * 0.45)))
    rx0 = max(0, x0 - pad)
    ry0 = max(0, y0 - pad)
    rx1 = min(mw, x1 + pad)
    ry1 = min(mh, y1 + pad)
    rw = rx1 - rx0
    rh = ry1 - ry0
    if rw <= 0 or rh <= 0:
        return None

    sub_qimg = base_image.copy(rx0, ry0, rw, rh)
    roi_rgba = qimage_to_rgba_array(sub_qimg)
    roi_mask = mask_arr[ry0:ry1, rx0:rx1]
    repaired_rgba = inpaint_rgba_roi(roi_rgba, roi_mask)
    patch_img = rgba_array_to_qimage(repaired_rgba)
    world_rect = PixelRect(selection.x + rx0, selection.y + ry0, rw, rh)
    return (patch_img, world_rect)


def render_mask_for_rects(selection: PixelRect, rects: Sequence[PixelRect]) -> QImage | None:
    if selection.width <= 0 or selection.height <= 0 or not rects:
        return None
    mask = QImage(selection.width, selection.height, QImage.Format.Format_Grayscale8)
    mask.fill(0)
    painter = QPainter(mask)
    painter.translate(-selection.x, -selection.y)
    painter.setPen(Qt.PenStyle.NoPen)
    painter.setBrush(QColor(255, 255, 255))
    drew = False
    for r in rects:
        if r.width > 0 and r.height > 0:
            # Pad text box by 1px so glyph ascenders/descenders are cleanly covered
            painter.drawRect(QRectF(r.x - 1, r.y - 1, r.width + 2, r.height + 2))
            drew = True
    painter.end()
    return mask if drew else None


def render_mask_for_mosaic_shape(
    selection: PixelRect,
    *,
    shape: str,
    rect: PixelRect | None,
    points: Sequence[tuple[int, int]],
    brush_width: int,
) -> QImage | None:
    if selection.width <= 0 or selection.height <= 0:
        return None
    has_region = shape in ("rect", "ellipse") and rect is not None and rect.width > 0 and rect.height > 0
    if not has_region and not points:
        return None

    mask = QImage(selection.width, selection.height, QImage.Format.Format_Grayscale8)
    mask.fill(0)
    painter = QPainter(mask)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
    painter.translate(-selection.x, -selection.y)
    painter.setPen(Qt.PenStyle.NoPen)
    painter.setBrush(QColor(255, 255, 255))

    if has_region and rect is not None:
        rf = QRectF(rect.x, rect.y, rect.width, rect.height)
        if shape == "ellipse":
            painter.drawEllipse(rf)
        else:
            painter.drawRect(rf)
    else:
        path = QPainterPath(QPointF(points[0][0] + 0.5, points[0][1] + 0.5))
        if len(points) == 1:
            path.lineTo(points[0][0] + 0.6, points[0][1] + 0.5)
        else:
            for px, py in points[1:]:
                path.lineTo(px + 0.5, py + 0.5)
        stroker = QPainterPathStroker()
        stroker.setWidth(max(2.0, float(brush_width)))
        stroker.setCapStyle(Qt.PenCapStyle.RoundCap)
        stroker.setJoinStyle(Qt.PenJoinStyle.RoundJoin)
        painter.drawPath(stroker.createStroke(path))

    painter.end()
    return mask


class SmartEraseCache:
    """Bounded LRU cache mapping `(image_cache_key, selection, item_key)` to `(patch_image, world_rect)`."""

    def __init__(self, max_entries: int = 24) -> None:
        self._max_entries = max(4, int(max_entries))
        self._store: OrderedDict[tuple, tuple[QImage, PixelRect] | None] = OrderedDict()

    def clear(self) -> None:
        self._store.clear()

    def resolve_mosaic_patch(
        self,
        base_image: QImage | None,
        selection: PixelRect,
        *,
        shape: str,
        rect: PixelRect | None,
        points: tuple[tuple[int, int], ...],
        brush_width: int,
    ) -> tuple[QImage, PixelRect] | None:
        if base_image is None or base_image.isNull():
            return None
        key = (
            int(base_image.cacheKey()),
            selection,
            "mosaic",
            shape,
            rect,
            points,
            int(brush_width),
        )
        if key in self._store:
            self._store.move_to_end(key)
            return self._store[key]
        mask = render_mask_for_mosaic_shape(
            selection,
            shape=shape,
            rect=rect,
            points=points,
            brush_width=brush_width,
        )
        result = inpaint_selection_mask(base_image, selection, mask) if mask is not None else None
        self._store[key] = result
        if len(self._store) > self._max_entries:
            self._store.popitem(last=False)
        return result

    def resolve_auto_rects_patch(
        self,
        base_image: QImage | None,
        selection: PixelRect,
        rects: tuple[PixelRect, ...],
    ) -> tuple[QImage, PixelRect] | None:
        if base_image is None or base_image.isNull() or not rects:
            return None
        key = (int(base_image.cacheKey()), selection, "auto_rects", rects)
        if key in self._store:
            self._store.move_to_end(key)
            return self._store[key]
        mask = render_mask_for_rects(selection, rects)
        result = inpaint_selection_mask(base_image, selection, mask) if mask is not None else None
        self._store[key] = result
        if len(self._store) > self._max_entries:
            self._store.popitem(last=False)
        return result
