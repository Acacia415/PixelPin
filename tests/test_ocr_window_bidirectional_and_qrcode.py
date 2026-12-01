from __future__ import annotations

import os
from tempfile import TemporaryDirectory
import threading
import time
from unittest import TestCase
from unittest.mock import patch

import cv2
from PySide6.QtCore import QEvent, QObject, QPointF, QThreadPool, Qt, Signal
from PySide6.QtGui import QImage, QKeyEvent, QMouseEvent, QTextCursor
from PySide6.QtWidgets import QApplication
import shiboken6

from core.geometry import PixelRect
from core.ocr import OcrLine, OcrResult, OcrWord
from core.ocr_text import format_ocr_result, format_ocr_with_sources
from core.qrcode_detector import DetectedQRCode, browser_url, detect_qrcodes_in_image
from ui.ocr_window import OcrWindow
from utils.settings import Settings


def result():
    top = OcrLine("甲😀 word", PixelRect(14, 10, 175, 20), (
        OcrWord("甲", PixelRect(14, 10, 25, 20)),
        OcrWord("😀", PixelRect(40, 10, 23, 20)),
        OcrWord("word", PixelRect(90, 10, 41, 20)),
    ))
    bottom = OcrLine("word https://example.test/a", PixelRect(14, 62, 250, 20), (
        OcrWord("word", PixelRect(14, 62, 45, 20)),
        OcrWord("https://example.test/a", PixelRect(65, 62, 185, 20)),
    ))
    return OcrResult((top, bottom))


class _Clipboard(QObject):
    dataChanged = Signal()

    def __init__(self):
        super().__init__()
        self.value = ""
        self.writes = []

    def setText(self, value):
        self.value = value
        self.writes.append(value)
        self.dataChanged.emit()

    def text(self):
        return self.value


