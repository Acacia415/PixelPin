"""Unit and ratio state for the surveyed modern image-save controls."""
from __future__ import annotations

import math

from PySide6.QtCore import Qt
from PySide6.QtGui import QImage


def _round_positive(value):return math.floor(value+.5)


class ImageResizeState:
    def __init__(self,width,height,*,locked=False):
        if type(width) is not int or type(height) is not int or width<1 or height<1:
            raise ValueError('原始图像尺寸无效')
        self.original_width,self.original_height=width,height
        self.percent=False
        self.width,self.height=min(99999,width),min(99999,height)
        self.locked=False
        self.ratio=width/height
        self.set_locked(locked)

    @property
    def maximum(self):return 1000 if self.percent else 99999

    def _bound(self,value):
        if type(value) is not int:
            raise ValueError('图像尺寸必须为整数')
        return max(1,min(self.maximum,value))

    def pixel_size(self):
        if self.percent:
            return (max(1,_round_positive(self.original_width*self.width/100)),
                    max(1,_round_positive(self.original_height*self.height/100)))
        return self.width,self.height

    def set_locked(self,enabled):
        if type(enabled) is not bool:
            raise ValueError('比例锁定必须为布尔值')
        if enabled and not self.locked:
            width,height=self.pixel_size()
            self.ratio=width/height
        self.locked=enabled

    def set_width(self,value):
        self.width=self._bound(value)
        if self.locked:
            # In percentage mode the original copies the edited percentage;
            # in pixel mode it uses the ratio captured when locking.
            self.height=self._bound(self.width if self.percent else _round_positive(self.width/self.ratio))

    def set_height(self,value):
        self.height=self._bound(value)
        if self.locked:
            self.width=self._bound(self.height if self.percent else _round_positive(self.height*self.ratio))

    def set_percent(self,enabled):
        if type(enabled) is not bool:
            raise ValueError('尺寸单位无效')
        if self.percent==enabled:return
        width,height=self.width,self.height
        self.percent=enabled
        if enabled:
            width=_round_positive(width*100/self.original_width)
            height=_round_positive(height*100/self.original_height)
        else:
            width=_round_positive(width*self.original_width/100)
            height=_round_positive(height*self.original_height/100)
        self.width,self.height=self._bound(width),self._bound(height)

    def restore_original(self):
        self.width,self.height=((100,100) if self.percent else
                                 (self._bound(self.original_width),self._bound(self.original_height)))

    @property
    def is_original(self):
        return ((self.width,self.height)==(100,100) if self.percent else
                (self.width,self.height)==(self.original_width,self.original_height))


DEFAULT_EDIT_PIXEL_BUDGET = 100_000_000


def validate_edit_size(width: int, height: int, max_pixels: int = DEFAULT_EDIT_PIXEL_BUDGET) -> None:
    if type(width) is not int or type(height) is not int or not (1 <= width <= 99999 and 1 <= height <= 99999):
        raise ValueError("目标宽高必须在 1 至 99999 像素之间")
    if width * height > max_pixels:
        raise ValueError(f"目标尺寸超过 {max_pixels:,} 像素的图像上限")


def copy_image_properties(source: QImage, output: QImage, *, swap_axes: bool = False) -> QImage:
    output.setDevicePixelRatio(source.devicePixelRatio())
    if source.colorSpace().isValid():
        output.setColorSpace(source.colorSpace())
    x, y = source.dotsPerMeterX(), source.dotsPerMeterY()
    output.setDotsPerMeterX(y if swap_axes else x)
    output.setDotsPerMeterY(x if swap_axes else y)
    for key in source.textKeys():
        output.setText(key, source.text(key))
    return output


def resize_image(image: QImage, width: int, height: int, *, max_pixels: int = DEFAULT_EDIT_PIXEL_BUDGET) -> QImage:
    if image.isNull():
        raise ValueError("待调整图像不能为空")
    if (width, height) == (image.width(), image.height()) and type(width) is int and type(height) is int:
        return QImage(image)
    validate_edit_size(width, height, max_pixels)
    scaled = image.scaled(width, height, Qt.AspectRatioMode.IgnoreAspectRatio,
                          Qt.TransformationMode.SmoothTransformation)
    if scaled.isNull():
        raise ValueError("无法分配目标尺寸的图像")
    return copy_image_properties(image, scaled)
