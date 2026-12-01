"""Prepare image/PDF output off the UI thread, entirely in memory."""
from dataclasses import dataclass
from threading import Event

from PySide6.QtCore import QByteArray, QBuffer, QIODevice, QObject, QRunnable, QSize, Qt, QThreadPool, Signal
from PySide6.QtGui import QImage, QImageReader

from core.image_export import encode_image_bytes
from core.image_pdf import PdfCancelled, PdfOptions, PdfPlan, encode_pdf_bytes, make_pdf_plan, render_pdf_page


@dataclass(frozen=True)
class ExportOptions:
    format: str
    width: int
    height: int
    quality: int
    pdf: PdfOptions | None = None
    write_exif: bool = False


@dataclass(frozen=True)
class PreparedOutput:
    options: ExportOptions
    payload: bytes
    preview: QImage
    pdf_plan: PdfPlan | None = None
    flattens_alpha: bool = False


def _decode_preview(payload, format_name, size):
    thumbnail = (size.scaled(QSize(1600, 1600), Qt.AspectRatioMode.KeepAspectRatio)
                 if max(size.width(), size.height()) > 1600 else size)
    if format_name in ('avif', 'tiff'):
        # The Pillow codecs are also used for encoding these formats.
        from io import BytesIO
        from PIL import Image

        if Image.MAX_IMAGE_PIXELS is not None and size.width()*size.height() > Image.MAX_IMAGE_PIXELS:
            return QImage()
        with Image.open(BytesIO(payload)) as image:
            image.thumbnail((max(1, thumbnail.width()), max(1, thumbnail.height())))
            rgba = image.convert('RGBA')
            return QImage(rgba.tobytes(), rgba.width, rgba.height, rgba.width * 4,
                          QImage.Format.Format_RGBA8888).copy()
    buffer = QBuffer()
    buffer.setData(QByteArray(payload))
    buffer.open(QIODevice.OpenModeFlag.ReadOnly)
    reader = QImageReader(buffer)
    if size != thumbnail:
        reader.setScaledSize(QSize(max(1, thumbnail.width()), max(1, thumbnail.height())))
    return reader.read()


def _has_transparency(image):
    if not image.hasAlphaChannel():
        return False
    import numpy as np

    rgba = image.convertToFormat(QImage.Format.Format_RGBA8888)
    if rgba.isNull():
        return True
    pixels = np.frombuffer(rgba.constBits(), dtype=np.uint8).reshape(rgba.height(), rgba.bytesPerLine())
    return bool((pixels[:, 3:rgba.width()*4:4] != 255).any())


def prepare_output(source, options, cancelled):
    if cancelled():
        raise PdfCancelled()
    if options.pdf is not None:
        plan = make_pdf_plan(source, options.pdf)
        preview = render_pdf_page(source, plan, cancelled=cancelled)
        return PreparedOutput(options, encode_pdf_bytes(source, plan, cancelled=cancelled), preview, plan)
    size = QSize(options.width, options.height)
    image = source if source.size() == size else source.scaled(
        size, Qt.AspectRatioMode.IgnoreAspectRatio, Qt.TransformationMode.SmoothTransformation)
    if image.isNull():
        raise ValueError('无法创建指定尺寸的图像')
    if cancelled():
        raise PdfCancelled()
    payload = encode_image_bytes(image, options.format, options.quality, write_exif=options.write_exif)
    if cancelled():
        raise PdfCancelled()
    try:
        preview = _decode_preview(payload, options.format, size)
    except (OSError, ValueError, MemoryError):
        preview = QImage()
    flattens_alpha = options.format in ('jpg', 'bmp') and _has_transparency(image)
    return PreparedOutput(options, payload, preview, flattens_alpha=flattens_alpha)


class _PreviewTask(QRunnable):
    def __init__(self, service, ticket, source, options, obsolete):
        super().__init__()
        self.service = service
        self.ticket = ticket
        self.source = QImage(source)
        self.options = options
        self.obsolete = obsolete

    def run(self):
        result, error = None, ''
        try:
            result = prepare_output(self.source, self.options, self.obsolete.is_set)
        except PdfCancelled:
            pass
        except Exception as exc:
            error = str(exc)
        self.service.ready.emit(self.ticket, result, error)


class SavePreviewService(QObject):
    ready = Signal(object, object, str)

    def __init__(self, parent):
        super().__init__(parent)
        self.pool = QThreadPool(self)
        self.pool.setMaxThreadCount(1)

    def submit(self, ticket, source, options):
        obsolete = Event()
        self.pool.start(_PreviewTask(self, ticket, source, options, obsolete))
        return obsolete

    def shutdown(self):
        self.pool.clear()
        self.pool.waitForDone()
