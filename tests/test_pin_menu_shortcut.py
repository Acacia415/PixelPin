"""Tests for Pin/showMenuShortcut (table item #37) context menu shortcut visibility."""

from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QCoreApplication, QEvent, QPoint, Qt
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication

from core.settings_transfer import export_settings, import_settings
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class PinMenuShortcutTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-menu-sc-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self.env.start()
        self.widgets = []

    def tearDown(self):
        for w in list(self.widgets):
            w.close()
            w.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_defaults_validation_transfer_and_settings_checkbox(self):
        defaults = Settings()
        self.assertTrue(defaults.pin_show_menu_shortcut)
        raw = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertEqual(raw["pin_show_menu_shortcut"], True)

        for invalid in (0, 1, "true", None):
            with self.assertRaises(ValueError):
                replace(defaults, pin_show_menu_shortcut=invalid).validate()

        exported = self.root / "menu_shortcut.json"
        export_settings(replace(defaults, pin_show_menu_shortcut=False), exported)
        imported = import_settings(exported, defaults)
        self.assertFalse(imported.pin_show_menu_shortcut)

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.widgets.append(dialog)
        check = dialog.extra_controls["pin_show_menu_shortcut"]
        self.assertTrue(check.isChecked())
        self.assertFalse(check.font().bold())

        check.setChecked(False)
        self.app.processEvents()
        self.assertFalse(dialog.candidate().pin_show_menu_shortcut)
        self.assertTrue(check.font().bold())

    def test_context_menu_qaction_shortcuts_and_scoped_aa_attribute_guard(self):
        img = QImage(160, 100, QImage.Format.Format_ARGB32)
        img.fill(QColor("#1565c0"))
        pin = PinWindow(img, preferences=Settings(pin_show_menu_shortcut=True))
        self.widgets.append(pin)

        # 1) Enabled (True): QAction shortcuts visible, thumbnail row includes tab hint, AA flag False during exec
        menu_on = pin.build_context_menu()
        try:
            by_title = {a.text().split("\t")[0]: a for a in menu_on.actions() if a.text()}
            self.assertEqual(by_title["复制图像"].shortcut().toString(), "Ctrl+C")
            self.assertEqual(by_title["保存图像"].shortcut().toString(), "Ctrl+S")
            self.assertEqual(by_title["鼠标穿透"].shortcut().toString(), "Ctrl+T")
            self.assertEqual(by_title["锁定"].shortcut().toString(), "Ctrl+L")
            self.assertEqual(by_title["关闭"].shortcut().toString(), "Esc")
            for key in ("复制图像", "保存图像", "鼠标穿透", "锁定", "关闭"):
                self.assertTrue(by_title[key].isShortcutVisibleInContextMenu())
            self.assertEqual(by_title["缩略图模式"].text(), "缩略图模式\tShift+双击")

            attr = Qt.ApplicationAttribute.AA_DontShowShortcutsInContextMenus
            QCoreApplication.setAttribute(attr, True)
            observed_during_on = []
            with patch.object(menu_on, "exec", side_effect=lambda pos: observed_during_on.append(QCoreApplication.testAttribute(attr))):
                pin.exec_context_menu(menu_on, QPoint(100, 100))
            self.assertEqual(observed_during_on, [False])
            # Restored to pre-existing True value in finally
            self.assertTrue(QCoreApplication.testAttribute(attr))
        finally:
            menu_on.deleteLater()

        # 2) Disabled (False): QAction shortcut visibility False, thumbnail pure title, AA flag True during exec
        pin.set_preferences(replace(pin.preferences, pin_show_menu_shortcut=False))
        menu_off = pin.build_context_menu()
        try:
            by_title_off = {a.text().split("\t")[0]: a for a in menu_off.actions() if a.text()}
            for key in ("复制图像", "保存图像", "鼠标穿透", "锁定", "关闭"):
                self.assertFalse(by_title_off[key].isShortcutVisibleInContextMenu())
            self.assertEqual(by_title_off["缩略图模式"].text(), "缩略图模式")

            attr = Qt.ApplicationAttribute.AA_DontShowShortcutsInContextMenus
            QCoreApplication.setAttribute(attr, False)
            observed_during_off = []
            with patch.object(menu_off, "exec", side_effect=lambda pos: observed_during_off.append(QCoreApplication.testAttribute(attr))):
                pin.exec_context_menu(menu_off, QPoint(100, 100))
            self.assertEqual(observed_during_off, [True])
            # Restored to pre-existing False value in finally
            self.assertFalse(QCoreApplication.testAttribute(attr))
        finally:
            menu_off.deleteLater()


if __name__ == "__main__":
    unittest.main()
