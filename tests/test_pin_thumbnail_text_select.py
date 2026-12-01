"""Tests for Pin/textSelectableInRoiMode (ledger item #63)."""
from __future__ import annotations

from dataclasses import dataclass, replace
import json
import os
from pathlib import Path
import tempfile
import unittest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from unittest.mock import patch

from PySide6.QtCore import QEvent, QObject, QPointF, Qt, Signal
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect
from core.settings_transfer import export_settings, import_settings
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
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


def _rect_poly(x: float, y: float, w: float, h: float) -> tuple[tuple[float, float], ...]:
    return ((x, y), (x + w, y), (x + w, y + h), (x, y + h))


def _make_word(text: str, x: int, y: int, w: int, h: int) -> _FakeWord:
    return _FakeWord(text=text, rect=PixelRect(x, y, w, h), polygon=_rect_poly(x, y, w, h))


def _make_line(words: list[_FakeWord]) -> _FakeLine:
    x0 = min(w.rect.x for w in words)
    y0 = min(w.rect.y for w in words)
    x1 = max(w.rect.right for w in words)
    y1 = max(w.rect.bottom for w in words)
    full_text = " ".join(w.text for w in words)
    return _FakeLine(
        text=full_text,
        rect=PixelRect(x0, y0, x1 - x0, y1 - y0),
        words=tuple(words),
        polygon=_rect_poly(x0, y0, x1 - x0, y1 - y0),
    )


class _ImmediateOcrRunner(QObject):
    completed = Signal(int, object)
    failed = Signal(int, str)

    def __init__(self, result):
        super().__init__()
        self._seq = 0
        self._result = result

    def start(self, _image, _language="auto"):
        self._seq += 1
        req_id = self._seq
        self.completed.emit(req_id, self._result)
        return req_id

    def shutdown(self, wait=False):
        pass


class PinThumbnailTextSelectSettingsTests(unittest.TestCase):
    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-thumb-text-")
        self.root = Path(self.temp.name).resolve()

    def tearDown(self):
        self.temp.cleanup()

    def test_defaults_validation_and_profile_roundtrip(self):
        defaults_json = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertIs(defaults_json["pin_text_selectable_in_thumbnail"], False)
        s = Settings()
        self.assertIs(s.pin_text_selectable_in_thumbnail, False)
        replace(s, pin_text_selectable_in_thumbnail=True).validate()

        for bad in (1, 0, "true", None):
            with self.subTest(bad=bad):
                with self.assertRaises(ValueError):
                    replace(s, pin_text_selectable_in_thumbnail=bad).validate()

        exported = self.root / "profile.json"
        export_settings(replace(s, pin_text_selectable_in_thumbnail=True), exported)
        imported = import_settings(exported, Settings())
        self.assertIs(imported.pin_text_selectable_in_thumbnail, True)


class PinThumbnailTextSelectUiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-thumb-text-ui-")
        self.root = Path(self.temp.name).resolve()
        self.env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self.env_patch.start()
        self.pins: list[PinWindow] = []
        self.dialogs: list[SettingsDialog] = []

    def tearDown(self):
        for dlg in self.dialogs:
            dlg.close()
            dlg.deleteLater()
        for pin in self.pins:
            if not pin._closed:
                pin.close_as_replaced_source(destroy=True)
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env_patch.stop()
        self.temp.cleanup()

    def _send_mouse(self, pin: PinWindow, kind: QEvent.Type, local_pt: QPointF, buttons: Qt.MouseButton) -> None:
        button = Qt.MouseButton.LeftButton if kind in (
            QEvent.Type.MouseButtonPress,
            QEvent.Type.MouseButtonRelease,
        ) else Qt.MouseButton.NoButton
        global_pt = QPointF(pin.mapToGlobal(local_pt.toPoint()))
        ev = QMouseEvent(kind, local_pt, global_pt, button, buttons, Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(pin, ev)

    def _source_to_local(self, pin: PinWindow, sx: float, sy: float) -> QPointF:
        content = pin.content_rect()
        src = pin._visible_source_rect()
        lx = content.x() + (sx - src.x()) * content.width() / src.width()
        ly = content.y() + (sy - src.y()) * content.height() / src.height()
        return QPointF(lx, ly)

    def test_settings_dialog_checkbox_wiring(self):
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dlg)
        seen: list[Settings] = []
        dlg.settings_changed.connect(seen.append)

        cb = dlg.extra_controls["pin_text_selectable_in_thumbnail"]
        self.assertFalse(cb.isChecked())
        self.assertFalse(cb.font().bold())

        cb.setChecked(True)
        self.app.processEvents()
        self.assertTrue(seen)
        self.assertIs(seen[-1].pin_text_selectable_in_thumbnail, True)
        self.assertTrue(cb.font().bold())

    def test_default_disables_ocr_layer_and_clears_selection_in_thumbnail_mode(self):
        img = QImage(320, 240, QImage.Format.Format_ARGB32)
        img.fill(QColor("#ffffff"))
        pin = PinWindow(img, preferences=Settings(pin_text_selectable_in_thumbnail=False, pin_confirmation_flags=0))
        self.pins.append(pin)
        pin.show()
        self.app.processEvents()

        w1 = _make_word("Hello", 30, 40, 60, 24)
        w2 = _make_word("World", 100, 40, 65, 24)
        pin.set_ocr_result(_FakeOcrResult(lines=(_make_line([w1, w2]),)))

        # In normal mode: hover over word -> IBeamCursor, drag selects text without moving pin
        start_pos = pin.pos()
        pt_w1 = self._source_to_local(pin, 45, 50)
        pt_w2 = self._source_to_local(pin, 130, 50)
        self._send_mouse(pin, QEvent.Type.MouseMove, pt_w1, Qt.MouseButton.NoButton)
        self.assertEqual(pin.cursor().shape(), Qt.CursorShape.IBeamCursor)

        self._send_mouse(pin, QEvent.Type.MouseButtonPress, pt_w1, Qt.MouseButton.LeftButton)
        self._send_mouse(pin, QEvent.Type.MouseMove, pt_w2, Qt.MouseButton.LeftButton)
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, pt_w2, Qt.MouseButton.NoButton)
        self.assertEqual(pin.pos(), start_pos)
        self.assertEqual(pin.selected_ocr_text(), "Hello World")

        # Ctrl+C copies selected text
        self.app.clipboard().setText("")
        self.app.sendEvent(
            pin,
            QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_C, Qt.KeyboardModifier.ControlModifier),
        )
        self.assertEqual(self.app.clipboard().text(), "Hello World")

        # Entering thumbnail mode with pin_text_selectable_in_thumbnail=False adds HideOcrLayerRoiMode & clears selection
        pin.set_thumbnail_mode(True, QPointF(pin.mapToGlobal(pt_w1.toPoint())))
        self.assertIn("HideOcrLayerRoiMode", pin._ocr_hide_reasons)
        self.assertFalse(pin.is_ocr_layer_active())
        self.assertEqual(pin.selected_ocr_text(), "")

        # Hover in thumbnail mode stays OpenHandCursor, and dragging moves the thumbnail window
        thumb_pt = self._source_to_local(pin, 45, 50)
        self._send_mouse(pin, QEvent.Type.MouseMove, thumb_pt, Qt.MouseButton.NoButton)
        self.assertEqual(pin.cursor().shape(), Qt.CursorShape.OpenHandCursor)

        thumb_before = pin.pos()
        self._send_mouse(pin, QEvent.Type.MouseButtonPress, thumb_pt, Qt.MouseButton.LeftButton)
        self._send_mouse(pin, QEvent.Type.MouseMove, thumb_pt + QPointF(25, 18), Qt.MouseButton.LeftButton)
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, thumb_pt + QPointF(25, 18), Qt.MouseButton.NoButton)
        self.assertNotEqual(pin.pos(), thumb_before)
        self.assertEqual(pin.selected_ocr_text(), "")

        # Exiting thumbnail mode removes HideOcrLayerRoiMode and restores OCR interactivity
        pin.set_thumbnail_mode(False)
        self.assertNotIn("HideOcrLayerRoiMode", pin._ocr_hide_reasons)
        self.assertTrue(pin.is_ocr_layer_active())

    def test_enabled_allows_selecting_and_rendering_text_inside_offset_thumbnail_roi(self):
        img = QImage(400, 300, QImage.Format.Format_ARGB32)
        img.fill(QColor("#fafafa"))
        pin = PinWindow(img, preferences=Settings(pin_text_selectable_in_thumbnail=True, pin_confirmation_flags=0))
        self.pins.append(pin)
        pin.show()
        self.app.processEvents()

        # Place words near bottom-right so thumbnail ROI has a nonzero offset (crop.x > 0, crop.y > 0)
        w1 = _make_word("PIXPIN", 280, 210, 26, 18)
        w2 = _make_word("ROI", 310, 210, 22, 18)
        result = _FakeOcrResult(lines=(_make_line([w1, w2]),))
        pin.ocr_runner_factory = lambda: _ImmediateOcrRunner(result)
        pin.start_ocr()

        anchor_local = self._source_to_local(pin, 305, 219)
        pin.set_thumbnail_mode(True, QPointF(pin.mapToGlobal(anchor_local.toPoint())))
        self.assertGreater(pin._thumb_source_rect.x(), 0.0)
        self.assertGreater(pin._thumb_source_rect.y(), 0.0)
        self.assertNotIn("HideOcrLayerRoiMode", pin._ocr_hide_reasons)
        self.assertTrue(pin.is_ocr_layer_active())

        local_start = self._source_to_local(pin, 290, 219)
        local_end = self._source_to_local(pin, 320, 219)
        self._send_mouse(pin, QEvent.Type.MouseMove, local_start, Qt.MouseButton.NoButton)
        self.assertEqual(pin.cursor().shape(), Qt.CursorShape.IBeamCursor)

        pos_before = pin.pos()
        self._send_mouse(pin, QEvent.Type.MouseButtonPress, local_start, Qt.MouseButton.LeftButton)
        self._send_mouse(pin, QEvent.Type.MouseMove, local_end, Qt.MouseButton.LeftButton)
        self._send_mouse(pin, QEvent.Type.MouseButtonRelease, local_end, Qt.MouseButton.NoButton)
        self.assertEqual(pin.pos(), pos_before)
        self.assertEqual(pin.selected_ocr_text(), "PIXPIN ROI")

        # Render thumbnail with active text highlight into offscreen QImage
        rendered = QImage(pin.size(), QImage.Format.Format_ARGB32_Premultiplied)
        rendered.fill(Qt.GlobalColor.transparent)
        pin.render(rendered)
        sample = rendered.pixelColor(local_start.toPoint())
        # Highlight blends accent blue onto #fafafa -> blue channel exceeds red channel
        self.assertGreater(sample.blue(), sample.red())

        # Context menu offers copying selected text
        menu = pin.build_context_menu()
        labels = [act.text() for act in menu.actions() if act.text()]
        menu.deleteLater()
        self.assertIn("复制选定文本", labels)
        self.assertIn("识别文字", labels)

        # Live toggling pin_text_selectable_in_thumbnail -> False clears selection immediately
        pin.set_preferences(Settings(pin_text_selectable_in_thumbnail=False, pin_confirmation_flags=0))
        self.assertIn("HideOcrLayerRoiMode", pin._ocr_hide_reasons)
        self.assertEqual(pin.selected_ocr_text(), "")


if __name__ == "__main__":
    unittest.main()
