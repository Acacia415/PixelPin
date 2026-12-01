"""Fit image and surveyed OCR drag selection; no system clipboard operations."""
from __future__ import annotations

from PySide6.QtCore import QPointF,QRectF,Qt,Signal
from PySide6.QtGui import QColor,QPainter,QPen
from PySide6.QtWidgets import QMenu,QWidget
from core.ocr_selection import OcrSelectionData
from core.qrcode_detector import DetectedQRCode, ocr_image_links


class OcrImageView(QWidget):
    selection_changed=Signal()
    copy_requested=Signal()
    position_clicked = Signal(int)
    reference_requested = Signal(object)

    def __init__(self,image,parent=None):
        super().__init__(parent)
        self.image=image.copy()
        self.data=OcrSelectionData()
        self._anchor=self._first=self._last=-1
        self.highlight_indices=()
        self.qrcodes = ()
        self.links = ()
        self.setMouseTracking(True)
        self.setMinimumSize(120,120)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.setAccessibleName('原始图像')

    def image_rect(self):
        target=self.image.size().scaled(self.size(),Qt.AspectRatioMode.KeepAspectRatio)
        return QRectF((self.width()-target.width())/2,(self.height()-target.height())/2,
                      target.width(),target.height())

    def source_point(self,position):
        rect=self.image_rect()
        if rect.isEmpty():
            return QPointF()
        return QPointF((position.x()-rect.x())*self.image.width()/rect.width(),
                       (position.y()-rect.y())*self.image.height()/rect.height())

    def set_result(self,result):
        self.data=OcrSelectionData(result)
        self.links = ocr_image_links(self.data)
        self.highlight_indices=()
        self.clear_selection()

    def clear_selection(self, *, notify=True):
        self._anchor=self._first=self._last=-1
        self.update()
        if notify:
            self.selection_changed.emit()

    def selected_indices(self) -> tuple[int, ...]:
        if self._first < 0 or self._last < 0:
            return ()
        first, last = sorted((self._first, self._last))
        return tuple(range(first, last + 1))

    def set_qrcodes(self, detected):
        self.qrcodes = tuple(detected)
        self.update()

    def reference_markers(self):
        area = self.image_rect()
        if area.isEmpty() or self.image.isNull():
            return ()
        scale_x = area.width() / self.image.width()
        scale_y = area.height() / self.image.height()
        markers = []
        for ref in (*self.qrcodes, *self.links):
            x, y, width, _ = ref.bbox
            if isinstance(ref, DetectedQRCode):
                x, y = ref.center
            else:
                x += width + 8
            width = 22 if isinstance(ref, DetectedQRCode) else 18
            cx = max(width / 2, min(self.width() - width / 2, area.left() + x * scale_x))
            cy = max(11, min(self.height() - 11, area.top() + y * scale_y))
            markers.append((ref, QRectF(cx - width / 2, cy - 11, width, 22)))
        return tuple(markers)

    def _reference_at(self, point):
        for reference, marker in self.reference_markers():
            if marker.contains(point):
                return reference
        return None

    def selected_text(self):
        return self.data.selected_text(self._first,self._last)

    def set_highlight_indices(self,indices):
        self.highlight_indices=tuple(indices)
        self.update()

    def paintEvent(self,event):
        painter=QPainter(self)
        painter.fillRect(self.rect(),QColor('#f5f5f5'))
        rect=self.image_rect()
        if self.image.isNull() or rect.isEmpty():
            painter.end();return
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        painter.drawImage(rect,self.image)
        painter.setClipRect(rect)
        painter.save()
        painter.translate(rect.topLeft())
        painter.scale(rect.width()/self.image.width(),rect.height()/self.image.height())
        color=self.palette().highlight().color()
        color.setAlphaF(.22 if self.isEnabled() else .11)
        painter.fillPath(self.data.path(self.highlight_indices),color)
        if self._first>=0 and self._last>=0:
            color.setAlphaF(.32 if self.isEnabled() else .16)
            first,last=sorted((self._first,self._last))
            painter.fillPath(self.data.path(range(first,last+1)),color)
        painter.restore()
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(QPen(QColor("#2562ad"), 1))
        for reference, marker in self.reference_markers():
            painter.setBrush(QColor("#edf6ff"))
            painter.drawRoundedRect(marker, 4, 4)
            symbol = "码" if isinstance(reference, DetectedQRCode) else "↗"
            painter.drawText(marker, Qt.AlignmentFlag.AlignCenter, symbol)
        painter.end()

    def mousePressEvent(self,event):
        if event.button()!=Qt.MouseButton.LeftButton:
            event.ignore();return
        reference = self._reference_at(event.position())
        if reference is not None:
            self.reference_requested.emit(reference)
            event.accept()
            return
        index=self.data.character_at(self.source_point(event.position()))
        self.clear_selection()
        if index<0:
            event.ignore();return
        self._anchor=index
        self.setFocus(Qt.FocusReason.MouseFocusReason)
        event.accept()

    def mouseMoveEvent(self,event):
        if self._anchor<0:
            reference = self._reference_at(event.position())
            shape = Qt.CursorShape.PointingHandCursor if reference is not None else Qt.CursorShape.ArrowCursor
            self.setCursor(shape)
            event.ignore();return
        self._first=self._anchor
        self._last=self.data.character_at(self.source_point(event.position()),nearest=True)
        self.update()
        self.selection_changed.emit()
        event.accept()

    def mouseReleaseEvent(self,event):
        if self._anchor>=0 and self._last<0:
            index = self._anchor
            self.clear_selection()
            self.position_clicked.emit(index)
        self._anchor=-1
        event.accept()

    def mouseDoubleClickEvent(self,event):
        # Semantic TextBlock grouping is not supplied by the current local model.
        event.ignore()

    def selection_menu(self):
        if not self.selected_text():
            return None
        menu=QMenu(self)
        action=menu.addAction('复制')
        action.triggered.connect(self.copy_requested.emit)
        return menu

    def contextMenuEvent(self,event):
        menu=self.selection_menu()
        if menu is None:
            event.ignore();return
        menu.exec(event.globalPos())
        menu.deleteLater()
        event.accept()
