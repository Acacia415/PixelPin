"""Translate an existing, screen-anchored pin without a second result window.

Mechanism specification: docs/research/inplace-screenshot-translation.md.
The source bitmap stays immutable; only the pin's displayed bitmap changes.
"""
from __future__ import annotations

from dataclasses import replace

from PySide6.QtCore import QObject, QSignalBlocker, QTimer, Signal, Slot

from core.translator import AsyncTranslateRunner
from ui.translation_rendering import render_inplace_translation


class PinTranslation(QObject):
    failed = Signal(str)

    def __init__(self, pin, settings, *, runner_factory=None):
        super().__init__(pin)
        self.pin = pin
        self.settings = replace(settings)
        self.outcome = None
        self.cached_ocr = None
        self.is_translating = False
        self._closing = False
        self._request_id = None
        self._source_key = None
        self._partial = None
        self._preview_timer = QTimer(self)
        self._preview_timer.setSingleShot(True)
        self._preview_timer.setInterval(32)
        self._preview_timer.timeout.connect(self._render_progress)
        self._runner = (runner_factory or AsyncTranslateRunner)()
        self._runner.completed.connect(self._completed)
        self._runner.failed.connect(self._failed)
        if hasattr(self._runner, "progressed"):
            self._runner.progressed.connect(self._progressed)
        if hasattr(self._runner, "ocr_ready"):
            self._runner.ocr_ready.connect(self._source_ocr_ready)
        pin.closed.connect(self.close)

    def start(self):
        if self._closing or self.is_translating:
            return
        source_key = self.pin.image.cacheKey()
        if self._source_key != source_key:
            self.cached_ocr = None
        self._source_key = source_key
        self.is_translating = True
        self.pin.set_translation_status("正在识别并翻译…")
        self._request_id = self._runner.start(self.pin.image, self.settings, self.cached_ocr)

    @Slot(int, object)
    def _source_ocr_ready(self, request_id, result):
        if not self._current_request(request_id):
            return
        self.cached_ocr = result
        if self.pin.ocr_result is None and result.lines:
            self.pin.set_ocr_result(result)

    def _current_request(self, request_id):
        return (
            not self._closing and self.is_translating and request_id == self._request_id
            and self._source_key == self.pin.image.cacheKey()
        )

    @Slot(int, object, object)
    def _progressed(self, request_id, outcome, ocr_result):
        if not self._current_request(request_id):
            return
        self.cached_ocr = ocr_result
        if outcome.has_boxes:
            self._partial = outcome
            if not self._preview_timer.isActive():
                self._preview_timer.start()

    @Slot()
    def _render_progress(self):
        if self._partial is None:
            return
        try:
            image = render_inplace_translation(self.pin.image, self._partial)
        except ValueError:
            return
        # Intermediate previews must not overwrite persisted pin history.
        with QSignalBlocker(self.pin):
            self.pin.set_display_image(image)

    def _clear_progress(self):
        self._preview_timer.stop()
        self._partial = None

    @Slot(int, object, object)
    def _completed(self, request_id, outcome, ocr_result):
        if not self._current_request(request_id):
            return
        self._clear_progress()
        self._source_ocr_ready(request_id, ocr_result)
        try:
            result = render_inplace_translation(self.pin.image, outcome)
        except ValueError as exc:
            self._failed(request_id, str(exc))
            return
        self.outcome, self.cached_ocr = outcome, ocr_result
        self.is_translating = False
        self.pin.set_display_image(result)
        self.pin.set_translation_status("")

    @Slot(int, str)
    def _failed(self, request_id, message):
        if not self._current_request(request_id):
            return
        self._clear_progress()
        self.is_translating = False
        self.pin.set_display_image(None)
        self.pin.set_translation_status(message)
        self.failed.emit(message)

    def close(self, *_):
        if self._closing:
            return
        self._closing = True
        self._clear_progress()
        self._request_id = None
        self.is_translating = False
        self._runner.shutdown(wait=False)
