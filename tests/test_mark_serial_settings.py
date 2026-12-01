"""Tests for Mark -> Serial settings (ledger items #86, #87, #88, #89, #90)."""
from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication

from core.annotations import (
    SERIAL_TEXT_SIZE_CHOICES,
    AnnotationStack,
    SerialAnnotation,
    compute_serial_font_pixel_size,
    load_global_serial_index,
    render_annotations_on_image,
    reset_global_serial_index,
    save_global_serial_index,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class MarkSerialSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="mark-serial-")
        self.root = Path(self._tmp.name).resolve()
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env.start()
        self.dialogs: list[SettingsDialog] = []
        self.sessions: list[CaptureSession] = []

    def tearDown(self):
        for sess in self.sessions:
            if sess.active:
                sess.cancel()
        for dlg in self.dialogs:
            dlg.close_for_shutdown()
            dlg.deleteLater()
        self.app.processEvents()
        self._env.stop()
        self._tmp.cleanup()

    def _make_session(self, settings: Settings) -> CaptureSession:
        screen = self.app.primaryScreen()
        geo = screen.geometry()
        rect = PixelRect(geo.x(), geo.y(), geo.width(), geo.height())
        img = QImage(geo.size(), QImage.Format.Format_ARGB32)
        img.fill(QColor("#203040"))
        frame = ScreenFrame(ScreenMapping("primary", rect, rect, 1.0), img, "synthetic")
        with patch("ui.overlay.cursor_position", return_value=(60, 60)):
            sess = CaptureSession(self.app, [frame], 10_000_000, preferences=settings)
        sess.selection = PixelRect(10, 10, 300, 200)
        self.sessions.append(sess)
        return sess

    def test_defaults_validation_and_profile_roundtrip(self):
        defaults_json = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertIs(defaults_json["serial_auto_update_on_delete"], True)
        self.assertIs(defaults_json["serial_start_from_zero"], False)
        self.assertIs(defaults_json["serial_global_counting"], False)
        self.assertEqual(defaults_json["serial_outline_color_mode"], "auto")
        self.assertEqual(defaults_json["serial_outline_color"], "#ffffffff")
        self.assertEqual(defaults_json["serial_text_size_level"], 1)
        self.assertEqual([v for _, v in SERIAL_TEXT_SIZE_CHOICES], [0, 1, 2])

        s = Settings()
        s.validate()
        with self.assertRaises(ValueError):
            replace(s, serial_outline_color_mode="invalid").validate()
        with self.assertRaises(ValueError):
            replace(s, serial_outline_color="#12345").validate()
        with self.assertRaises(ValueError):
            replace(s, serial_text_size_level=5).validate()
        with self.assertRaises(ValueError):
            replace(s, serial_start_from_zero=1).validate()

        custom = replace(
            s,
            serial_auto_update_on_delete=False,
            serial_start_from_zero=True,
            serial_global_counting=True,
            serial_outline_color_mode="color",
            serial_outline_color="#ff00ffcc",
            serial_text_size_level=0,
        )
        exported = self.root / "serial-profile.json"
        export_settings(custom, exported)
        imported = import_settings(exported, Settings())
        self.assertEqual(imported, custom)

    def test_auto_update_on_delete_and_undo_in_stack_and_overlay(self):
        stack = AnnotationStack()
        for idx, x in enumerate((30, 70, 110, 150), start=1):
            stack.add(SerialAnnotation(center=(x, 50), number=idx, color="#ef4444", radius=14))
        self.assertEqual([it.number for it in stack.items], [1, 2, 3, 4])

        # With auto_update_serial=True: erasing #2 at (70, 50) shifts 3->2 and 4->3
        self.assertTrue(stack.erase_at((70, 50), radius=10.0, auto_update_serial=True))
        self.assertEqual([it.number for it in stack.items], [1, 2, 3])
        # Undo restores [1, 2, 3, 4]
        self.assertTrue(stack.undo())
        self.assertEqual([it.number for it in stack.items], [1, 2, 3, 4])

        # With auto_update_serial=False: erasing #2 keeps [1, 3, 4]
        self.assertTrue(stack.erase_at((70, 50), radius=10.0, auto_update_serial=False))
        self.assertEqual([it.number for it in stack.items], [1, 3, 4])

    def test_start_from_zero_and_global_counting_across_sessions(self):
        # Start from zero + global counting across two capture sessions
        s_global_zero = Settings(serial_start_from_zero=True, serial_global_counting=True)
        sess1 = self._make_session(s_global_zero)
        sess1.set_active_tool("serial")
        sess1.begin_annotation((40, 40))
        sess1.begin_annotation((90, 40))
        self.assertEqual([it.number for it in sess1.annotations.items], [0, 1])
        self.assertEqual(load_global_serial_index(0), 2)

        # Second session continues from 2!
        sess2 = self._make_session(s_global_zero)
        sess2.set_active_tool("serial")
        sess2.begin_annotation((40, 40))
        self.assertEqual([it.number for it in sess2.annotations.items], [2])

        # Turning off global counting resets persisted index (0x140027450)
        reset_global_serial_index()
        self.assertFalse((self.root / "serial_state.json").exists())
        save_global_serial_index(9)
        self.assertEqual(load_global_serial_index(1), 9)
        reset_global_serial_index()
        self.assertEqual(load_global_serial_index(1), 1)

    def test_serial_text_size_levels_and_custom_outline_color_render(self):
        large_px = compute_serial_font_pixel_size("8", 14, 0)
        medium_px = compute_serial_font_pixel_size("8", 14, 1)
        small_px = compute_serial_font_pixel_size("8", 14, 2)
        self.assertGreater(large_px, medium_px)
        self.assertGreater(medium_px, small_px)

        base = QImage(80, 80, QImage.Format.Format_ARGB32)
        base.fill(QColor("#000000"))
        sel = PixelRect(0, 0, 80, 80)
        badge = SerialAnnotation(
            center=(40, 40),
            number=7,
            color="#ef4444",
            radius=18,
            outline_color_mode="color",
            outline_color="#ff00ff00",
            text_size_level=0,
        )
        rendered = render_annotations_on_image(base, sel, (badge,))
        # Sample ring & center region to verify custom green foreground/outline pixels were drawn
        found_custom_green = False
        for y in range(20, 61):
            for x in range(20, 61):
                c = rendered.pixelColor(x, y)
                if c.green() > 200 and c.red() < 80:
                    found_custom_green = True
                    break
            if found_custom_green:
                break
        self.assertTrue(found_custom_green)

    def test_settings_dialog_mark_page_and_controls(self):
        dlg = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dlg)
        nav_labels = [dlg.navigation.item(i).text() for i in range(dlg.navigation.count())]
        self.assertIn("标注", nav_labels)
        mark_row = nav_labels.index("标注")
        dlg.navigation.setCurrentRow(mark_row)

        dlg.extra_controls["serial_start_from_zero"].setChecked(True)
        self.assertTrue(dlg._applied.serial_start_from_zero)
        self.assertTrue(dlg.extra_controls["serial_start_from_zero"].font().bold())

        dlg.serial_outline.setValue("color")
        dlg.serial_outline.color_button.setValue("#ff112233")
        dlg.apply_changes()
        self.assertEqual(dlg._applied.serial_outline_color_mode, "color")
        self.assertEqual(dlg._applied.serial_outline_color.lower(), "#ff112233")
        self.assertTrue(dlg.serial_outline._settings_label.font().bold())

        size_combo = dlg.extra_controls["serial_text_size_level"]
        size_combo.setCurrentIndex(size_combo.findData(0))
        self.assertEqual(dlg._applied.serial_text_size_level, 0)


if __name__ == "__main__":
    unittest.main()
