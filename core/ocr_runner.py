"""Asynchronous local OCR; closed consumers cannot destroy a running QThread."""
from PySide6.QtCore import QObject, QThread, Signal, Slot

from core.ocr_backend import recognize_text as recognize_image_ocr,available_local_languages as available_ocr_languages

_ACTIVE = set()


class _Worker(QObject):
    completed = Signal(int, object)
    failed = Signal(int, str)
    languages_ready = Signal(int,object)

    @Slot(int, object, str)
    def recognize(self, request_id, image, language):
        if QThread.currentThread().isInterruptionRequested():
            return
        try:
            result = recognize_image_ocr(image, language, normalize_text=False,strict_language=True)
            self.completed.emit(request_id, result)
        except Exception as exc:
            self.failed.emit(request_id, str(exc)[:600])

    @Slot(int)
    def languages(self,request_id):
        if QThread.currentThread().isInterruptionRequested():
            return
        try:
            self.languages_ready.emit(request_id,available_ocr_languages())
        except Exception as exc:
            self.failed.emit(request_id,str(exc)[:600])


class AsyncOcrRunner(QObject):
    completed = Signal(int, object)
    failed = Signal(int, str)
    stopped = Signal()
    languages_ready = Signal(int,object)
    _dispatch = Signal(int, object, str)
    _dispatch_languages = Signal(int)

    def __init__(self):
        super().__init__()
        self._accepting = True
        self._done = False
        self._sequence = 0
        self._thread = QThread(self)
        self._worker = _Worker()
        self._worker.moveToThread(self._thread)
        self._dispatch.connect(self._worker.recognize)
        self._worker.completed.connect(self.completed)
        self._worker.failed.connect(self.failed)
        self._dispatch_languages.connect(self._worker.languages)
        self._worker.languages_ready.connect(self.languages_ready)
        self._thread.finished.connect(self._worker.deleteLater)
        self._thread.finished.connect(self._finished)
        _ACTIVE.add(self)
        self._thread.start()

    def start(self, image, language='auto'):
        if not self._accepting:
            raise RuntimeError('文字识别已关闭')
        self._sequence += 1
        self._dispatch.emit(self._sequence, image.copy(), language)
        return self._sequence

    def shutdown(self, wait=False):
        if self._done:
            return
        self._accepting = False
        self._thread.requestInterruption()
        self._thread.quit()
        if wait:
            self._thread.wait()

    def request_languages(self):
        if not self._accepting:
            raise RuntimeError('文字识别已关闭')
        self._sequence += 1
        self._dispatch_languages.emit(self._sequence)
        return self._sequence

    def _finished(self):
        self._done = True
        _ACTIVE.discard(self)
        self.stopped.emit()
        self.deleteLater()


def ocr_workers_running():
    return any(runner._thread.isRunning() for runner in tuple(_ACTIVE))


def shutdown_ocr_workers(wait=False):
    for runner in tuple(_ACTIVE):
        runner.shutdown(wait=wait)
