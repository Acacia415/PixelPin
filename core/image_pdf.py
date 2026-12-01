"""Independent PDF page geometry and memory output from the save-dialog spec.

Uses public Qt APIs. Source images and page plans have no filesystem state.
See docs/research/save-dialog-style.md for evidence and remaining parity work.
"""
from __future__ import annotations
from dataclasses import dataclass
import math
from typing import Callable

from PySide6.QtCore import QBuffer,QByteArray,QIODevice,QMarginsF,QRect,QRectF,QSize,QSizeF,Qt
from PySide6.QtGui import QImage,QPageLayout,QPageSize,QPainter,QPdfWriter

PDF_RESOLUTION=300
_MARGINS={'none':(0.,0.),'normal':(31.8,25.4),'narrow':(12.7,12.7),
          'moderate':(19.1,25.4),'wide':(50.8,25.4)}


class PdfCancelled(Exception):
    pass


def _check_cancelled(cancelled):
    if cancelled is not None and cancelled():
        raise PdfCancelled()


@dataclass(frozen=True)
class PdfOptions:
    paper: str='a4'
    orientation: str='portrait'
    margins: str='normal'
    pagination: str='single'

    def validate(self):
        if (self.paper not in ('a4','a3','original') or self.orientation not in ('portrait','landscape')
                or self.margins not in _MARGINS or self.pagination not in ('single','multiple')):
            raise ValueError('PDF 页面设置无效')


@dataclass(frozen=True)
class PdfPlan:
    layout: QPageLayout
    slices: tuple[QRect,...]
    scale: float
    full_size: QSize
    paint_rect: QRect
    can_paginate: bool

    def image_rect(self,index: int,*,full_page: bool=True) -> QRectF:
        source=self.slices[index]
        width,height=source.width()*self.scale,source.height()*self.scale
        x=(self.paint_rect.width()-width)/2
        y=(self.paint_rect.height()-height)/2 if len(self.slices)==1 else 0.
        if full_page:
            x+=self.paint_rect.x();y+=self.paint_rect.y()
        return QRectF(x,y,width,height)

    def preview_scale(self) -> float:
        width,height=self.full_size.width(),self.full_size.height()
        return min(1.,max(1/self.scale,1440/max(width,height)),math.sqrt(8388608/(width*height)))

    def preview_size(self) -> QSize:
        factor=self.preview_scale()
        return QSize(max(1,math.floor(self.full_size.width()*factor)),
                     max(1,math.floor(self.full_size.height()*factor)))


def make_pdf_plan(image: QImage,options: PdfOptions=PdfOptions()) -> PdfPlan:
    options.validate()
    if image.isNull():
        raise ValueError('不能保存空图像')
    width,height=image.width(),image.height()
    original=options.paper=='original'
    if original:
        dx=image.dotsPerMeterX()*.0254 if image.dotsPerMeterX()>0 else 96.
        dy=image.dotsPerMeterY()*.0254 if image.dotsPerMeterY()>0 else 96.
        size=QPageSize(QSizeF(width/dx*25.4,height/dy*25.4),QPageSize.Unit.Millimeter,
                       '',QPageSize.SizeMatchPolicy.FuzzyMatch)
    else:
        size=QPageSize(QPageSize.PageSizeId.A4 if options.paper=='a4' else QPageSize.PageSizeId.A3)
    layout=QPageLayout()
    layout.setPageSize(size)
    layout.setOrientation(QPageLayout.Orientation.Landscape if not original and options.orientation=='landscape'
                          else QPageLayout.Orientation.Portrait)
    layout.setUnits(QPageLayout.Unit.Millimeter)
    horizontal,vertical=_MARGINS['none' if original else options.margins]
    if not layout.setMargins(QMarginsF(horizontal,vertical,horizontal,vertical)):
        raise ValueError('PDF 页边距超出纸张范围')
    paint=layout.paintRectPixels(PDF_RESOLUTION)
    full=layout.fullRectPixels(PDF_RESOLUTION).size()
    if paint.width()<=0 or paint.height()<=0 or full.isEmpty():
        raise ValueError('PDF 可绘制区域为空')
    can_paginate=not original and width/height < paint.width()/paint.height()-.0001
    slice_height=height
    if can_paginate and options.pagination=='multiple':
        slice_height=max(1,math.floor(width*paint.height()/paint.width()+.5))
    slices=tuple(QRect(0,y,width,min(slice_height,height-y)) for y in range(0,height,slice_height))
    scale=min(paint.width()/width,paint.height()/max(part.height() for part in slices))
    return PdfPlan(layout,slices,scale,full,paint,can_paginate)


def render_pdf_page(image: QImage,plan: PdfPlan,index: int=0,
                    cancelled: Callable[[],bool]|None=None) -> QImage:
    _check_cancelled(cancelled)
    if not 0<=index<len(plan.slices):
        raise ValueError('PDF 页码无效')
    output=QImage(plan.preview_size(),QImage.Format.Format_RGB32)
    if output.isNull():
        raise ValueError('无法创建 PDF 预览')
    output.fill(Qt.GlobalColor.white)
    painter=QPainter(output)
    try:
        factor=plan.preview_scale();painter.scale(factor,factor)
        painter.setClipRect(plan.paint_rect)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        painter.drawImage(plan.image_rect(index),image,QRectF(plan.slices[index]))
    finally:painter.end()
    _check_cancelled(cancelled)
    return output


def encode_pdf_bytes(image: QImage,plan: PdfPlan,
                     cancelled: Callable[[],bool]|None=None) -> bytes:
    _check_cancelled(cancelled)
    data=QByteArray();device=QBuffer(data)
    if not device.open(QIODevice.OpenModeFlag.WriteOnly):
        raise OSError(device.errorString())
    writer=QPdfWriter(device)
    painter=QPainter()
    try:
        writer.setPageLayout(plan.layout);writer.setResolution(PDF_RESOLUTION)
        writer.setCreator('PixelPin')
        if not painter.begin(writer):
            raise OSError('无法开始 PDF 渲染')
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        for index,part in enumerate(plan.slices):
            _check_cancelled(cancelled)
            if index and not writer.newPage():
                raise OSError('无法创建 PDF 页面')
            painter.drawImage(plan.image_rect(index,full_page=False),image,QRectF(part))
        if not painter.end():
            raise OSError('无法完成 PDF 渲染')
        _check_cancelled(cancelled)
    finally:
        if painter.isActive():painter.end()
        del painter
        del writer
        device.close()
    return bytes(data)
