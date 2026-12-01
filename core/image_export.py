"""Image encoding with an explicit format and project storage boundary."""
from __future__ import annotations

from io import BytesIO
import math
from pathlib import Path
from PySide6.QtCore import QBuffer,QByteArray,QIODevice,QSaveFile
from PySide6.QtGui import QImage,QImageWriter
from core.image_exif import (
    build_exif_tiff_bytes,
    build_pil_exif_bytes,
    inject_jpeg_exif,
    inject_png_exif,
    supports_image_exif,
)

IMAGE_FILTERS={'png':'PNG 图片 (*.png)','tiff':'TIFF 图片 (*.tiff *.tif)','bmp':'BMP 图片 (*.bmp)',
               'jpg':'JPG 图片 (*.jpg *.jpeg)','webp':'WEBP 图片 (*.webp)','avif':'AVIF 图片 (*.avif)'}
TIFF_OUTPUT_DPI = 300
_FORMAT_ALIASES = {"jpeg": "jpg", "tif": "tiff"}


def normalize_image_format(value: str) -> str:
    name = value.lower().lstrip(".")
    return _FORMAT_ALIASES.get(name, name)


def image_output_path(path,default_format='png',selected_filter=''):
    from utils.storage_policy import require_storage_path
    target=require_storage_path(path,'截图保存目录')
    suffix=target.suffix.lower().lstrip('.')
    if not suffix:
        suffix=next((key for key,value in IMAGE_FILTERS.items() if value==selected_filter),default_format)
        target=target.with_suffix('.'+suffix)
    suffix = normalize_image_format(suffix)
    if suffix not in IMAGE_FILTERS:
        raise ValueError('图像保存格式无效')
    return target,suffix


def _validate_encoding(image,suffix,quality):
    if type(quality) is not int or not 0<=quality<=100 or image.isNull():
        raise ValueError('图像或保存质量无效')
    if suffix not in IMAGE_FILTERS:
        raise ValueError('图像保存格式无效')


def _physical_output_image(image: QImage, *, square_pixels: bool = False) -> QImage:
    old_x, old_y = image.dotsPerMeterX(), image.dotsPerMeterY()
    x, y = old_x, old_y
    ratio = image.devicePixelRatio()
    if math.isfinite(ratio) and ratio > 1:
        if x < 1 or y < 1:
            x = y = int(int(72 * ratio + 0.5) / 0.0254 + 0.5)
        else:
            x, y = int(x * ratio + 0.5), int(y * ratio + 0.5)
    if square_pixels and x > 0:
        y = x
    if (x, y) == (old_x, old_y):
        return image
    output = QImage(image)
    output.setDotsPerMeterX(min(x, 0x7fffffff))
    output.setDotsPerMeterY(min(y, 0x7fffffff))
    return output


def _write_image(image,device,suffix,quality,*,write_exif=False,exif_timestamp=None):
    want_exif=bool(write_exif) and supports_image_exif(suffix)
    if suffix in ('avif','tiff') or (want_exif and suffix=='webp'):
        try:
            from PIL import Image
        except ImportError as exc:
            raise ValueError('图像编码器未安装，请运行 setup.ps1') from exc
        rgba=image.convertToFormat(QImage.Format.Format_RGBA8888)
        pixels=Image.frombytes('RGBA',(rgba.width(),rgba.height()),bytes(rgba.constBits()),
                               'raw','RGBA',rgba.bytesPerLine(),1)
        options = {}
        color_space = rgba.colorSpace()
        if color_space.isValid():
            profile = bytes(color_space.iccProfile())
            if profile:
                options["icc_profile"] = profile
        if suffix == "tiff":
            options.update(compression="tiff_lzw", dpi=(TIFF_OUTPUT_DPI, TIFF_OUTPUT_DPI))
        else:
            options["quality"] = quality
        if want_exif:
            options["exif"] = build_pil_exif_bytes(
                image.width(), image.height(), timestamp=exif_timestamp,
            )
        with BytesIO() as payload:
            pixels.save(payload, format=suffix.upper(), **options)
            _write_bytes(device, payload.getvalue())
        return
    if suffix in ("png", "jpg", "bmp"):
        image = _physical_output_image(image, square_pixels=suffix == "png")
    if want_exif and suffix in ('png','jpg'):
        raw_buf=QByteArray()
        mem_dev=QBuffer(raw_buf)
        if not mem_dev.open(QIODevice.OpenModeFlag.WriteOnly):
            raise OSError(mem_dev.errorString())
        try:
            writer=QImageWriter(mem_dev,suffix.encode('ascii'))
            try:
                writer.setQuality(quality)
                if not writer.write(image):
                    raise OSError(writer.errorString())
            finally:
                del writer
            raw_bytes=bytes(raw_buf)
        finally:
            mem_dev.close()
        tiff_bytes=build_exif_tiff_bytes(image.width(),image.height(),timestamp=exif_timestamp)
        enriched=inject_png_exif(raw_bytes,tiff_bytes) if suffix=='png' else inject_jpeg_exif(raw_bytes,tiff_bytes)
        _write_bytes(device,enriched)
        return
    writer=QImageWriter(device,suffix.encode('ascii'))
    try:
        writer.setQuality(quality)
        if not writer.write(image):
            raise OSError(writer.errorString())
    finally:
        # QImageWriter requires exclusive device access during its lifetime.
        del writer


def _write_bytes(device,payload):
    if device.write(payload)!=len(payload):
        raise OSError(device.errorString() or '文件写入不完整')


def encode_image_bytes(image,format_name='png',quality=100,*,write_exif=False,exif_timestamp=None):
    """Encode previews in memory, without a filename or temporary output."""
    suffix = normalize_image_format(format_name)
    _validate_encoding(image,suffix,quality)
    data=QByteArray()
    device=QBuffer(data)
    if not device.open(QIODevice.OpenModeFlag.WriteOnly):
        raise OSError(device.errorString())
    try:
        if write_exif:
            _write_image(image,device,suffix,quality,write_exif=True,exif_timestamp=exif_timestamp)
        else:
            _write_image(image,device,suffix,quality)
        return bytes(data)
    finally:
        device.close()


def _atomic_output(target,write):
    """Stage beside the D-drive destination and replace only after success."""
    output=QSaveFile(str(target))
    output.setDirectWriteFallback(False)
    if not output.open(QIODevice.OpenModeFlag.WriteOnly):
        raise OSError(output.errorString())
    try:
        write(output)
        if not output.commit():
            raise OSError(output.errorString())
    except BaseException:
        if output.isOpen():
            output.cancelWriting()
            output.commit()  # Discards staging even if a traceback retains us.
        raise


def atomic_write_bytes(path,payload):
    """Commit an already prepared image/PDF; never re-encode its preview."""
    from utils.storage_policy import require_storage_path
    target=require_storage_path(path,'截图保存目录')
    if not isinstance(payload,bytes) or not payload:
        raise ValueError('保存内容为空或无效')
    _atomic_output(target,lambda device:_write_bytes(device,payload))
    return target


def export_image(image,path,default_format='png',quality=100,selected_filter='',*,write_exif=False,exif_timestamp=None):
    target,suffix=image_output_path(path,default_format,selected_filter)
    _validate_encoding(image,suffix,quality)
    if write_exif:
        _atomic_output(target,lambda device:_write_image(image,device,suffix,quality,write_exif=True,exif_timestamp=exif_timestamp))
    else:
        _atomic_output(target,lambda device:_write_image(image,device,suffix,quality))
    return target
