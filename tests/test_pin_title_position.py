"""Tests for Pin/TitlePosition (table item #54) and floating PinTitleBar lifecycle."""

from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QPoint, QPointF, QRect, QSize, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.pin_history import PinHistoryStore, PinRecord
from core.pin_title import (
    PIN_TITLE_POSITION_CHOICES,
    PinTitlePosition,
    compute_pin_title_width,
    place_pin_title_rect,
)
from core.settings_transfer import export_settings, import_settings
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class PinTitlePureGeometryTests(unittest.TestCase):
    def test_choices_adaptive_width_and_bottom_top_center_placement(self):
        self.assertEqual(
            PIN_TITLE_POSITION_CHOICES,
            (
                ("底部居中", 0),
                ("顶部居中", 1),
            ),
        )

        edit_w = compute_pin_title_width(
            base_size_hint_width=156,
            x_glyph_advance=8,
            text_pixel_advance=24,
            text_char_len=3,
            editing=True,
        )
        disp_w = compute_pin_title_width(
            base_size_hint_width=156,
            x_glyph_advance=8,
            text_pixel_advance=24,
            text_char_len=3,
            editing=False,
        )
        self.assertGreater(edit_w, disp_w)
        self.assertEqual(disp_w, 20 + 24)
        self.assertEqual(edit_w, 20 + 17 * 8)

        pin_rect = QRect(100, 200, 228, 148)  # right=327, bottom=347, margin=14 -> half=7
        title_size = QSize(80, 24)

        bottom_rect = place_pin_title_rect(
            pin_rect,
            title_size,
            PinTitlePosition.BOTTOM_CENTER,
            margin=14,
        )
        self.assertEqual(bottom_rect.width(), 80)
        self.assertEqual(bottom_rect.height(), 24)
        self.assertEqual(bottom_rect.left(), 100 + 114 - 40)
        self.assertEqual(bottom_rect.top(), 347 - 7)

        top_rect = place_pin_title_rect(
            pin_rect,
            title_size,
            PinTitlePosition.TOP_CENTER,
            margin=14,
        )
        self.assertEqual(top_rect.left(), bottom_rect.left())
        self.assertEqual(top_rect.bottom(), 200 + 7)


class PinTitleSettingsAndRuntimeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-title-pos-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self.env.start()
        self.widgets = []

    def tearDown(self):
        for w in self.widgets:
            w.close()
            w.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    @staticmethod
    def _sample_image(w: int = 200, h: int = 120) -> QImage:
        img = QImage(w, h, QImage.Format.Format_ARGB32)
        img.fill(QColor("#3949ab"))
        return img

    def test_defaults_validation_transfer_and_settings_combobox(self):
        defaults = Settings()
        self.assertEqual(defaults.pin_title_position, 0)
        raw = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(
                encoding="utf-8"
            )
        )
        self.assertEqual(raw["pin_title_position"], 0)

        for invalid in (-1, 2, True, "0", None):
            with self.assertRaises(ValueError):
                replace(defaults, pin_title_position=invalid).validate()

        exported = self.root / "pin_title_pos.json"
        export_settings(
            replace(defaults, pin_title_position=int(PinTitlePosition.TOP_CENTER)),
            exported,
        )
        imported = import_settings(exported, defaults)
        self.assertEqual(imported.pin_title_position, 1)

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.widgets.append(dialog)
        combo = dialog.extra_controls["pin_title_position"]
        self.assertEqual(combo.currentData(), 0)
        self.assertFalse(combo._settings_label.font().bold())

        combo.setCurrentIndex(combo.findData(1))
        self.app.processEvents()
        self.assertEqual(dialog.candidate().pin_title_position, 1)
        self.assertTrue(combo._settings_label.font().bold())

    def test_title_bar_editing_live_reposition_escape_clear_and_snapshot_persistence(self):
        cfg = Settings(
            pin_title_position=int(PinTitlePosition.BOTTOM_CENTER),
            pin_confirmation_flags=0,
        )
        pin = PinWindow(self._sample_image(), preferences=cfg)
        self.widgets.append(pin)
        pin.move(150, 160)
        pin.show()
        self.app.processEvents()
        self.assertIsNone(pin.title_bar)

        # Trigger "设置标题" from context menu
        menu = pin.build_context_menu()
        try:
            title_action = next(a for a in menu.actions() if a.text() == "设置标题")
            title_action.trigger()
        finally:
            menu.deleteLater()
        self.app.processEvents()

        bar = pin.title_bar
        self.assertIsNotNone(bar)
        self.assertFalse(bar.isReadOnly())
        edit_width = bar.width()

        # Type short title and press Enter to commit
        bar.setText("API参考")
        self.app.sendEvent(
            bar,
            QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Return, Qt.KeyboardModifier.NoModifier),
        )
        self.app.processEvents()

        self.assertTrue(bar.isReadOnly())
        self.assertEqual(pin.pin_title, "API参考")
        self.assertLess(bar.width(), edit_width)
        self.assertEqual(bar.geometry().top(), pin.geometry().bottom() - pin.MARGIN // 2)

        # Live switch to TOP_CENTER via set_preferences (`0x14002d2c0`)
        pin.set_preferences(replace(cfg, pin_title_position=int(PinTitlePosition.TOP_CENTER)))
        self.assertEqual(bar.geometry().bottom(), pin.geometry().top() + pin.MARGIN // 2)

        # Moving pin updates floating title bar coordinates immediately
        pin.move(260, 240)
        self.app.processEvents()
        self.assertEqual(bar.geometry().bottom(), pin.geometry().top() + pin.MARGIN // 2)
        self.assertAlmostEqual(bar.geometry().center().x(), pin.geometry().center().x(), delta=2)

        # Snapshot persistence round-trip in SQLite PinHistoryStore
        store = PinHistoryStore(self.root)
        store.write(PinRecord("pin-1", 1000, snapshot=pin.snapshot()), limit=10)
        loaded_snap = store.read("pin-1")
        self.assertEqual(loaded_snap.title, "API参考")

        restored = PinWindow.from_snapshot(loaded_snap, preferences=pin.preferences)
        self.widgets.append(restored)
        restored.show()
        self.app.processEvents()
        self.assertEqual(restored.pin_title, "API参考")
        self.assertIsNotNone(restored.title_bar)
        self.assertEqual(
            restored.title_bar.geometry().bottom(),
            restored.geometry().top() + restored.MARGIN // 2,
        )

        # Double-click to edit, modify text, press Escape -> reverts to previous title
        dbl = QMouseEvent(
            QEvent.Type.MouseButtonDblClick,
            QPointF(5, 5),
            QPointF(bar.mapToGlobal(QPoint(5, 5))),
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        self.app.sendEvent(bar, dbl)
        self.assertFalse(bar.isReadOnly())
        bar.setText("临时草稿")
        self.app.sendEvent(
            bar,
            QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Escape, Qt.KeyboardModifier.NoModifier),
        )
        self.assertTrue(bar.isReadOnly())
        self.assertEqual(pin.pin_title, "API参考")

        # Commit empty string -> automatically destroys PinTitleBar (`0x1400d9af0`)
        pin.start_title_edit()
        pin.title_bar.setText("")
        pin.title_bar.commit_edit()
        self.app.processEvents()
        self.assertEqual(pin.pin_title, "")
        self.assertIsNone(pin.title_bar)


if __name__ == "__main__":
    unittest.main()
