"""Tests for Pin/showTaskbarIconWhenUnpinned (table item #57)."""

from __future__ import annotations

from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, Qt, Signal
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect, ScreenMapping
from core.pin_taskbar import (
    CLSID_TASKBAR_LIST,
    IID_ITASKBAR_LIST,
    TASKBAR_PROMPT_TITLE,
    TOPMOST_OFF_TIP,
    TOPMOST_ON_TIP,
    WS_EX_APPWINDOW,
    WS_EX_TOOLWINDOW,
    compute_taskbar_ex_style,
    load_taskbar_dont_ask_again,
    resolve_pin_show_in_taskbar,
    save_taskbar_dont_ask_again,
    should_prompt_taskbar_icon_on_unpin,
)
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class PinTaskbarPurePolicyTests(unittest.TestCase):
    def test_ex_style_bit_transitions_and_guid_constants(self):
        base_style = 0x00080008 | WS_EX_TOOLWINDOW
        shown = compute_taskbar_ex_style(base_style, True)
        self.assertTrue(shown & WS_EX_APPWINDOW)
        self.assertFalse(shown & WS_EX_TOOLWINDOW)
        self.assertEqual(shown & 0x00080008, 0x00080008)

        hidden = compute_taskbar_ex_style(shown, False)
        self.assertTrue(hidden & WS_EX_TOOLWINDOW)
        self.assertFalse(hidden & WS_EX_APPWINDOW)
        self.assertEqual(hidden & 0x00080008, 0x00080008)

        self.assertEqual(CLSID_TASKBAR_LIST.Data1, 0x56FDF344)
        self.assertEqual(IID_ITASKBAR_LIST.Data1, 0x56FDF342)

        self.assertFalse(resolve_pin_show_in_taskbar(True, True))
        self.assertFalse(resolve_pin_show_in_taskbar(True, False))
        self.assertTrue(resolve_pin_show_in_taskbar(False, True))
        self.assertFalse(resolve_pin_show_in_taskbar(False, False))

        self.assertTrue(
            should_prompt_taskbar_icon_on_unpin(False, dont_ask_again=False, interactive=True)
        )
        self.assertFalse(
            should_prompt_taskbar_icon_on_unpin(True, dont_ask_again=False, interactive=True)
        )
        self.assertFalse(
            should_prompt_taskbar_icon_on_unpin(False, dont_ask_again=True, interactive=True)
        )
        self.assertFalse(
            should_prompt_taskbar_icon_on_unpin(False, dont_ask_again=False, interactive=False)
        )


class PinTaskbarSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-taskbar-cfg-")
        self.root = Path(self.temp.name).resolve()
        assert self.root.drive.upper() == "D:"
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self.env.start()
        self.dialogs = []

    def tearDown(self):
        for dialog in self.dialogs:
            dialog.close()
            dialog.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_defaults_validation_transfer_local_state_and_panel_sync(self):
        defaults = Settings()
        self.assertTrue(defaults.pin_show_taskbar_when_unpinned)
        raw = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(
                encoding="utf-8"
            )
        )
        self.assertIs(raw["pin_show_taskbar_when_unpinned"], True)

        for invalid in (1, 0, "true", None):
            with self.assertRaises(ValueError):
                replace(defaults, pin_show_taskbar_when_unpinned=invalid).validate()

        exported = self.root / "pin_taskbar.json"
        export_settings(replace(defaults, pin_show_taskbar_when_unpinned=False), exported)
        imported = import_settings(exported, defaults)
        self.assertFalse(imported.pin_show_taskbar_when_unpinned)

        self.assertFalse(load_taskbar_dont_ask_again())
        save_taskbar_dont_ask_again(True)
        self.assertTrue(load_taskbar_dont_ask_again())
        self.assertFalse((self.root / "settings.json").exists())

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        checkbox = dialog.extra_controls["pin_show_taskbar_when_unpinned"]
        self.assertTrue(checkbox.isChecked())
        self.assertFalse(checkbox.font().bold())

        checkbox.setChecked(False)
        self.app.processEvents()
        self.assertFalse(dialog.candidate().pin_show_taskbar_when_unpinned)
        self.assertTrue(checkbox.font().bold())

        dialog = SettingsDialog(Settings(settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        dialog.sync_external_options(
            Settings(pin_show_taskbar_when_unpinned=False, settings_nondefault_plain=False)
        )
        self.assertFalse(dialog.extra_controls["pin_show_taskbar_when_unpinned"].isChecked())
        self.assertTrue(
            dialog.extra_controls["pin_show_taskbar_when_unpinned"].font().bold()
        )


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


class PinTaskbarRuntimeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="pin-taskbar-ctrl-")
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
                pin_confirmation_flags=0,
            ),
        )

    def tearDown(self):
        if self.controller.settings_dialog is not None:
            self.controller.settings_dialog.close_for_shutdown()
        for pin in list(self.controller.pins):
            pin.set_locked(False, show_tip=False)
            pin.destroy_pin(source="direct")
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
    def _sample_image() -> QImage:
        img = QImage(64, 48, QImage.Format.Format_ARGB32)
        img.fill(QColor("#336699"))
        return img

    def test_topmost_hides_taskbar_and_unpinned_follows_setting_and_native_hooks(self):
        topmost_calls: list[tuple[int, bool, bool]] = []
        taskbar_calls: list[tuple[int, bool]] = []

        pin = PinWindow(self._sample_image(), preferences=self.controller.settings)
        pin._native_topmost_executor = lambda hwnd, top, act: topmost_calls.append((hwnd, top, act)) or True
        pin._native_taskbar_executor = lambda hwnd, show: taskbar_calls.append((hwnd, show)) or True
        self.controller._register_pin(pin)
        self.app.processEvents()

        self.assertTrue(pin.always_on_top)
        self.assertFalse(pin.shown_in_taskbar)
        self.assertTrue(topmost_calls)
        self.assertEqual(topmost_calls[-1][1:], (True, False))
        self.assertEqual(taskbar_calls[-1][1], False)

        pin.set_always_on_top(False)
        self.assertFalse(pin.always_on_top)
        self.assertTrue(pin.shown_in_taskbar)
        self.assertEqual(topmost_calls[-1][1:], (False, False))
        self.assertEqual(taskbar_calls[-1][1], True)

        updated = replace(self.controller.settings, pin_show_taskbar_when_unpinned=False)
        pin.set_preferences(updated)
        self.assertFalse(pin.shown_in_taskbar)
        self.assertEqual(taskbar_calls[-1][1], False)

        pin.set_always_on_top(True)
        self.assertFalse(pin.shown_in_taskbar)
        self.assertEqual(topmost_calls[-1][1:], (True, False))
        self.assertEqual(taskbar_calls[-1][1], False)

    def test_first_interactive_unpin_prompts_once_and_syncs_controller_and_settings_dialog(self):
        self.controller.open_settings()
        self.app.processEvents()
        self.assertIsNotNone(self.controller.settings_dialog)

        pin = self.controller.pin_image(self._sample_image())
        self.app.processEvents()
        self.assertTrue(pin.always_on_top)
        self.assertFalse(pin.shown_in_taskbar)
        self.assertFalse(load_taskbar_dont_ask_again())

        menu = pin.build_context_menu()
        try:
            topmost_action = next(a for a in menu.actions() if a.text() == "置顶显示")
            topmost_action.trigger()
        finally:
            menu.deleteLater()
        self.app.processEvents()

        self.assertFalse(pin.always_on_top)
        self.assertEqual(pin.last_topmost_tip, TOPMOST_OFF_TIP)
        self.assertIsNotNone(pin.taskbar_prompt_dialog)
        self.assertEqual(pin.taskbar_prompt_dialog.windowTitle(), TASKBAR_PROMPT_TITLE)

        pin.taskbar_prompt_dialog.hide_button.click()
        self.app.processEvents()

        self.assertIsNone(pin.taskbar_prompt_dialog)
        self.assertTrue(load_taskbar_dont_ask_again())
        self.assertFalse(pin.shown_in_taskbar)
        self.assertFalse(self.controller.settings.pin_show_taskbar_when_unpinned)
        self.assertFalse(
            self.controller.settings_dialog.extra_controls[
                "pin_show_taskbar_when_unpinned"
            ].isChecked()
        )
        persisted = Settings.load()
        self.assertFalse(persisted.pin_show_taskbar_when_unpinned)

        pin.set_always_on_top(True, interactive=True)
        self.assertEqual(pin.last_topmost_tip, TOPMOST_ON_TIP)
        self.assertFalse(pin.shown_in_taskbar)

        pin.set_always_on_top(False, interactive=True)
        self.app.processEvents()
        self.assertIsNone(pin.taskbar_prompt_dialog)
        self.assertFalse(pin.shown_in_taskbar)


if __name__ == "__main__":
    unittest.main()
