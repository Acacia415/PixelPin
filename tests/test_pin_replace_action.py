"""Tests for Pin/ActionOnReplace (table item #53) when pin content is replaced."""

from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QMimeData, QObject, QPoint, QPointF, Qt, QUrl, Signal
from PySide6.QtGui import QColor, QDropEvent, QImage, QKeyEvent
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect, ScreenMapping
from core.pin_replace import (
    REPLACE_PIN_ACTION_CHOICES,
    ReplacePinAction,
    compute_aligned_pin_pos,
    extract_replaceable_image,
)
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class PinReplacePolicyPureTests(unittest.TestCase):
    def test_choices_center_alignment_and_mime_extraction(self):
        self.assertEqual(
            REPLACE_PIN_ACTION_CHOICES,
            (
                ("无动作", 0),
                ("关闭源贴图", 1),
                ("销毁源贴图", 2),
            ),
        )
        pos = compute_aligned_pin_pos(QPoint(300, 250), QImage(100, 80, QImage.Format.Format_ARGB32).size())
        self.assertEqual(pos, QPoint(250, 210))

        self.assertIsNone(extract_replaceable_image(None))
        empty_mime = QMimeData()
        empty_mime.setText("   ")
        self.assertIsNone(extract_replaceable_image(empty_mime))
        text_mime = QMimeData()
        text_mime.setText("not an image")
        self.assertIsNone(extract_replaceable_image(text_mime, supported_mask=1))
        self.assertIsNotNone(extract_replaceable_image(text_mime))

        img = QImage(40, 30, QImage.Format.Format_ARGB32)
        img.fill(QColor("#1976d2"))
        img_mime = QMimeData()
        img_mime.setImageData(img)
        extracted = extract_replaceable_image(img_mime)
        self.assertIsNotNone(extracted)
        self.assertEqual((extracted.width(), extracted.height()), (40, 30))


class PinReplaceSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-replace-cfg-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self.env.start()
        self.dialogs = []

    def tearDown(self):
        for dlg in self.dialogs:
            dlg.close()
            dlg.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_defaults_validation_transfer_and_settings_combobox(self):
        defaults = Settings()
        self.assertEqual(defaults.pin_replace_action, 1)
        raw = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(
                encoding="utf-8"
            )
        )
        self.assertEqual(raw["pin_replace_action"], 1)

        for invalid in (-1, 3, True, "1", None):
            with self.assertRaises(ValueError):
                replace(defaults, pin_replace_action=invalid).validate()

        out = self.root / "pin_replace.json"
        export_settings(
            replace(defaults, pin_replace_action=int(ReplacePinAction.DESTROY_SOURCE_PIN)),
            out,
        )
        loaded = import_settings(out, defaults)
        self.assertEqual(loaded.pin_replace_action, 2)

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        combo = dialog.extra_controls["pin_replace_action"]
        self.assertEqual(combo.currentData(), 1)
        self.assertFalse(combo._settings_label.font().bold())

        combo.setCurrentIndex(combo.findData(0))
        self.app.processEvents()
        self.assertEqual(dialog.candidate().pin_replace_action, 0)
        self.assertTrue(combo._settings_label.font().bold())


