"""Tests for System -> Text Recognition -> CopyTextConfirmation bits 2 & 4 (ledger item #129)."""
from __future__ import annotations

from dataclasses import dataclass, replace
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, QPointF, Qt, Signal
from PySide6.QtGui import QColor, QImage, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect
from core.ocr_preferences import OcrConfirmFlag, OcrWindowPreferences
from core.ocr_runner import shutdown_ocr_workers
from main import Controller
from ui.ocr_window import OcrWindow
from ui.pin import PinWindow
from ui.theme import apply_theme
from utils.settings import Settings


@dataclass(frozen=True)
class _FakeWord:
    text: str
    rect: PixelRect
    polygon: tuple[tuple[float, float], ...] | None = None


@dataclass(frozen=True)
class _FakeLine:
    text: str
    rect: PixelRect
    words: tuple[_FakeWord, ...]
    polygon: tuple[tuple[float, float], ...] | None = None


@dataclass(frozen=True)
class _FakeOcrResult:
    lines: tuple[_FakeLine, ...]
    available_languages: tuple[tuple[str, str], ...] = (("en-US", "English"), ("zh-Hans-CN", "简体中文"))
    engine_language: str = "en-US"
    engine_name: str = "FakeOcr"


def _rect_poly(x: float, y: float, w: float, h: float) -> tuple[tuple[float, float], ...]:
    return ((x, y), (x + w, y), (x + w, y + h), (x, y + h))


def _make_word(text: str, x: int, y: int, w: int, h: int) -> _FakeWord:
    return _FakeWord(text=text, rect=PixelRect(x, y, w, h), polygon=_rect_poly(x, y, w, h))


def _make_line(words: list[_FakeWord]) -> _FakeLine:
    x0 = min(w.rect.x for w in words)
    y0 = min(w.rect.y for w in words)
    x1 = max(w.rect.right for w in words)
    y1 = max(w.rect.bottom for w in words)
    return _FakeLine(
        text=" ".join(w.text for w in words),
        rect=PixelRect(x0, y0, x1 - x0, y1 - y0),
        words=tuple(words),
        polygon=_rect_poly(x0, y0, x1 - x0, y1 - y0),
    )


