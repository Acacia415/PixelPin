"""Offline coverage for stop-to-save, encoding jobs and recording session cleanup."""
from __future__ import annotations

import ctypes
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Event, get_ident
import time
import unittest
from unittest.mock import Mock, patch

from PySide6.QtCore import QEvent, Qt
from PySide6.QtGui import QColor, QImage
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication
from shiboken6 import isValid

from core.geometry import PixelRect
from core.native_save_dialog import _OpenFileName, pick_recording_save_path
from core.screen_recorder import RecordingExportCancelled, encode_frames_to_file
from ui.screen_record_window import ScreenRecordWindow, _ACTIVE_ENCODERS
from utils.settings import Settings


def frame(color="blue"):
    image = QImage(64, 48, QImage.Format.Format_RGB32)
    image.fill(QColor(color))
    return image


class ScreenRecorderTranscodeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        (Path(__file__).resolve().parents[1] / "work" / "temp").mkdir(parents=True, exist_ok=True)
        temp = TemporaryDirectory(
            dir=Path(__file__).resolve().parents[1] / "work" / "temp",
            prefix="b12-",
        )
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.windows = []

    def tearDown(self):
        for window in self.windows:
            if isValid(window):
                window.close()
                window.deleteLater()
        for job in tuple(_ACTIVE_ENCODERS):
            if isValid(job):
                job.stop_and_wait()
        self.app.processEvents()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def make_window(self, *, settings=None, **kwargs):
        if settings is None:
            settings = Settings(
                capture_directory=str(self.root), record_format="gif",
                record_show_key_mouse=False, record_exit_after_encode=False,
            )
        window = ScreenRecordWindow(PixelRect(10, 10, 64, 48), settings, lambda _rect: frame(), **kwargs)
        self.windows.append(window)
        window.show_session()
        window._escape_timer.stop()
        return window

    def wait_for(self, predicate, timeout=6):
        deadline = time.monotonic() + timeout
        while not predicate() and time.monotonic() < deadline:
            self.app.processEvents()
            time.sleep(.01)
        self.assertTrue(predicate(), "Timed out waiting for the encoding state")

    def test_stop_opens_picker_and_cancelling_keeps_recording_for_retry(self):
        selected = iter((None, self.root / "retry.webp"))
        picker = Mock(side_effect=lambda *_args, **_kwargs: next(selected))
        window = self.make_window(save_path_picker=picker)
        for button in (window.record_btn, window.pause_btn, window.save_btn, window.close_btn, window.options_button):
            self.assertEqual(button.text(), "")
            self.assertTrue(button.accessibleName())
            self.assertFalse(button.icon().isNull())
        saved = []
        errors = []
        window.exported.connect(lambda *values: saved.append(values))
        window.error.connect(errors.append)
        window.record_btn.click()
        window.record_btn.click()

        self.assertEqual(picker.call_count, 1)
        initial, fmt = picker.call_args.args
        self.assertEqual((initial.parent, fmt), (self.root, "gif"))
        self.assertGreater(window.engine.frame_count, 0)
        self.assertTrue(window.save_btn.isEnabled())
        self.assertTrue(window.rerecord_btn.isEnabled())
        self.assertTrue(window.close_btn.isEnabled())
        self.assertFalse(window._closed)
        self.assertFalse(saved)

        window.save_btn.click()
        self.wait_for(lambda: bool(saved or errors))
        self.assertEqual(saved, [(self.root / "retry.webp", "manual")], errors)
        self.assertGreater(saved[0][0].stat().st_size, 0)
        self.assertFalse(window._closed)

    def test_quick_stop_encodes_off_thread_updates_progress_and_closes_after_publish(self):
        release = Event()
        threads = []
        gui_thread = get_ident()
        target = self.root / "quick.gif"
        settings = Settings(
            capture_directory=str(self.root), record_format="gif",
            save_quick_recording_enabled=True, save_quick_recording_template=str(target),
            record_exit_after_encode=True, record_show_key_mouse=False,
        )

        def encode(path, *, fmt, progress_callback, cancel_event):
            threads.append(get_ident())
            progress_callback(9, 20)
            while not release.wait(.01):
                if cancel_event.is_set():
                    raise RecordingExportCancelled()
            self.assertEqual(fmt, "gif")
            path.write_bytes(b"saved")
            progress_callback(20, 20)
            return path

        window = self.make_window(settings=settings, encoder=encode, save_path_picker=Mock())
        exported = []
        cancelled = []
        window.exported.connect(lambda path, mode: exported.append((path, mode, window._closed)))
        window.cancelled.connect(lambda: cancelled.append(True))
        window.record_btn.click()
        window.record_btn.click()
        self.wait_for(lambda: window.encode_progress.value() == 45)
        self.assertNotEqual(threads, [gui_thread])
        self.assertTrue(window.encode_progress.isVisible())
        self.assertFalse(window.save_btn.isEnabled())
        self.assertIn("45%", window.encode_progress.text())
        self.assertFalse(exported)
        window._save_path_picker.assert_not_called()

        release.set()
        self.wait_for(lambda: bool(exported))
        self.assertEqual(exported, [(target, "quick", True)])
        self.assertEqual(target.read_bytes(), b"saved")
        self.assertFalse(cancelled)
        self.assertFalse(window.border_overlay.isVisible())

    def test_cancel_quick_encoding_releases_only_its_reserved_file(self):
        original = self.root / "quick.gif"
        original.write_bytes(b"existing recording")
        started = []

        def encode(path, *, fmt, progress_callback, cancel_event):
            started.append(path)
            progress_callback(1, 10)
            if cancel_event.wait(4):
                raise RecordingExportCancelled()
            raise RuntimeError("Expected cancellation")

        settings = Settings(
            capture_directory=str(self.root), record_format="gif",
            save_quick_recording_enabled=True, save_quick_recording_template=str(original),
            save_quick_recording_conflict=1,
        )
        window = self.make_window(settings=settings, encoder=encode)
        exported = []
        window.exported.connect(lambda *values: exported.append(values))
        window.record_btn.click()
        window.record_btn.click()
        self.wait_for(lambda: window.encode_progress.value() == 10)
        self.assertEqual(started, [self.root / "quick_1.gif"])
        self.assertTrue(started[0].is_file())
        window.cancel_encode_btn.click()
        self.wait_for(lambda: not window._exporting)
        self.assertFalse(started[0].exists())
        self.assertEqual(original.read_bytes(), b"existing recording")
        self.assertTrue(window.save_btn.isEnabled())
        self.assertTrue(window.rerecord_btn.isEnabled())
        self.assertFalse(window._closed)
        self.assertFalse(exported)

    def test_escape_polling_ignores_startup_hold_and_escape_after_picker_cancel(self):
        pressed = True
        window = None

        def picker(*_args, **_kwargs):
            nonlocal pressed
            self.assertTrue(window._save_dialog_open)
            pressed = True
            window._poll_escape()
            self.assertFalse(window._closed)
            return None

        window = self.make_window(escape_pressed=lambda: pressed, save_path_picker=picker)
        window.countdown_seconds = 5
        window.record_btn.click()
        window._poll_escape()
        self.assertGreater(window.border_overlay.countdown, 0)
        pressed = False
        window._poll_escape()
        pressed = True
        window._poll_escape()
        self.assertEqual(window.border_overlay.countdown, 0)
        self.assertFalse(window.engine.is_recording)
        window._poll_escape()
        self.assertFalse(window._closed)

        pressed = False
        window._poll_escape()
        window.countdown_seconds = 0
        window.record_btn.click()
        window.record_btn.click()
        window._poll_escape()
        self.assertFalse(window._closed)
        self.assertTrue(window.save_btn.isEnabled())
        pressed = False
        window._poll_escape()
        pressed = True
        window._poll_escape()
        self.assertTrue(window._closed)

    def test_focused_escape_during_recording_closes_without_opening_picker(self):
        picker = Mock()
        window = self.make_window(save_path_picker=picker)
        cancelled = []
        window.cancelled.connect(lambda: cancelled.append(True))
        window.record_btn.click()
        window.record_btn.setFocus()
        self.app.processEvents()
        QTest.keyClick(window.record_btn, Qt.Key.Key_Escape)
        self.assertEqual(cancelled, [True])
        self.assertFalse(window.engine.is_recording)
        self.assertFalse(window.border_overlay.isVisible())
        self.assertFalse(window.camera_overlay.isVisible())
        picker.assert_not_called()

    def test_system_close_signals_once_while_encoder_stops_in_background(self):
        entered = Event()
        stopped = Event()

        def encode(path, *, fmt, progress_callback, cancel_event):
            entered.set()
            if cancel_event.wait(4):
                stopped.set()
                raise RecordingExportCancelled()
            raise RuntimeError("Expected cancellation")

        window = self.make_window(encoder=encode)
        cancelled = []
        exported = []
        window.cancelled.connect(lambda: cancelled.append(True))
        window.exported.connect(lambda *values: exported.append(values))
        window.record_btn.click()
        window.record_btn.click()
        window.export_manual(self.root / "closed.gif")
        self.wait_for(entered.is_set)
        window.close()
        window.cancel()
        self.assertEqual(cancelled, [True])
        self.assertTrue(window._closed)
        self.assertFalse(window.border_overlay.isVisible())
        self.assertFalse(window.camera_overlay.isVisible())
        self.wait_for(lambda: stopped.is_set() and not _ACTIVE_ENCODERS)
        self.assertFalse(exported)
        self.assertFalse((self.root / "closed.gif").exists())

    def test_clip_with_audio_encodes_and_muxes_on_the_worker(self):
        settings = Settings(
            capture_directory=str(self.root), record_format="mp4", record_exit_after_encode=False,
            record_show_key_mouse=False,
        )
        window = self.make_window(settings=settings)
        saved = []
        window.exported.connect(lambda *values: saved.append(values))
        window.record_btn.click()
        window._timer.stop()
        window.capture_tick(timestamp_s=.05)
        window.record_btn.click()
        target = self.root / "audio.mp4"
        with patch.object(window.engine, "audio_pcm", return_value=b"\x01\0\x01\0" * 4800):
            window.export_manual(target, background=True)
            self.wait_for(lambda: bool(saved))
        payload = target.read_bytes()
        self.assertIn(b"vide", payload)
        self.assertIn(b"mp4a", payload)

    def test_cancelled_encoding_leaves_original_file_and_never_reports_completion(self):
        for ext in ("mp4", "gif", "webp"):
            with self.subTest(ext=ext):
                target = self.root / f"existing.{ext}"
                target.write_bytes(b"keep this")
                cancel = Event()
                progress = []

                def report(done, total):
                    progress.append((done, total))
                    if done > 0 and done == total - 1:
                        cancel.set()

                with self.assertRaises(RecordingExportCancelled):
                    encode_frames_to_file(
                        [frame("blue"), frame("red")], [50, 50], target,
                        progress_callback=report, cancel_event=cancel,
                    )
                self.assertGreater(len(progress), 1)
                self.assertTrue(all(done < total for done, total in progress))
                self.assertEqual(target.read_bytes(), b"keep this")
                self.assertEqual(list(self.root.glob("*.rec_tmp.*")), [])

    def test_win32_picker_exposes_formats_uses_webp_suffix_and_rejects_c_drive(self):
        labels = "MP4 (*.mp4)\0*.mp4\0GIF (*.gif)\0*.gif\0WEBP (*.webp)\0*.webp\0\0"
        target = self.root / "native"

        def select(pointer):
            options = ctypes.cast(pointer, ctypes.POINTER(_OpenFileName)).contents
            self.assertEqual(ctypes.wstring_at(options.lpstrFilter, len(labels)), labels)
            self.assertEqual(options.nFilterIndex, 1)
            self.assertEqual(options.hwndOwner, 123)
            self.assertTrue(options.Flags & 0x00010000)
            options.nFilterIndex = 3
            name = ctypes.create_unicode_buffer(str(target))
            ctypes.memmove(options.lpstrFile, name, ctypes.sizeof(name))
            return True

        dll = Mock(GetSaveFileNameW=Mock(side_effect=select))
        with patch("core.native_save_dialog.ct.WinDLL", return_value=dll):
            self.assertEqual(
                pick_recording_save_path(self.root / "demo.mp4", "mp4", owner=123),
                target.with_suffix(".webp"),
            )
            target = Path("C:/b12-rejected")
            with self.assertRaisesRegex(ValueError, "D 盘"):
                pick_recording_save_path(self.root / "demo.mp4", "mp4", owner=123)
            dll.GetSaveFileNameW.side_effect = None
            dll.GetSaveFileNameW.return_value = False
            dll.CommDlgExtendedError.return_value = 0
            self.assertIsNone(pick_recording_save_path(self.root / "demo.mp4", "mp4"))
