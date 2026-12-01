"""Tests for Screenshot/PasteAfterCopy (table item #21) without native key injection."""
from __future__ import annotations

import ctypes
from dataclasses import replace
import json
import os
from pathlib import Path
import struct
import tempfile
import time
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, Signal
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication, QMessageBox

from core.capture import ScreenFrame
from core.focus_paste import (
    PASTE_AFTER_COPY_DELAY_MS,
    FocusInspectionSnapshot,
    GuiThreadInfo,
    INPUT_KEYBOARD,
    KEYEVENTF_KEYUP,
    KeyboardInputPacket,
    VK_CONTROL,
    VK_V,
    build_ctrl_v_inputs,
    has_system_input_focus,
    is_supported_focus_window_class,
    is_whitelisted_app_window,
    paste_if_input_focused,
    paste_to_focused_input,
)
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from main import Controller
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings, data_directory


class FocusPasteUnitTests(unittest.TestCase):
    def test_win32_struct_sizes_and_ctrl_v_input_sequence(self):
        if struct.calcsize("P") == 8:
            self.assertEqual(ctypes.sizeof(GuiThreadInfo), 72)
            self.assertEqual(ctypes.sizeof(KeyboardInputPacket), 40)

        packets = build_ctrl_v_inputs()
        self.assertEqual(len(packets), 4)
        observed = [
            (pkt.type, pkt.union.ki.wVk, pkt.union.ki.dwFlags)
            for pkt in packets
        ]
        self.assertEqual(
            observed,
            [
                (INPUT_KEYBOARD, VK_CONTROL, 0),
                (INPUT_KEYBOARD, VK_V, 0),
                (INPUT_KEYBOARD, VK_V, KEYEVENTF_KEYUP),
                (INPUT_KEYBOARD, VK_CONTROL, KEYEVENTF_KEYUP),
            ],
        )

        calls = []

        def fake_send_input(count, arr, cb_size):
            calls.append((count, len(arr), cb_size))
            return count

        self.assertTrue(paste_to_focused_input(send_input_fn=fake_send_input))
        self.assertEqual(calls, [(4, 4, ctypes.sizeof(KeyboardInputPacket))])
        self.assertFalse(paste_to_focused_input(send_input_fn=lambda *_: 0))

    def test_focus_detection_rules_match_original_whitelist(self):
        self.assertFalse(has_system_input_focus(snapshot_reader=lambda: None))
        self.assertTrue(
            has_system_input_focus(
                snapshot_reader=lambda: FocusInspectionSnapshot(True, "", "", "")
            )
        )

        for cls in (
            "Edit",
            "edit",
            "RichEdit20W",
            "richedit50w",
            "Scintilla",
            "ScintillaEditView",
            "Chrome_RenderWidgetHostHWND",
            "Chrome_WidgetWin_1",
        ):
            with self.subTest(cls=cls):
                self.assertTrue(is_supported_focus_window_class(cls))
                self.assertTrue(
                    has_system_input_focus(
                        snapshot_reader=lambda c=cls: FocusInspectionSnapshot(False, c, "", "")
                    )
                )

        for non_input_cls in ("", "WorkerW", "Progman", "SysListView32", "Static"):
            with self.subTest(non_input_cls=non_input_cls):
                self.assertFalse(is_supported_focus_window_class(non_input_cls))

        self.assertTrue(is_whitelisted_app_window("Weixin.exe", "Qt51514QWindowIcon"))
        self.assertTrue(is_whitelisted_app_window("wechat.exe", "Qt653QWindowIcon"))
        self.assertFalse(is_whitelisted_app_window("Weixin.exe", "qt51514QWindowIcon"))
        self.assertFalse(is_whitelisted_app_window("Weixin.exe", "Qt51514QWindow"))
        self.assertFalse(is_whitelisted_app_window("notepad.exe", "Qt51514QWindowIcon"))

        self.assertTrue(
            has_system_input_focus(
                snapshot_reader=lambda: FocusInspectionSnapshot(
                    False,
                    "Qt51514QWindowIcon",
                    "Qt51514QWindowIcon",
                    "Weixin.exe",
                )
            )
        )
        self.assertFalse(
            has_system_input_focus(
                snapshot_reader=lambda: FocusInspectionSnapshot(
                    False,
                    "WorkerW",
                    "WorkerW",
                    "explorer.exe",
                )
            )
        )

        sent = []
        self.assertFalse(
            paste_if_input_focused(
                focus_checker=lambda: False,
                paste_sender=lambda: (sent.append(True) or True),
            )
        )
        self.assertEqual(sent, [])
        self.assertTrue(
            paste_if_input_focused(
                focus_checker=lambda: True,
                paste_sender=lambda: (sent.append(True) or True),
            )
        )
        self.assertEqual(sent, [True])


class PasteAfterCopySettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="paste-after-copy-cfg-")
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

    def test_defaults_validation_persistence_transfer_and_checkbox(self):
        defaults = Settings()
        self.assertFalse(defaults.capture_paste_after_copy)
        raw_defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertIs(raw_defaults["capture_paste_after_copy"], False)

        replace(defaults, capture_paste_after_copy=True).validate()
        for bad_value in (0, 1, "false", None):
            with self.subTest(bad_value=bad_value), self.assertRaises(ValueError):
                replace(defaults, capture_paste_after_copy=bad_value).validate()

        saved = Settings(capture_paste_after_copy=True, desktop_toolbar_mode=0)
        saved.save()
        self.assertTrue(Settings.load().capture_paste_after_copy)

        profile = self.root / "paste-after-copy-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertTrue(imported.capture_paste_after_copy)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

        dialog = SettingsDialog(Settings(capture_paste_after_copy=True, settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)

        checkbox = dialog.extra_controls["capture_paste_after_copy"]
        self.assertEqual(checkbox.text(), "复制截图后粘贴到输入焦点")
        self.assertTrue(checkbox.isChecked())
        self.assertTrue(checkbox.font().bold())

        checkbox.setChecked(False)
        self.assertFalse(emitted[-1].capture_paste_after_copy)
        self.assertFalse(checkbox.font().bold())

        checkbox.setChecked(True)
        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertFalse(dialog.candidate().capture_paste_after_copy)


class _SimulatedCapture(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)

    def capture(self, backend):
        geometry = QApplication.primaryScreen().geometry()
        rect = PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height())
        image = QImage(geometry.size(), QImage.Format.Format_RGB32)
        image.fill(QColor("#336699"))
        self.ready.emit(
            [ScreenFrame(ScreenMapping("synthetic", rect, rect, 1), image, "simulated")],
            {"milliseconds": 1, "issues": [], "backends": ["simulated"]},
        )

    def shutdown(self):
        pass


class _SimulatedHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.status = {}

    def configure(self, capture, pin, translate="", disabled=False):
        return self.status

    def shutdown(self):
        pass


class PasteAfterCopyControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = data_directory().parent / "work"
        work_root.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_root, prefix="paste-after-copy-ctrl-")
        assert Path(self.temp.name).resolve().is_relative_to(work_root.resolve())
        screen = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, screen.width(), screen.height()),
            PixelRect(screen.x(), screen.y(), screen.width(), screen.height()),
            1,
        )
        self.patches = [
            patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name}),
            patch("main.CaptureService", _SimulatedCapture),
            patch("main.HotkeyManager", _SimulatedHotkeys),
            patch("main.screen_mappings", return_value=[mapping]),
            patch("ui.overlay.cursor_position", return_value=(80, 80)),
        ]
        for p in self.patches:
            p.start()
        self.controller = Controller(
            self.app,
            Settings(capture_directory=self.temp.name, element_detection=0),
        )
        self.paste_count = 0
        self.controller._paste_executor = self._record_paste

    def _record_paste(self):
        self.paste_count += 1

    def tearDown(self):
        if self.controller.session:
            self.controller.session.cancel()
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

    def _wait_until(self, predicate):
        deadline = time.monotonic() + 2.0
        while not predicate() and time.monotonic() < deadline:
            self.app.processEvents()
            time.sleep(0.002)
        self.assertTrue(predicate())

    def _open_session_with_rect(self):
        self.controller.start_capture()
        self._wait_until(lambda: self.controller.session is not None)
        session = self.controller.session
        session.timer.stop()
        session.begin_drag((40, 50))
        session.end_drag((140, 110))
        return session

    def test_copy_schedules_300ms_paste_while_pin_and_interruption_do_not_paste(self):
        # 1. Default False: copy does not arm the 300ms timer.
        session = self._open_session_with_rect()
        session.commit("copy")
        self.assertIsNone(self.controller.session)
        self.assertFalse(self.controller._paste_after_copy_timer.isActive())
        self.assertEqual(self.paste_count, 0)

        # 2. Enabled True: screenshot copy arms 300ms timer after overlay exit and clipboard write.
        self.controller.apply_settings(
            replace(self.controller.settings, capture_paste_after_copy=True, capture_pin_copy=True)
        )
        session = self._open_session_with_rect()
        session.commit("copy")
        self.assertIsNone(self.controller.session)
        self.assertTrue(self.app.clipboard().mimeData().hasImage())
        self.assertTrue(self.controller._paste_after_copy_timer.isActive())
        self.assertEqual(self.controller._paste_after_copy_timer.interval(), PASTE_AFTER_COPY_DELAY_MS)
        self.controller._paste_after_copy_timer.stop()
        self.controller._execute_paste_after_copy()
        self.assertEqual(self.paste_count, 1)

        # 3. Pin with SaveAndCopy (capture_pin_copy=True) or pin context copy does NOT trigger auto-paste.
        session = self._open_session_with_rect()
        session.commit("pin")
        self.assertFalse(self.controller._paste_after_copy_timer.isActive())
        self.controller.copy_pin_image(self.controller.pins[-1].image)
        self.assertFalse(self.controller._paste_after_copy_timer.isActive())
        self.assertEqual(self.paste_count, 1)

        # 4. External clipboard change or new capture cancels pending 300ms timer.
        session = self._open_session_with_rect()
        session.commit("copy")
        self.assertTrue(self.controller._paste_after_copy_timer.isActive())
        self.app.clipboard().setText("other-clipboard-owner")
        self.assertFalse(self.controller._paste_after_copy_timer.isActive())

        session = self._open_session_with_rect()
        session.commit("copy")
        self.assertTrue(self.controller._paste_after_copy_timer.isActive())
        self.controller.start_capture()
        self.assertFalse(self.controller._paste_after_copy_timer.isActive())
        self._wait_until(lambda: self.controller.session is not None)
        self.controller.session.cancel()

        # 5. Async clipboard file encoding arms the timer only after encoding completes.
        self.controller.apply_settings(
            replace(
                self.controller.settings,
                capture_paste_after_copy=True,
                clipboard_image_file_format=0,
            )
        )
        session = self._open_session_with_rect()
        session.commit("copy")
        self._wait_until(lambda: self.controller.saves.pending == 0)
        self.assertTrue(self.controller._paste_after_copy_timer.isActive())
        self.controller._paste_after_copy_timer.stop()
        self.controller._execute_paste_after_copy()
        self.assertEqual(self.paste_count, 2)


if __name__ == "__main__":
    unittest.main()
