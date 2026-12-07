"""Memory-only translation previews and pin images; no original UI assets."""
from __future__ import annotations

from html import escape

from PySide6.QtCore import QRectF, Qt
from PySide6.QtGui import QColor, QFont, QImage, QPainter, QTextDocument


def bilingual_html(outcome):
    blocks = "".join(
        f'<p style="color:#586676;margin-bottom:4px">{escape(block.source)}</p>'
        f'<p style="margin-top:0;margin-bottom:18px">{escape(block.translation)}</p>'
        for block in outcome.blocks
    )
    return f'<html><body style="font-family:Microsoft YaHei UI;font-size:14px">{blocks}</body></html>'


def render_inplace_translation(image, outcome):
    """Require image coordinates; never replace in-place output with a new layout."""
    if outcome.rendered_image is not None and outcome.rendered_image.size() == image.size():
        return QImage(outcome.rendered_image)
    translated = [block for block in outcome.blocks if block.translation.strip()]
    if not translated:
        raise ValueError("翻译结果为空，已保留原图。")
    for block in translated:
        if block.rect is None:
            raise ValueError("译文缺少文字位置，无法在原图中覆盖，已保留原图。")
        rect = QRectF(block.rect.x, block.rect.y, block.rect.width, block.rect.height)
        if rect.isEmpty() or not rect.intersects(QRectF(image.rect())):
            raise ValueError("译文位置超出图像范围，已保留原图。")
    return render_translation_image(image, outcome, "overlay")


def render_translation_image(image, outcome, mode):
    if mode == "overlay" and outcome.rendered_image is not None and outcome.rendered_image.size() == image.size():
        return QImage(outcome.rendered_image)
    if mode == "overlay" and outcome.has_boxes:
        result = image.convertToFormat(QImage.Format.Format_ARGB32)
        pixel_ratio = result.devicePixelRatio()
        result.setDevicePixelRatio(1)
        painter = QPainter(result)
        for block in outcome.blocks:
            if block.rect is None or not block.translation:
                continue
            rect = QRectF(block.rect.x, block.rect.y, block.rect.width, block.rect.height)
            rect = rect.intersected(QRectF(result.rect()))
            if rect.isEmpty():
                continue
            painter.save()
            painter.setClipRect(rect)
            painter.fillRect(rect, QColor("#f8fafc"))
            document = QTextDocument()
            font = QFont("Microsoft YaHei UI")
            source_height = min(block.source_line_height or rect.height(), rect.height())
            for size in range(max(8, min(40, int(source_height * .7))), 5, -1):
                font.setPixelSize(size)
                document.setDefaultFont(font)
                document.setDocumentMargin(0)
                document.setPlainText(block.translation)
                document.setTextWidth(rect.width())
                if document.size().height() <= rect.height():
                    break
            painter.translate(rect.topLeft())
            document.drawContents(painter, QRectF(0, 0, rect.width(), rect.height()))
            painter.restore()
        painter.end()
        result.setDevicePixelRatio(pixel_ratio)
        return result
    source = image.scaled(960, 900, Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation)
    document = QTextDocument()
    document.setHtml(bilingual_html(outcome))
    document.setTextWidth(460)
    result = QImage(source.width() + 508, min(8192, max(source.height() + 32, int(document.size().height()) + 32)),
                    QImage.Format.Format_ARGB32)
    result.fill(QColor("#f8fafc"))
    painter = QPainter(result)
    painter.drawImage(16, 16, source)
    painter.translate(source.width() + 32, 16)
    document.drawContents(painter)
    painter.end()
    return result
