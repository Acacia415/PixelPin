"""Tests for Pin/defalutTextSelectable (ledger item #34)."""
from __future__ import annotations

from dataclasses import dataclass, replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QObject, Signal
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect
from core.pin_history import PinHistoryStore, PinRecord, _read_snapshot, _snapshot_metadata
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
    return _FakeLine(
        text=" ".join(w.text for w in words),
        rect=PixelRect(x0, y0, x1 - x0, y1 - y0),
        words=tuple(words),
        polygon=_rect_poly(x0, y0, x1 - x0, y1 - y0),
    )


class _CountingOcrRunner(QObject):
    completed = Signal(int, object)
    failed = Signal(int, str)

    def __init__(self, result):
        super().__init__()
        self._seq = 0
        self.calls = 0
        self._result = result

    def start(self, _image, _language="auto"):
        self._seq += 1
        self.calls += 1
        req_id = self._seq
        self.completed.emit(req_id, self._result)
        return req_id

    def shutdown(self, wait=False):
        pass


class PinDefaultTextSelectableTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-def-text-sel-")
        self.root = Path(self._tmp.name).resolve()
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env.start()
        self.pins: list[PinWindow] = []
        self.dialogs: list[SettingsDialog] = []

    def tearDown(self):
        for dlg in self.dialogs:
            dlg.close_for_shutdown()
            dlg.deleteLater()
        for pin in self.pins:
            if not pin._closed:
                pin.close_as_replaced_source(destroy=True)
        self.app.processEvents()
        self._env.stop()
        self._tmp.cleanup()

    def _make_pin(self, settings: Settings | None = None, *, runner=None) -> PinWindow:
        img = QImage(200, 100, QImage.Format.Format_ARGB32)
        img.fill(QColor("#ffffff"))
        pin = PinWindow(img, preferences=settings or Settings())
        if runner is not None:
            pin.ocr_runner_factory = lambda: runner
        self.pins.append(pin)
        return pin

    @staticmethod
    def _sample_ocr() -> _FakeOcrResult:
        return _FakeOcrResult(
            lines=(
                _make_line([_make_word("Alpha", 20, 20, 60, 22), _make_word("Beta", 90, 20, 50, 22)]),
            )
        )

    def test_defaults_validation_and_profile_roundtrip(self):
        defaults_json = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertIs(defaults_json["pin_default_text_selectable"], True)
        s = Settings()
        self.assertIs(s.pin_default_text_selectable, True)
        replace(s, pin_default_text_selectable=False).validate()

        for bad in (1, 0, "true", None):
            with self.subTest(bad=bad):
                with self.assertRaises(ValueError):
                    replace(s, pin_default_text_selectable=bad).validate()

        exported = self.root / "profile.json"
        export_settings(replace(s, pin_default_text_selectable=False), exported)
        imported = import_settings(exported, Settings())
        self.assertIs(imported.pin_default_text_selectable, False)

    def test_new_pin_auto_ocr_respects_default_text_selectable(self):
        runner_on = _CountingOcrRunner(self._sample_ocr())
        pin_on = self._make_pin(Settings(pin_default_text_selectable=True), runner=runner_on)
        self.assertTrue(pin_on.is_text_selectable())
        self.assertNotIn("HideOcrLayerManual", pin_on._ocr_hide_reasons)
        req_id = pin_on.maybe_start_default_ocr()
        self.assertGreater(req_id, 0)
        self.assertEqual(runner_on.calls, 1)
        self.assertTrue(pin_on.is_ocr_layer_active())

        runner_off = _CountingOcrRunner(self._sample_ocr())
        pin_off = self._make_pin(Settings(pin_default_text_selectable=False), runner=runner_off)
        self.assertFalse(pin_off.is_text_selectable())
        self.assertIn("HideOcrLayerManual", pin_off._ocr_hide_reasons)
        self.assertEqual(pin_off.maybe_start_default_ocr(force=True), 0)
        self.assertEqual(runner_off.calls, 0)
        self.assertFalse(pin_off.is_ocr_layer_active())

    def test_manual_toggle_set_text_selectable_state_machine_and_select_all(self):
        runner = _CountingOcrRunner(self._sample_ocr())
        pin = self._make_pin(Settings(pin_default_text_selectable=False), runner=runner)
        pin.show()

        # State 0 -> enabling triggers "正在识别文字..." toast and starts OCR once
        pin.set_text_selectable(True)
        self.assertEqual(pin.last_ocr_tip, "正在识别文字...")
        self.assertEqual(runner.calls, 1)
        self.assertTrue(pin.is_text_selectable())
        self.assertTrue(pin.is_ocr_layer_active())

        # Select all text works while active
        self.assertTrue(pin.select_all_ocr_text())
        self.assertEqual(pin.selected_ocr_text(), "Alpha Beta")

        # Disabling inserts HideOcrLayerManual and clears selection
        pin.set_text_selectable(False)
        self.assertFalse(pin.is_text_selectable())
        self.assertIn("HideOcrLayerManual", pin._ocr_hide_reasons)
        self.assertFalse(pin.is_ocr_layer_active())
        self.assertEqual(pin.selected_ocr_text(), "")

        # Re-enabling restores existing OCR layer immediately without running OCR again
        pin.set_text_selectable(True)
        self.assertEqual(runner.calls, 1)
        self.assertTrue(pin.is_ocr_layer_active())

        # Empty OCR result (state 3) shows "未识别到文字" when toggled on
        empty_runner = _CountingOcrRunner(_FakeOcrResult(lines=()))
        pin_empty = self._make_pin(Settings(pin_default_text_selectable=True), runner=empty_runner)
        pin_empty.maybe_start_default_ocr()
        self.assertEqual(pin_empty._ocr_state, 3)
        pin_empty.set_text_selectable(False)
        pin_empty.set_text_selectable(True)
        self.assertEqual(pin_empty.last_ocr_tip, "未识别到文字")

    def test_snapshot_sqlite_roundtrip_and_settings_dialog(self):
        pin = self._make_pin(Settings(pin_default_text_selectable=True))
        pin.set_ocr_result(self._sample_ocr())
        pin.set_text_selectable(False)

        store = PinHistoryStore(self.root)
        rec = PinRecord("pin-1", created=100, closed=200, snapshot=pin.snapshot())
        store.write(rec, limit=10)
        loaded_snap = store.read("pin-1")
        self.assertIs(loaded_snap.text_selectable, False)

        restored_pin = PinWindow.from_snapshot(loaded_snap, Settings(pin_default_text_selectable=True))
        self.pins.append(restored_pin)
        self.assertFalse(restored_pin.is_text_selectable())
        self.assertIn("HideOcrLayerManual", restored_pin._ocr_hide_reasons)

        # Legacy metadata without 'text_selectable' falls back to Settings.pin_default_text_selectable
        legacy_meta = json.loads(_snapshot_metadata(loaded_snap))
        legacy_meta.pop("text_selectable", None)
        from core.image_export import encode_image_bytes

        png_bytes = encode_image_bytes(loaded_snap.image, "png")
        legacy_snap = _read_snapshot(json.dumps(legacy_meta), png_bytes, None)
        self.assertIsNone(legacy_snap.text_selectable)
        fallback_pin = PinWindow.from_snapshot(legacy_snap, Settings(pin_default_text_selectable=False))
        self.pins.append(fallback_pin)
        self.assertFalse(fallback_pin.is_text_selectable())

        dlg = SettingsDialog(Settings())
        self.dialogs.append(dlg)
        chk = dlg.extra_controls["pin_default_text_selectable"]
        self.assertTrue(chk.isChecked())
        chk.setChecked(False)
        self.assertFalse(dlg._applied.pin_default_text_selectable)


if __name__ == "__main__":
    unittest.main()