class _StubCaptureService(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def capture(self, backend):
        pass

    def shutdown(self):
        pass


class _StubHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def configure(self, capture, pin, translate="", disabled=False):
        return {}

    def shutdown(self):
        pass


class PinReplaceControllerRuntimeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-replace-ctrl-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        geo = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            "DISPLAY1",
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        self.patches = [
            patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)}),
            patch("main.CaptureService", _StubCaptureService),
            patch("main.HotkeyManager", _StubHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
        ]
        for p in self.patches:
            p.start()
        self.controller = Controller(
            self.app,
            Settings(
                capture_directory=str(self.root),
                element_detection=0,
                # Keep confirmation flags = 15 to verify automatic source-pin close/destroy does NOT block on prompts!
                pin_confirmation_flags=15,
            ),
        )

    def tearDown(self):
        for pin in list(self.controller.pins):
            pin.set_locked(False, show_tip=False)
            pin.close_as_replaced_source(destroy=True)
        self.controller.shutdown()
        try:
            self.app.aboutToQuit.disconnect(self.controller.shutdown)
        except (RuntimeError, TypeError):
            pass
        self.controller.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        for p in reversed(self.patches):
            p.stop()
        self.temp.cleanup()

    @staticmethod
    def _make_image(w: int, h: int, color: str) -> QImage:
        img = QImage(w, h, QImage.Format.Format_ARGB32)
        img.fill(QColor(color))
        return img

    @staticmethod
    def _drop_image_on_pin(pin, image: QImage) -> QDropEvent:
        mime = QMimeData()
        mime.setImageData(image)
        ev = QDropEvent(
            QPointF(20, 20),
            Qt.DropAction.CopyAction,
            mime,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        pin.dropEvent(ev)
        return ev

    def test_all_three_replace_actions_and_center_alignment_via_drop_and_clipboard(self):
        # 1) Default Action 1 (CLOSE_SOURCE_PIN): creates centered replacement pin & moves source into closed_pins
        src1 = self.controller.pin_image(self._make_image(160, 120, "#c62828"))
        src1.move(220, 180)
        expected_center = src1.content_global_rect().center()

        ev1 = self._drop_image_on_pin(src1, self._make_image(100, 80, "#2e7d32"))
        self.assertTrue(ev1.isAccepted())
        self.assertEqual(len(self.controller.pins), 1)
        new1 = self.controller.pins[0]
        self.assertIsNot(new1, src1)
        self.assertEqual((new1.image.width(), new1.image.height()), (100, 80))
        self.assertLessEqual(
            (new1.content_global_rect().center() - expected_center).manhattanLength(),
            2,
        )
        self.assertEqual(len(self.controller.closed_pins), 1)
        self.assertEqual(
            (self.controller.closed_pins[-1].snapshot.image.width(), self.controller.closed_pins[-1].snapshot.image.height()),
            (160, 120),
        )

        # 2) Action 2 (DESTROY_SOURCE_PIN): creates replacement pin & permanently destroys source without adding to closed_pins
        self.controller.settings = replace(
            self.controller.settings,
            pin_replace_action=int(ReplacePinAction.DESTROY_SOURCE_PIN),
        )
        for p in self.controller.pins:
            p.set_preferences(self.controller.settings)

        closed_count_before = len(self.controller.closed_pins)
        img_path = self.root / "dropped_local.png"
        self._make_image(140, 90, "#6a1b9a").save(str(img_path), "PNG")
        url_mime = QMimeData()
        url_mime.setUrls([QUrl.fromLocalFile(str(img_path))])
        ev2 = QDropEvent(
            QPointF(20, 20),
            Qt.DropAction.CopyAction,
            url_mime,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        new1.dropEvent(ev2)
        self.assertTrue(ev2.isAccepted())
        self.assertEqual(len(self.controller.pins), 1)
        new2 = self.controller.pins[0]
        self.assertEqual((new2.image.width(), new2.image.height()), (140, 90))
        self.assertEqual(len(self.controller.closed_pins), closed_count_before)

        # 3) Action 0 (NO_ACTION) via Ctrl+V clipboard replacement: keeps source pin open alongside centered new pin
        self.controller.settings = replace(
            self.controller.settings,
            pin_replace_action=int(ReplacePinAction.NO_ACTION),
        )
        new2.set_preferences(self.controller.settings)
        self.app.clipboard().setImage(self._make_image(80, 80, "#ef6c00"))

        key_ev = QKeyEvent(
            QEvent.Type.KeyPress,
            Qt.Key.Key_V,
            Qt.KeyboardModifier.ControlModifier,
        )
        self.app.sendEvent(new2, key_ev)
        self.assertEqual(len(self.controller.pins), 2)
        self.assertIn(new2, self.controller.pins)
        new3 = self.controller.pins[-1]
        self.assertEqual((new3.image.width(), new3.image.height()), (80, 80))
        self.assertLessEqual(
            (new3.content_global_rect().center() - new2.content_global_rect().center()).manhattanLength(),
            2,
        )


if __name__ == "__main__":
    unittest.main()