class OcrWindowParityTests(TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        work_temp = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "work", "temp")
        os.makedirs(work_temp, exist_ok=True)
        self.temp = TemporaryDirectory(dir=work_temp, prefix="ocr-parity-")
        self.environment = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.environment.start()
        self._windows = []
        self.clipboard = _Clipboard()
        self.image = QImage(300, 120, QImage.Format.Format_RGB32)
        self.image.fill(0xffffffff)

    def tearDown(self):
        for window in self._windows:
            if shiboken6.isValid(window):
                window.close_for_shutdown()
                window.deleteLater()
        QThreadPool.globalInstance().waitForDone(5000)
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.environment.stop()
        self.temp.cleanup()

    def window(self, **options):
        mode = options.pop("mode", 0)
        window = OcrWindow(self.image, Settings(ocr_layout=2, capture_qrcode_detect=mode),
                           clipboard=self.clipboard, cached_result=result(), **options)
        self._windows.append(window)
        return window

    @staticmethod
    def select(window, start, end):
        cursor = window.editor.textCursor()
        cursor.setPosition(start)
        cursor.setPosition(end, QTextCursor.MoveMode.KeepAnchor)
        window.editor.setTextCursor(cursor)

    def click(self, view, point):
        for ev_type, pressed in ((QEvent.Type.MouseButtonPress, Qt.MouseButton.LeftButton),
                                 (QEvent.Type.MouseButtonRelease, Qt.MouseButton.NoButton)):
            event = QMouseEvent(ev_type, point, QPointF(view.mapToGlobal(point.toPoint())),
                                Qt.MouseButton.LeftButton, pressed, Qt.KeyboardModifier.NoModifier)
            self.app.sendEvent(view, event)

    def test_source_offsets_survive_layout_and_punctuation(self):
        fixture = OcrResult((
            OcrLine("  中文，word", PixelRect(10, 4, 200, 20)),
            OcrLine("continued…", PixelRect(10, 25, 200, 20)),
        ))
        for layout in (0, 1, 2):
            for mode in (0, 1, 2):
                for spaces in (False, True):
                    mapped = format_ocr_with_sources(fixture, layout, mode, spaces)
                    self.assertEqual(mapped.text, format_ocr_result(fixture, layout, mode, spaces))
                    self.assertEqual(len(mapped.origins), len(mapped.text))
                    self.assertEqual(mapped.origins[0], 2)
                    expected = len(fixture.lines[0].text) + 1
                    self.assertEqual(mapped.origins[mapped.text.index("continued")], expected)

    def test_repeated_word_maps_to_exact_rectangle_in_both_directions(self):
        window = self.window()
        end_first = len("甲😀 word".encode("utf-16-le")) // 2
        self.select(window, end_first + 1, end_first + 5)
        self.assertEqual(window.original_image.highlight_indices, (3,))
        view = window.original_image
        view.resize(300, 160)
        rc = view.image_rect()
        self.click(view, rc.topLeft() + QPointF(100, 20))
        self.assertEqual(window.editor.textCursor().selectedText(), "word")
        self.assertEqual(window.original_image.highlight_indices, (2,))
        self.assertEqual(self.clipboard.writes, [])

    def test_utf16_editor_insertions_do_not_claim_original_pictures(self):
        window = self.window()
        self.select(window, 1, 3)
        self.assertEqual(window.original_image.highlight_indices, (1,))
        cursor = QTextCursor(window.editor.document())
        cursor.insertText("😁 ")
        self.select(window, 0, 2)
        self.assertEqual(window.original_image.highlight_indices, ())
        self.select(window, 4, 6)
        self.assertEqual(window.original_image.highlight_indices, (1,))
        window.change_preference("layout", 1, regenerate=True)
        self.assertNotIn("\n", window.editor.toPlainText())
        window.editor.undo()
        self.assertTrue(window.editor.toPlainText().startswith("😁 "))
        self.select(window, 4, 6)
        self.assertEqual(window.original_image.highlight_indices, (1,))

    def test_ctrl_f_wraps_matches_and_escape_closes_find_only(self):
        window = self.window()
        event = QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_F, Qt.KeyboardModifier.ControlModifier)
        self.app.sendEvent(window, event)
        self.assertFalse(window.find_bar.isHidden())
        window.find_field.setText("word")
        self.assertEqual(window.original_image.highlight_indices, (2,))
        self.assertTrue(window.find_text())
        self.assertEqual(window.original_image.highlight_indices, (3,))
        self.assertTrue(window.find_text())
        self.assertEqual(window.original_image.highlight_indices, (2,))
        self.assertTrue(window.find_text(backward=True))
        self.assertEqual(window.original_image.highlight_indices, (3,))
        self.app.sendEvent(window.find_field, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape,
                                                       Qt.KeyboardModifier.NoModifier))
        self.assertTrue(window.find_bar.isHidden())
        self.assertFalse(window._closing)

    def test_manual_qr_scans_on_worker_and_click_actions_are_explicit(self):
        thread_ids = []
        opened = []
        code = DetectedQRCode("https://example.test/qr", (145, 80, 40, 30), (165, 95))

        def decode(_image):
            thread_ids.append(threading.get_ident())
            return (code,)

        window = self.window(mode=1, qrcode_detector=decode, url_opener=lambda url: opened.append(url) or True)
        self.assertFalse(window.qr_button.isHidden())
        self.assertEqual(thread_ids, [])
        window.qr_button.click()
        self.wait_until(lambda: window._qr_done)
        self.assertNotEqual(thread_ids, [threading.get_ident()])
        self.assertEqual(len(thread_ids), 1)
        self.assertEqual(window._reference, None)
        code_marker = next(marker for item, marker in window.original_image.reference_markers() if item == code)
        self.click(window.original_image, code_marker.center())
        self.assertEqual(window.reference_text.text(), code.text)
        self.assertEqual(opened, [])
        self.assertEqual(self.clipboard.writes, [])
        window.reference_copy.click()
        window.reference_open.click()
        self.assertEqual(self.clipboard.writes, [code.text])
        self.assertEqual([url.toString() for url in opened], [code.text])
        self.assertFalse(window._closing)

    def test_url_markers_and_plain_qr_do_not_open_other_schemes(self):
        opened = []
        window = self.window(url_opener=lambda url: opened.append(url) or True)
        item = window.original_image.links[0]
        self.assertEqual(item.text, "https://example.test/a")
        self.assertEqual(item.bbox, (65, 62, 185, 20))
        window._show_reference(item)
        self.assertFalse(window.reference_open.isHidden())
        self.assertEqual(opened, [])
        unsafe = DetectedQRCode("file:///example.txt", (0, 0, 10, 10), (5, 5))
        window._show_reference(unsafe)
        self.assertTrue(window.reference_open.isHidden())
        window._open_reference()
        window._copy_reference()
        self.assertEqual(self.clipboard.text(), unsafe.text)
        self.assertEqual(opened, [])
        self.assertTrue(browser_url("https://spoof.test@other.test").isEmpty())
        self.assertEqual(browser_url("www.example.test").scheme(), "https")

    def test_direct_qr_mode_displays_result_and_close_ignores_stale_response(self):
        code = DetectedQRCode("二维码内容", (15, 15, 20, 20), (25, 25))
        window = self.window(mode=3, qrcode_detector=lambda _img: (code,))
        window.show()
        self.wait_until(lambda: window._qr_done)
        self.assertEqual(window._reference, code)
        self.assertTrue(window.reference_open.isHidden())
        self.assertEqual(self.clipboard.writes, [])
        epoch = window._qr_request_id
        window.close_for_shutdown()
        window._qr_scan_completed(epoch, (), "")
        self.assertEqual(window.original_image.qrcodes, (code,))

    def test_local_cv_qr_decode_into_image_coordinates(self):
        text = "https://example.test/from-image"
        raw = cv2.QRCodeEncoder_create().encode(text)
        gray = cv2.resize(raw, None, fx=7, fy=7, interpolation=cv2.INTER_NEAREST)
        height, width = gray.shape
        image = QImage(gray.data, width, height, gray.strides[0], QImage.Format.Format_Grayscale8).copy()
        code, = detect_qrcodes_in_image(image)
        self.assertEqual(code.text, text)
        self.assertGreater(code.center[0], 0)
        self.assertLess(code.center[0], width)

    def wait_until(self, predicate):
        deadline = time.monotonic() + 2
        while not predicate() and time.monotonic() < deadline:
            self.app.processEvents()
            time.sleep(.005)
        self.assertTrue(predicate())