class _StubCapture(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def capture(self, _backend):
        pass

    def shutdown(self):
        pass


class _StubHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def configure(self, capture, pin, translate="", disabled=False):
        return {
            "capture": {"key": capture, "registered": not disabled, "disabled": disabled},
            "pin": {"key": pin, "registered": not disabled, "disabled": disabled},
        }

    def shutdown(self):
        pass


class _ControllableOcrRunner(QObject):
    completed = Signal(int, object)
    failed = Signal(int, str)

    def __init__(self, next_result=None):
        super().__init__()
        self._seq = 0
        self.calls: list[str] = []
        self.next_result = next_result

    def start(self, _image, language="auto"):
        self._seq += 1
        req_id = self._seq
        self.calls.append(language)
        if self.next_result is not None:
            self.completed.emit(req_id, self.next_result)
        return req_id

    def shutdown(self, wait=False):
        pass


class PinCopyTextConfirmationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-copy-confirm-")
        self.root = Path(self._tmp.name).resolve()
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env.start()
        self._cap_patch = patch("main.CaptureService", _StubCapture)
        self._hk_patch = patch("main.HotkeyManager", _StubHotkeys)
        self._cap_patch.start()
        self._hk_patch.start()
        self.controllers: list[Controller] = []

    def tearDown(self):
        for ctrl in self.controllers:
            ctrl.shutdown()
        shutdown_ocr_workers(wait=True)
        self.app.processEvents()
        self._hk_patch.stop()
        self._cap_patch.stop()
        self._env.stop()
        self._tmp.cleanup()

    def _make_controller(self, settings: Settings | None = None) -> Controller:
        ctrl = Controller(self.app, settings or Settings())
        self.controllers.append(ctrl)
        return ctrl

    @staticmethod
    def _sample_image() -> QImage:
        img = QImage(240, 120, QImage.Format.Format_ARGB32)
        img.fill(QColor("#ffffff"))
        return img

    @staticmethod
    def _sample_ocr() -> _FakeOcrResult:
        line1 = _make_line([_make_word("Hello", 30, 30, 60, 24), _make_word("World", 100, 30, 60, 24)])
        line2 = _make_line([_make_word("Second", 30, 70, 70, 24), _make_word("Line", 110, 70, 50, 24)])
        return _FakeOcrResult(lines=(line1, line2))

    def _select_first_word(self, pin: PinWindow) -> None:
        # Drag across "Hello" at source (35, 42) -> (85, 42)
        content = pin.content_rect()
        start = QPointF(content.x() + 35, content.y() + 42)
        end = QPointF(content.x() + 85, content.y() + 42)
        for kind, pos, btn, btns in (
            (QEvent.Type.MouseButtonPress, start, Qt.MouseButton.LeftButton, Qt.MouseButton.LeftButton),
            (QEvent.Type.MouseMove, end, Qt.MouseButton.NoButton, Qt.MouseButton.LeftButton),
            (QEvent.Type.MouseButtonRelease, end, Qt.MouseButton.LeftButton, Qt.MouseButton.NoButton),
        ):
            ev = QMouseEvent(kind, pos, pin.mapToGlobal(pos.toPoint()), btn, btns, Qt.KeyboardModifier.NoModifier)
            QApplication.sendEvent(pin, ev)

    def test_bit2_selected_text_confirmation_and_single_bit_clear(self):
        self.app.clipboard().setText("UNCHANGED")
        ctrl = self._make_controller(Settings(ocr_confirmation=7))
        pin = ctrl.pin_image(self._sample_image())
        pin.set_ocr_result(self._sample_ocr())
        self._select_first_word(pin)
        self.assertEqual(pin.selected_ocr_text(), "Hello")

        # Bit 2 enabled -> opens text-only confirmation dialog without overwriting clipboard yet
        self.assertTrue(pin.copy_selected_text())
        self.assertEqual(len(ctrl.ocr_windows), 1)
        self.assertEqual(self.app.clipboard().text(), "UNCHANGED")

        dlg = ctrl.ocr_windows[0]
        self.assertEqual(dlg.confirm_flag, int(OcrConfirmFlag.PIN_SELECTED))
        self.assertTrue(dlg.source_pane.isHidden())
        self.assertTrue(dlg.show_original.isHidden())
        self.assertEqual(dlg.editor.toPlainText(), "Hello")

        # Enable "dont_ask" (clear bit 2 only) and click copy (close_after_all=True closes dialog)
        dlg.dont_ask.setChecked(True)
        self.assertTrue(dlg.copy_text())
        self.app.processEvents()

        self.assertEqual(self.app.clipboard().text(), "Hello")
        # Bit 2 cleared: 7 & ~2 == 5 (bits 1 and 4 remain intact!)
        self.assertEqual(ctrl.settings.ocr_confirmation, 5)
        self.assertEqual(Settings.load().ocr_confirmation, 5)
        self.assertEqual(len(ctrl.ocr_windows), 0)

        # Next copy_selected_text on the same open pin copies directly without opening dialog
        self.app.clipboard().setText("BEFORE_DIRECT")
        self.assertTrue(pin.copy_selected_text())
        self.assertEqual(len(ctrl.ocr_windows), 0)
        self.assertEqual(self.app.clipboard().text(), "Hello")

    def test_bit4_all_text_menu_cached_result_single_dialog_and_bit_clear(self):
        self.app.clipboard().setText("INITIAL")
        ctrl = self._make_controller(Settings(ocr_confirmation=7))
        pin = ctrl.pin_image(self._sample_image())

        # Before OCR result exists: context menu does NOT show "复制所有文本"
        menu_before = pin.build_context_menu()
        labels_before = [act.text() for act in menu_before.actions()]
        self.assertNotIn("复制所有文本", labels_before)
        menu_before.deleteLater()

        # Populate OCR result -> context menu now offers "复制所有文本"
        pin.set_ocr_result(self._sample_ocr())
        menu_after = pin.build_context_menu()
        labels_after = [act.text() for act in menu_after.actions()]
        self.assertIn("复制所有文本", labels_after)
        menu_after.deleteLater()

        # Bit 4 enabled -> opens OcrWindow preloaded with cached_result (zero background OCR runs)
        self.assertTrue(pin.copy_all_text())
        self.assertEqual(len(ctrl.ocr_windows), 1)
        first_dlg = ctrl.ocr_windows[0]
        self.assertEqual(first_dlg.confirm_flag, int(OcrConfirmFlag.PIN_ALL))
        self.assertFalse(first_dlg.show_original.isHidden())
        self.assertEqual(first_dlg.editor.toPlainText(), "Hello World\nSecond Line")
        self.assertIsNotNone(first_dlg.close_source_check)

        # Triggering copy_all_text again on the same pin closes the previous dialog first (0x1400f4510)
        self.assertTrue(pin.copy_all_text())
        self.app.processEvents()
        self.assertEqual(len(ctrl.ocr_windows), 1)
        second_dlg = ctrl.ocr_windows[0]
        self.assertIsNot(second_dlg, first_dlg)

        # Check "dont_ask" and copy -> clears only bit 4 (7 & ~4 == 3)
        second_dlg.dont_ask.setChecked(True)
        self.assertTrue(second_dlg.copy_text())
        self.app.processEvents()
        self.assertEqual(self.app.clipboard().text(), "Hello World\nSecond Line")
        self.assertEqual(ctrl.settings.ocr_confirmation, 3)

        # Subsequent copy_all_text copies formatted full text directly
        ctrl.apply_settings(replace(ctrl.settings, ocr_layout=1, ocr_remove_spaces=True))
        self.app.clipboard().setText("RESET")
        self.assertTrue(pin.copy_all_text())
        self.assertEqual(len(ctrl.ocr_windows), 0)
        self.assertEqual(self.app.clipboard().text(), "HelloWorldSecondLine")

    def test_bit4_re_recognition_syncs_pin_and_close_source_pin_option(self):
        OcrWindowPreferences(close_source_pin=True).save(("close_source_pin",))
        ctrl = self._make_controller(Settings(ocr_confirmation=4, pin_confirmation_flags=0))
        pin = ctrl.pin_image(self._sample_image())
        pin.set_ocr_result(self._sample_ocr())

        updated_ocr = _FakeOcrResult(
            lines=(_make_line([_make_word("UpdatedText", 20, 20, 100, 24)]),),
            engine_language="zh-Hans-CN",
        )
        fake_runner = _ControllableOcrRunner(next_result=updated_ocr)
        with patch("ui.ocr_window.AsyncOcrRunner", return_value=fake_runner):
            self.assertTrue(pin.copy_all_text())
            dlg = ctrl.ocr_windows[0]
            # Switching language re-runs OCR and syncs updated result back onto source pin
            dlg.language.setCurrentIndex(1)
            self.assertEqual(len(fake_runner.calls), 1)
            self.assertEqual(pin.all_ocr_text(), "UpdatedText")

            # Copying with close_source_pin=True closes the source pin as well
            self.assertTrue(dlg.copy_text())
            self.app.processEvents()
            self.assertTrue(pin._closed)
            self.assertNotIn(pin, ctrl.pins)


if __name__ == "__main__":
    unittest.main()
