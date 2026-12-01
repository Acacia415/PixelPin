"""Complete controller flows with simulated capture and no native hotkey hooks."""
import os
from pathlib import Path
import tempfile
import time
import unittest
from dataclasses import replace
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, Signal, QPoint, QPointF, QTimer
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication, QMessageBox, QSystemTrayIcon
from PySide6.QtCore import Qt

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.magnifier import MagnifierOptions
from core.measurements import MeasurementOptions
from core.tray_actions import TrayAction
from main import Controller
from utils.settings import Settings, data_directory
from ui.theme import apply_theme


class SimulatedCapture(QObject):
    ready = Signal(object, object)
    failed = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.calls = []
        self.stopped = False

    def capture(self, backend):
        self.calls.append(backend)
        geometry = QApplication.primaryScreen().geometry()
        rect = PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height())
        image = QImage(geometry.size(), QImage.Format.Format_RGB32)
        image.fill(QColor("#2596be"))
        self.ready.emit([ScreenFrame(ScreenMapping("synthetic", rect, rect, 1), image, "simulated")],
                        {"milliseconds": 1, "issues": [], "backends": ["simulated"]})

    def shutdown(self):
        self.stopped = True


class SimulatedHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.stopped = False

    def configure(self, capture, pin, translate="", disabled=False):
        labels = {"capture": capture, "pin": pin}
        if translate:
            labels["translate"] = translate
        self.status = {action: {"key": key, "registered": not disabled, "disabled": disabled}
                       for action, key in labels.items()}
        return self.status

    def shutdown(self):
        self.stopped = True


class ControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        root = data_directory().parent / "work"
        root.mkdir(parents=True, exist_ok=True)
        self.temporary = tempfile.TemporaryDirectory(dir=root, prefix="controller-test-")
        # This absolute temporary directory is verified before its recursive cleanup.
        assert Path(self.temporary.name).resolve().is_relative_to(root.resolve())
        screen = self.app.primaryScreen().geometry()
        mapping = ScreenMapping("synthetic", PixelRect(0, 0, screen.width(), screen.height()),
                                PixelRect(screen.x(), screen.y(), screen.width(), screen.height()), 1)
        self.patches = [patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temporary.name}),
                        patch("main.CaptureService", SimulatedCapture),
                        patch("main.HotkeyManager", SimulatedHotkeys),
                        patch("main.screen_mappings", return_value=[mapping]),
                        patch("ui.overlay.cursor_position", return_value=(100, 100))]
        for item in self.patches:
            item.start()
        self.controller = Controller(self.app, Settings(capture_directory=self.temporary.name, element_detection=False))

    def tearDown(self):
        if self.controller.session:
            self.controller.session.cancel()
        self.controller.shutdown()
        self.app.aboutToQuit.disconnect(self.controller.shutdown)
        self.controller.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        for item in reversed(self.patches):
            item.stop()
        self.temporary.cleanup()

    def wait_until(self, predicate):
        deadline = time.monotonic() + 2
        while not predicate() and time.monotonic() < deadline:
            self.app.processEvents()
            time.sleep(0.002)
        self.assertTrue(predicate())

    def test_desktop_capture_hides_until_cancel_and_failure_restores(self):
        self.controller.apply_settings(replace(self.controller.settings,desktop_toolbar_mode=1))
        self.controller.desktop_tools.action_requested.emit('screenshot')
        self.assertFalse(self.controller.desktop_tools.strip.isVisible())
        self.wait_until(lambda:self.controller.session is not None)
        self.assertFalse(self.controller.desktop_tools.strip.isVisible())
        self.controller.session.cancel()
        self.assertTrue(self.controller.desktop_tools.strip.isVisible())
        self.controller.desktop_tools.set_capture_active(True)
        self.controller.capture_failed('synthetic failure')
        self.assertTrue(self.controller.desktop_tools.strip.isVisible())

    def test_desktop_delay_cancels_on_immediate_capture_and_shutdown(self):
        self.controller.desktop_action('delayScreenshot')
        self.assertEqual(self.controller._delayed_capture_timer.interval(),3000)
        self.assertTrue(self.controller._delayed_capture_timer.isActive())
        self.controller.start_capture()
        self.assertFalse(self.controller._delayed_capture_timer.isActive())
        self.wait_until(lambda:self.controller.session is not None)
        self.controller.session.cancel()
        self.controller.desktop_action('delayScreenshot')
        self.controller.shutdown()
        self.assertFalse(self.controller._delayed_capture_timer.isActive())

    def test_desktop_preferences_merge_without_overwriting_newer_translation(self):
        stale = self.controller.settings
        self.controller.apply_settings(replace(stale,local_model='newer-model'))
        with patch.object(Settings,'save'):
            self.controller.apply_desktop_settings(replace(stale,desktop_toolbar_mode=1,desktop_idle_opacity=40))
        self.assertEqual(self.controller.settings.local_model,'newer-model')
        self.assertEqual(self.controller.settings.desktop_toolbar_mode,1)

    def test_desktop_settings_entry_opens_main_configuration(self):
        self.controller.desktop_tools.configuration_requested.emit()
        self.assertIsNotNone(self.controller.settings_dialog)
        self.assertEqual(self.controller.settings_dialog.navigation.currentRow(),0)

    def test_desktop_permanent_close_disables_entry_without_quitting_app(self):
        from ui.desktop_tools import DesktopCloseConfirmDialog
        from PySide6.QtWidgets import QDialog
        self.controller.apply_settings(replace(self.controller.settings,desktop_toolbar_mode=0))
        with patch.object(DesktopCloseConfirmDialog,'exec',return_value=QDialog.DialogCode.Accepted), \
             patch.object(self.controller.desktop_tools.store,'set_hidden_until'), patch.object(Settings,'save'):
            self.controller.desktop_tools.confirm_permanent_close()
        self.assertEqual(self.controller.settings.desktop_toolbar_mode,2)
        self.assertFalse(self.controller.desktop_tools.ball.isVisible())
        self.assertFalse(self.controller.exit_pending)

    def capture(self):
        self.controller.hotkeys.activated.emit("capture")
        self.wait_until(lambda: self.controller.session is not None)
        session = self.controller.session
        session.timer.stop()
        return session

    def key(self, window, key):
        self.app.sendEvent(window, QKeyEvent(QEvent.Type.KeyPress, key, Qt.KeyboardModifier.NoModifier))

    def test_translate_capture_updates_original_position_pin_without_a_result_dialog(self):
        from core.ocr import OcrResult
        from core.translator import TranslatedBlock, TranslationOutcome
        class Runner(QObject):
            completed = Signal(int, object, object)
            failed = Signal(int, str)
            def start(self, image, settings, cached):
                return 1
            def shutdown(self, wait=False):
                pass
        with patch("ui.inplace_translation.AsyncTranslateRunner", Runner):
            self.app.clipboard().setText("preserved")
            self.controller.hotkey("translate")
            self.wait_until(lambda: self.controller.session is not None)
            session = self.controller.session
            session.timer.stop()
            self.assertEqual(session.auto_commit_action, "translate")
            session.begin_drag((50, 60))
            session.end_drag((150, 100))
            self.assertIsNone(self.controller.session)
            self.assertEqual(len(self.controller.pins), 1)
            window = self.controller.pins[0]
            self.assertEqual((window.image.width(), window.image.height()), (101, 41))
            self.assertEqual(window.content_global_rect().topLeft(), QPoint(50, 60))
            geometry = window.geometry()
            outcome = TranslationOutcome("local", "test", "en", "zh-CHS",
                (TranslatedBlock("Hello", "你好", PixelRect(5, 5, 70, 20)),), 1)
            window.translation._runner.completed.emit(1, outcome, OcrResult(()))
            self.assertEqual(window.geometry(), geometry)
            self.assertEqual(window.display_image.size(), window.image.size())
            self.assertNotEqual(window.display_image.pixelColor(6, 6), window.image.pixelColor(6, 6))
            self.assertIsNone(self.controller.settings_dialog)
            self.assertEqual(self.app.clipboard().text(), "preserved")
            window.close()
            session = self.capture()
            self.assertIsNone(session.auto_commit_action)

    def test_settings_are_nonmodal_reused_apply_at_runtime_and_persist_on_close(self):
        with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temporary.name}), \
                patch("main.SettingsDialog.exec", side_effect=AssertionError("must remain nonmodal")):
            self.controller.open_settings()
            window = self.controller.settings_dialog
            self.assertTrue(window.isVisible())
            self.assertFalse(window.isModal())
            self.assertEqual(window.windowTitle(), "PixelPin 配置")
            self.controller.open_settings()
            self.assertIs(self.controller.settings_dialog, window)
            window.element_detection.setCurrentIndex(window.element_detection.findData(2))
            self.assertEqual(self.controller.settings.element_detection, 2)
            self.assertFalse((Path(self.temporary.name) / "settings.json").exists())
            window.close()
            self.assertIsNone(self.controller.settings_dialog)
            self.assertEqual(Settings.load().element_detection, 2)

    def test_invalid_settings_do_not_replace_runtime_values_or_prevent_application_shutdown(self):
        with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temporary.name}):
            self.controller.open_settings()
            window = self.controller.settings_dialog
            window.pin_topmost.setChecked(False)
            window.capture.setText("F3")
            window.capture.editingFinished.emit()
            self.assertEqual(self.controller.settings.capture_hotkey, "F1")
            self.assertIn("未应用", window.status.text())
            window.close()
            self.assertTrue(window.isVisible())
            self.controller.shutdown()
            saved = Settings.load()
            self.assertFalse(saved.pin_default_topmost)
            self.assertEqual(saved.capture_hotkey, "F1")
            self.assertIsNone(self.controller.settings_dialog)

    def test_modeless_settings_keep_external_tray_and_capture_choices(self):
        with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temporary.name}):
            self.controller.open_settings()
            window = self.controller.settings_dialog
            self.controller.set_shortcuts_disabled(True)
            self.controller.save_measurement_options(MeasurementOptions('dp', False, True))
            self.assertTrue(window.shortcuts_disabled.isChecked())
            self.assertEqual(window.information_unit.currentData(), 'dp')
            self.assertFalse(window.show_position.isChecked())
            window.material.setCurrentIndex(window.material.findData('solid'))
            window.close()
            saved = Settings.load()
            self.assertTrue(saved.shortcuts_disabled)
            self.assertEqual(saved.information_unit, 'dp')
            self.assertFalse(saved.information_show_position)
            self.assertEqual(saved.glass_effect, 'solid')

    def test_configuration_is_the_window_entry_and_no_tray_close_can_exit(self):
        self.controller.exit_on_settings_close = False
        self.controller.configuration_action.trigger()
        first = self.controller.settings_dialog
        self.assertTrue(first.isVisible())
        self.assertFalse(any('工作台' in action.text() for action in self.controller.tray_menu.actions()))
        first.close()
        self.assertFalse(self.controller.exit_pending)
        self.controller.open_settings()
        self.controller.exit_on_settings_close = True
        with patch.object(self.controller, 'request_quit') as quit_requested:
            self.controller.settings_dialog.close()
        quit_requested.assert_called_once()

    def test_tray_double_click_cancels_single_and_second_release(self):
        self.controller.settings = replace(self.controller.settings,
            tray_single_action=int(TrayAction.CAPTURE), tray_double_action=int(TrayAction.CONFIGURATION))
        reason = QSystemTrayIcon.ActivationReason
        with patch.object(self.controller, 'start_capture') as capture, \
                patch.object(self.controller, 'open_settings') as configuration:
            self.controller.tray_activated(reason.Trigger)
            self.assertTrue(self.controller._tray_click_timer.isActive())
            self.controller.tray_activated(reason.DoubleClick)
            configuration.assert_called_once()
            self.controller.tray_activated(reason.Trigger)
            self.controller.finish_tray_click()
            capture.assert_not_called()

    def test_tray_single_middle_and_context_menu_are_independent(self):
        self.controller.settings = replace(self.controller.settings,
            tray_single_action=int(TrayAction.CAPTURE), tray_middle_action=int(TrayAction.PIN))
        reason = QSystemTrayIcon.ActivationReason
        with patch.object(self.controller, 'start_capture') as capture, \
                patch.object(self.controller, 'pin_clipboard') as pin:
            self.controller.tray_activated(reason.Trigger)
            self.controller.finish_tray_click()
            capture.assert_called_once()
            self.controller.tray_activated(reason.MiddleClick)
            pin.assert_called_once()
            self.controller.tray_activated(reason.Trigger)
            self.controller.tray_activated(reason.Context)
            self.controller.finish_tray_click()
            capture.assert_called_once()

    def test_tray_commands_toggle_shortcuts_and_actual_pin_visibility(self):
        with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temporary.name}):
            self.controller.dispatch_tray_action(TrayAction.SHORTCUTS)
            self.assertTrue(Settings.load().shortcuts_disabled)
            self.controller.dispatch_tray_action(TrayAction.SHORTCUTS)
            self.assertFalse(Settings.load().shortcuts_disabled)
            image = QImage(80, 40, QImage.Format.Format_RGB32)
            image.fill(QColor('white'))
            pin = self.controller.pin_image(image)
            self.controller.dispatch_tray_action(TrayAction.PIN_VISIBILITY)
            self.assertFalse(pin.isVisible())
            self.controller.dispatch_tray_action(TrayAction.PIN_VISIBILITY)
            self.assertTrue(pin.isVisible())

    def test_theme_font_and_tray_preferences_apply_and_survive_close(self):
        with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temporary.name}):
            self.controller.open_settings()
            window = self.controller.settings_dialog
            font = next((window.theme_font.itemData(i) for i in range(window.theme_font.count())
                         if window.theme_font.itemData(i) != window.theme_font.currentData()), None)
            if font is None:
                self.skipTest('A second installed font is required')
            window.theme_font.setCurrentIndex(window.theme_font.findData(font))
            self.assertEqual(self.controller.settings.theme_font, font)
            self.assertEqual(self.app.font().family(), font)
            window.tray_middle.setCurrentIndex(window.tray_middle.findData(int(TrayAction.PIN)))
            window.close()
            saved = Settings.load()
            self.assertEqual(saved.theme_font, font)
            self.assertEqual(saved.tray_middle_action, int(TrayAction.PIN))

    def test_disabled_shortcuts_persist_and_do_not_trigger_a_capture(self):
        with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temporary.name}):
            self.controller.set_shortcuts_disabled(True)
            self.controller.hotkey("capture")
            self.app.processEvents()
            self.assertIsNone(self.controller.session)
            self.assertTrue(Settings.load().shortcuts_disabled)
            self.assertIn("已禁用", self.controller.last_message)
            self.controller.set_shortcuts_disabled(False)
            self.capture()

    def test_tray_pin_batches_preserve_locks_and_closed_pin_history(self):
        image = QImage(120, 80, QImage.Format.Format_RGB32)
        image.fill(QColor("#234567"))
        first = self.controller.pin_image(image)
        locked = self.controller.pin_image(image)
        locked.set_locked(True)
        self.controller.set_pins_thumbnail(True)
        self.assertTrue(first.thumbnail_mode)
        self.assertFalse(locked.thumbnail_mode)
        self.controller.toggle_pins_visibility()
        self.assertFalse(first.isVisible())
        self.controller.toggle_pins_visibility()
        self.assertTrue(first.isVisible())
        self.controller.close_all_pins()
        self.assertEqual(self.controller.pins, [locked])
        self.assertEqual(len(self.controller.closed_pins), 1)
        self.controller.clear_closed_pins()
        self.assertFalse(self.controller.closed_pins)
        locked.set_locked(False)
        self.controller.destroy_all_pins()
        self.assertFalse(self.controller.pins)
        self.assertFalse(self.controller.closed_pins)

    def test_information_choices_save_on_d_and_survive_a_cancelled_capture(self):
        with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temporary.name}):
            session = self.capture()
            session.selection = PixelRect(10, 20, 100, 80)
            expected = MeasurementOptions("dp", False, False)
            session.set_measurement_options(expected)
            saved = Settings.load()
            self.assertEqual((saved.information_unit, saved.information_show_position,
                              saved.information_show_unit), ("dp", False, False))
            saved_path = Path(self.temporary.name) / "settings.json"
            self.assertEqual(saved_path.drive.upper(), "D:")
            self.assertFalse(saved_path.with_suffix(".json.tmp").exists())
            session.cancel()
            session = self.capture()
            self.assertEqual(session.measurement_options, expected)
            session.cancel()

    def test_magnifier_choices_save_on_d_and_survive_a_cancelled_capture(self):
        with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temporary.name}):
            session = self.capture()
            session.selection = PixelRect(40, 50, 120, 90)
            session.show_selection_tools()
            self.assertTrue(session.switch_color_format())
            self.assertTrue(session.switch_coordinate_mode())
            expected = MagnifierOptions("#HEX", True)
            self.assertEqual(session.magnifier_options, expected)
            saved = Settings.load()
            self.assertEqual((saved.magnifier_color_format, saved.magnifier_relative_coords), ("#HEX", True))
            saved_path = Path(self.temporary.name) / "settings.json"
            self.assertEqual(saved_path.drive.upper(), "D:")
            self.assertFalse(saved_path.with_suffix(".json.tmp").exists())
            session.cancel()
            session = self.capture()
            self.assertEqual(session.magnifier_options, expected)
            session.cancel()

    def test_last_selection_survives_cancelled_capture_and_applies_in_editor(self):
        with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temporary.name}):
            first = self.capture()
            first.begin_drag((40, 55))
            first.end_drag((179, 144))
            self.key(first.windows[0], Qt.Key.Key_Return)
            self.assertEqual(self.controller.last_selection, PixelRect(40, 55, 140, 90))

            second = self.capture()
            second.begin_drag((10, 10))
            second.end_drag((60, 60))
            second.cancel()
            self.assertEqual(self.controller.last_selection, PixelRect(40, 55, 140, 90))

            third = self.capture()
            third.selection = PixelRect(5, 5, 30, 30)
            third.edit_measurements(third.windows[0])
            editor = third.measurement_editor
            self.assertTrue(editor.apply_last_selection())
            editor.accept()
            self.assertEqual(third.selection, PixelRect(40, 55, 140, 90))
            self.key(third.windows[0], Qt.Key.Key_Return)
            image = self.app.clipboard().image()
            self.assertEqual((image.width(), image.height()), (140, 90))

    def test_capture_copy_pin_close_and_shutdown(self):
        session = self.capture()
        session.begin_drag((50, 60))
        session.end_drag((250, 160))
        self.key(session.windows[0], Qt.Key.Key_Return)
        self.assertIsNone(self.controller.session)
        image = self.app.clipboard().image()
        self.assertEqual((image.width(), image.height()), (201, 101))
        self.assertEqual(image.pixelColor(100, 50), QColor("#2596be"))
        self.controller.hotkeys.activated.emit("pin")
        self.assertEqual(len(self.controller.pins), 1)
        self.key(self.controller.pins[0], Qt.Key.Key_Escape)
        self.assertIsNotNone(self.controller.pins[0].confirm_dialog)
        self.controller.pins[0].confirm_dialog.yes_button.click()
        self.app.processEvents()
        self.assertEqual(self.controller.pins, [])
        self.controller.shutdown()
        self.assertTrue(self.controller.service.stopped)
        self.assertTrue(self.controller.hotkeys.stopped)

    def test_cancel_preserves_clipboard_and_clears_session(self):
        self.app.clipboard().setText("preserve me")
        session = self.capture()
        self.key(session.windows[0], Qt.Key.Key_Escape)
        self.assertIsNone(self.controller.session)
        self.assertEqual(self.app.clipboard().text(), "preserve me")

    def test_tray_restores_click_through_pins(self):
        image = QImage(100, 60, QImage.Format.Format_RGB32)
        image.fill(QColor("#2596be"))
        self.controller.pin_image(image)
        pin = self.controller.pins[0]
        pin.set_click_through(True)
        self.assertTrue(self.controller.restore_pins_action.isEnabled())
        self.controller.restore_pins_action.trigger()
        self.assertFalse(pin.click_through)
        self.assertFalse(self.controller.restore_pins_action.isEnabled())
        pin.set_click_through(True)
        self.controller.restore_pins_action.trigger()
        self.assertFalse(pin.click_through)
        self.assertFalse(self.controller.restore_pins_action.isEnabled())

    def test_save_exports_original_pixels_to_png(self):
        self.controller.apply_settings(replace(self.controller.settings, save_dialog_style=0))
        session = self.capture()
        session.begin_drag((50, 60))
        session.end_drag((250, 160))
        target = str(Path(self.temporary.name) / "capture.png")
        with patch("main.pick_save_path", return_value=(target, "PNG")):
            session.commit("save")
        self.wait_until(lambda:self.controller.saves.pending==0)
        image = QImage(target)
        self.assertFalse(image.isNull())
        self.assertEqual((image.width(), image.height()), (201, 101))
        self.assertEqual(image.pixelColor(199, 99), QColor("#2596be"))

    def test_quick_save_and_matching_auto_save_write_once_each_without_dialog(self):
        self.controller.apply_settings(replace(self.controller.settings,save_auto_enabled=True,
            save_auto_types=16,save_quick_template='quick_%width%x%height%.png',save_auto_template='auto.png',
            save_quick_notification=False))
        session=self.capture()
        session.begin_drag((50,60))
        session.end_drag((150,100))
        with patch('main.pick_save_path') as dialog:
            session.configured_click((80,80),7)
            self.wait_until(lambda:self.controller.saves.pending==0)
            dialog.assert_not_called()
            self.assertEqual(self.controller._save_dialogs, [])
        folder=Path(self.temporary.name)
        quick=folder/'quick_101x41.png'
        auto=folder/'PixelPinAutoSave'/'auto.png'
        self.assertTrue(quick.exists())
        self.assertTrue(auto.exists())
        self.assertEqual(len(list(auto.parent.glob('*.png'))),1)
        self.assertEqual(QImage(str(quick)).pixelColor(50,20),QColor('#2596be'))

    def test_manual_cancel_preserves_automatic_save_but_no_manual_output(self):
        self.controller.apply_settings(replace(self.controller.settings,save_auto_enabled=True,
                                               save_auto_types=16,save_auto_template='cancel-auto.png'))
        session=self.capture()
        session.begin_drag((50,60))
        session.end_drag((150,100))
        session.commit('save')
        self.controller._save_dialogs[-1].reject()
        self.wait_until(lambda:self.controller.saves.pending==0)
        folder=Path(self.temporary.name)
        self.assertTrue((folder/'PixelPinAutoSave'/'cancel-auto.png').is_file())
        self.assertEqual(list(folder.glob('*.png')),[])

    def test_save_notification_click_is_explicit_one_shot_and_expires(self):
        from core.save_service import SaveResult
        path=Path(self.temporary.name)/'notification.png'
        image=QImage(20,10,QImage.Format.Format_RGB32)
        image.fill(QColor('blue'))
        image.save(str(path))
        settings=replace(self.controller.settings,save_quick_notification=True,save_quick_notification_action=0)
        with patch('main.locate_saved_file') as locate:
            self.controller.save_completed(SaveResult('quick',path,settings))
            locate.assert_not_called()
            self.controller.save_notification_clicked()
            self.controller.save_notification_clicked()
            locate.assert_called_once_with(path)
            self.controller._save_notification=(path,0,time.monotonic()-31)
            self.controller.save_notification_clicked()
            locate.assert_called_once_with(path)

    def test_quit_waits_for_pending_image_write_before_quitting(self):
        from threading import Event
        from core.save_service import write_save_request
        gate=Event()
        started=Event()
        def delayed(*args,**kwargs):
            started.set()
            gate.wait(timeout=3)
            return write_save_request(*args,**kwargs)
        image=QImage(20,10,QImage.Format.Format_RGB32)
        image.fill(QColor('green'))
        try:
            with patch('core.save_service.write_save_request',side_effect=delayed),patch.object(self.app,'quit') as quit_app:
                self.controller.queue_save(image,'quick')
                self.wait_until(started.is_set)
                self.controller.request_quit()
                self.assertTrue(self.controller.exit_pending)
                quit_app.assert_not_called()
                gate.set()
                self.wait_until(lambda:quit_app.called)
                self.assertEqual(self.controller.saves.pending,0)
                quit_app.assert_called_once()
                self.assertEqual(len(list(Path(self.temporary.name).glob('PixelPin_*.png'))),1)
        finally:
            gate.set()

    def test_manual_extension_remembering_updates_current_ui_without_losing_newer_edits(self):
        from core.save_service import SaveResult
        image=QImage(20,10,QImage.Format.Format_RGB32)
        image.fill(QColor('red'))
        path=Path(self.temporary.name)/'manual.webp'
        image.save(str(path))
        previous=self.controller.settings
        self.controller.open_settings()
        self.controller.apply_settings(replace(previous,pin_wheel_step=37))
        self.controller.save_completed(SaveResult('manual',path,previous))
        self.assertEqual(self.controller.settings.save_format,'webp')
        self.assertTrue(self.controller.settings.save_manual_template.endswith('.webp'))
        self.assertEqual(self.controller.settings.pin_wheel_step,37)
        self.assertEqual(self.controller.settings_dialog.save_sections[0].template.selector.currentText(),'.webp')
        loaded=Settings.load()
        self.assertEqual(loaded.save_format,'webp')
        self.assertEqual(loaded.pin_wheel_step,37)

    def test_manual_dialog_filter_tracks_template_suffix_instead_of_stale_last_format(self):
        image=QImage(20,10,QImage.Format.Format_RGB32)
        image.fill(QColor('blue'))
        self.controller.apply_settings(replace(self.controller.settings, save_dialog_style=0,
                                               save_manual_template='shot.tiff', save_format='jpg'))
        with patch('main.pick_save_path', return_value=('','')) as dialog:
            self.controller.save_image(image)
        self.assertEqual(dialog.call_args.args[1], 'tiff')

    def test_modern_pin_save_commits_resized_image_and_restores_pin_on_done(self):
        source = QImage(60, 30, QImage.Format.Format_RGB32)
        source.fill(QColor('#c21446'))
        self.controller.pin_image(source)
        pin = self.controller.pins[-1]
        pin.save_requested.emit(source)
        dialog = self.controller._save_dialogs[-1]
        self.assertFalse(pin.isVisible())
        dialog.filename.setText('resized')
        dialog.lock_aspect.setChecked(True)
        dialog.width_input.setValue(24)
        dialog._toggle_preview()
        self.wait_until(dialog.save_button.isEnabled)
        self.assertEqual(dialog.preview.image.width(), 24)
        dialog.save_button.click()
        self.wait_until(lambda: dialog.saved_path is not None)
        exported = QImage(str(dialog.saved_path))
        self.assertEqual((exported.width(), exported.height()), (24, 12))
        self.assertEqual(exported.pixelColor(10, 5), QColor('#c21446'))
        self.assertFalse(pin.isVisible())
        dialog.done_button.click()
        self.assertTrue(pin.isVisible())
        self.assertEqual(self.controller._save_dialogs, [])

        pin.save_requested.emit(source)
        dialog = self.controller._save_dialogs[-1]
        pin.destroy_pin()
        dialog.reject()
        self.assertFalse(pin.isVisible())
        self.assertEqual(self.controller.pins, [])

    def test_modern_pdf_writes_pages_without_remembering_pdf_as_image_format(self):
        from PySide6.QtPdf import QPdfDocument

        source = QImage(150, 800, QImage.Format.Format_RGB32)
        source.fill(QColor('blue'))
        self.controller.save_image(source)
        dialog = self.controller._save_dialogs[-1]
        dialog.filename.setText('long-image')
        dialog.width_input.setValue(75)
        dialog.format.setCurrentIndex(dialog.format.findData('jpg'))
        self.assertTrue(dialog.quality.isEnabled())
        dialog.quality.setValue(74)
        dialog.format.setCurrentIndex(dialog.format.findData('pdf'))
        self.assertTrue(dialog.resize_controls.isHidden())
        self.assertTrue(dialog.quality_controls.isHidden())
        self.assertEqual(dialog.width_input.value(), 150)
        self.wait_until(dialog.save_button.isEnabled)
        dialog.pagination.setCurrentIndex(dialog.pagination.findData('multiple'))
        self.wait_until(dialog.save_button.isEnabled)
        self.assertGreater(dialog.page.maximum(), 1)
        dialog.page.setValue(2)
        self.assertFalse(dialog.preview.image.isNull())
        dialog.save_button.click()
        self.wait_until(lambda: dialog.saved_path is not None)
        document = QPdfDocument(self.controller)
        try:
            self.assertEqual(document.load(str(dialog.saved_path)), QPdfDocument.Error.None_)
            self.assertGreater(document.pageCount(), 1)
        finally:
            document.close()
        self.assertEqual(self.controller.settings.save_format, 'png')
        self.wait_until(lambda: self.controller.settings.save_quality == 74)
        self.assertEqual(Settings.load().save_quality, 74)

    def test_modern_overwrite_cancel_preserves_file_and_retry_reuses_prepared_bytes(self):
        source = QImage(20, 10, QImage.Format.Format_RGB32)
        source.fill(QColor('blue'))
        self.controller.save_image(source)
        dialog = self.controller._save_dialogs[-1]
        dialog.filename.setText('existing')
        path = Path(self.temporary.name) / 'existing.png'
        path.write_bytes(b'original bytes')
        self.wait_until(dialog.save_button.isEnabled)
        dialog.directory.setText('C:\\forbidden')
        self.assertFalse(dialog.save_button.isEnabled())
        dialog.directory.setText(self.temporary.name)
        self.assertTrue(dialog.save_button.isEnabled())

        def select(button_role):
            box = self.app.activeModalWidget()
            if isinstance(box, QMessageBox):
                for button in box.buttons():
                    if box.buttonRole(button) == button_role:
                        button.click()
                        break

        QTimer.singleShot(0, lambda: select(QMessageBox.ButtonRole.RejectRole))
        dialog.save_button.click()
        self.assertEqual(path.read_bytes(), b'original bytes')
        self.assertEqual(self.controller.saves.pending, 0)
        self.assertTrue(dialog.save_button.isEnabled())
        with patch('core.save_service.atomic_write_bytes', side_effect=OSError('目标不可写')):
            QTimer.singleShot(0, lambda: select(QMessageBox.ButtonRole.AcceptRole))
            dialog.save_button.click()
            self.assertFalse(dialog.close())
            self.wait_until(dialog.save_button.isEnabled)
        self.assertEqual(path.read_bytes(), b'original bytes')
        self.assertIn('目标不可写', dialog.status.text())
        QTimer.singleShot(0, lambda: select(QMessageBox.ButtonRole.AcceptRole))
        dialog.save_button.click()
        self.wait_until(lambda: dialog.saved_path is not None)
        self.assertEqual(path.read_bytes(), dialog.prepared.payload)

    def test_modern_queued_save_does_not_overwrite_a_file_created_after_submission(self):
        from threading import Event
        from core.save_service import write_save_request

        source = QImage(20, 10, QImage.Format.Format_RGB32)
        source.fill(QColor('blue'))
        self.controller.save_image(source)
        dialog = self.controller._save_dialogs[-1]
        dialog.filename.setText('same-name')
        self.wait_until(dialog.save_button.isEnabled)
        path = Path(self.temporary.name) / 'same-name.png'
        gate = Event()

        def delayed(*args, **kwargs):
            gate.wait(timeout=3)
            return write_save_request(*args, **kwargs)

        with patch('core.save_service.write_save_request', side_effect=delayed):
            try:
                dialog.save_button.click()
                path.write_bytes(b'other save')
            finally:
                gate.set()
            self.wait_until(dialog.save_button.isEnabled)
        self.assertEqual(path.read_bytes(), b'other save')
        self.assertIn('同名文件', dialog.status.text())

    def reopen_with_pin_archive(self, settings):
        previous = self.controller
        previous.shutdown()
        self.app.aboutToQuit.disconnect(previous.shutdown)
        previous.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.controller = Controller(self.app, settings, archive_root=Path(self.temporary.name))

    def test_display_change_auto_visibility_and_manual_recovery_are_independent(self):
        source = QImage(50, 30, QImage.Format.Format_RGB32)
        source.fill(QColor('blue'))
        pin = self.controller.pin_image(source)
        with patch.object(pin, 'ensure_displayed') as ensure:
            self.controller.apply_settings(replace(self.controller.settings, pin_ensure_displayed=False))
            self.controller.display_changed()
            ensure.assert_not_called()
            self.controller.ensure_pins_displayed()
            ensure.assert_called_once()
            self.controller.apply_settings(replace(self.controller.settings, pin_ensure_displayed=True))
            self.controller.display_changed()
            self.assertEqual(ensure.call_count, 2)
            pin.hide()
            self.controller.display_changed()
            self.assertEqual(ensure.call_count, 2)

    def test_drag_shake_toggles_other_pins_and_manual_show_respects_save_owner(self):
        source = QImage(100, 70, QImage.Format.Format_RGB32)
        source.fill(QColor('blue'))
        active = self.controller.pin_image(source)
        other = self.controller.pin_image(source)
        base = QPointF(active.pos()) + QPointF(30, 30)
        left = Qt.MouseButton.LeftButton

        def shake(start):
            positions = (0, 40, 0, 40, 0, 40)
            ticks = iter((start+i*80)*1_000_000 for i in range(len(positions)))
            with patch('ui.pin.time.monotonic_ns', side_effect=lambda: next(ticks)):
                for i, dx in enumerate(positions):
                    event = QMouseEvent(QEvent.Type.MouseMove if i else QEvent.Type.MouseButtonPress,
                                        QPointF(30, 30), base + QPointF(dx, 0),
                                        Qt.MouseButton.NoButton if i else left, left,
                                        Qt.KeyboardModifier.NoModifier)
                    self.app.sendEvent(active, event)
            release = QMouseEvent(QEvent.Type.MouseButtonRelease, QPointF(30, 30), base,
                                  left, Qt.MouseButton.NoButton, Qt.KeyboardModifier.NoModifier)
            self.app.sendEvent(active, release)

        shake(0)
        self.assertTrue(active.isVisible())
        self.assertFalse(other.isVisible())
        shake(1500)
        self.assertTrue(other.isVisible())
        other.save_requested.emit(source)
        self.controller.toggle_pins_visibility()
        self.controller.toggle_pins_visibility()
        self.assertFalse(other.isVisible())
        self.controller._save_dialogs[-1].reject()
        self.assertTrue(other.isVisible())

    def test_new_pin_hidden_setting_and_archive_preserve_visibility_intent(self):
        self.controller._load_pin_archive(Path(self.temporary.name))
        source = QImage(60, 40, QImage.Format.Format_RGB32)
        source.fill(QColor('blue'))
        old = self.controller.pin_image(source)
        self.controller.toggle_pins_visibility()
        settings = replace(self.controller.settings, pin_keep_hidden_on_new=True)
        self.controller.apply_settings(settings)
        new = self.controller.pin_image(source)
        self.assertTrue(new.isVisible())
        self.assertFalse(old.isVisible())
        self.reopen_with_pin_archive(settings)
        self.assertEqual([pin.isVisible() for pin in self.controller.pins], [False, True])
        self.controller.apply_settings(replace(settings, pin_keep_hidden_on_new=False))
        self.controller.pin_image(source)
        self.assertTrue(all(pin.isVisible() for pin in self.controller.pins))

    def test_pin_archive_restores_active_and_orders_closed_by_creation_after_restart(self):
        folder = Path(self.temporary.name)
        self.controller._load_pin_archive(folder)

        def make(color):
            image = QImage(60, 40, QImage.Format.Format_ARGB32)
            image.fill(QColor(color))
            image.setDevicePixelRatio(1.5)
            return self.controller.pin_image(image)

        old = make('#cf3b3b')
        new = make('#399b65')
        active = make('#2966c5')
        removed = make('#e2b100')
        new.request_close()
        old.request_close()
        removed.destroy_pin()
        active.set_zoom(1.4)
        active.move(123, 152)
        active.set_opacity(.74)
        active.set_locked(True)
        expected = active.snapshot()
        settings = replace(self.controller.settings, pin_restore_order=1)
        self.reopen_with_pin_archive(settings)
        self.assertEqual(len(self.controller.pins), 1)
        restored = self.controller.pins[0]
        self.assertEqual(restored.image.pixelColor(5, 5), QColor('#2966c5'))
        self.assertEqual(restored.image.devicePixelRatio(), 1.5)
        self.assertEqual(restored.pos(), expected.pos)
        self.assertAlmostEqual(restored.zoom, expected.zoom)
        self.assertAlmostEqual(restored.opacity, .74)
        self.assertTrue(restored.locked)
        self.assertEqual(len(self.controller.closed_pins), 2)
        self.assertEqual(self.controller.restore_last_closed_pin().image.pixelColor(5, 5), QColor('#399b65'))
        self.controller.apply_settings(replace(settings, pin_restore_order=0))
        self.assertEqual(self.controller.restore_last_closed_pin().image.pixelColor(5, 5), QColor('#cf3b3b'))
        self.assertFalse(self.controller.closed_pins)

    def test_pin_archive_zero_history_leaves_active_records_and_disabled_startup_skips_them(self):
        folder = Path(self.temporary.name)
        self.controller._load_pin_archive(folder)
        image = QImage(60, 40, QImage.Format.Format_RGB32)
        image.fill(QColor('green'))
        self.controller.pin_image(image).request_close()
        self.controller.pin_image(image)
        self.assertEqual(len(self.controller.closed_pins), 1)
        settings = replace(self.controller.settings, pin_history_limit=0, pin_restore_on_startup=False)
        self.controller.apply_settings(settings)
        self.controller.pin_image(image).request_close()
        self.assertEqual(len(self.controller.pins), 1)
        self.assertFalse(self.controller.closed_pins)
        self.reopen_with_pin_archive(settings)
        self.assertEqual(self.controller.pins, [])
        self.assertFalse(self.controller.closed_pins)
        self.assertEqual(len(self.controller._pin_archive.store.list_records()), 1)
        self.reopen_with_pin_archive(replace(settings, pin_restore_on_startup=True))
        self.assertEqual(len(self.controller.pins), 1)
        self.assertFalse(self.controller.closed_pins)

    def test_screenshot_copy_file_publishes_image_and_file_after_encoding(self):
        self.controller.apply_settings(replace(self.controller.settings,clipboard_image_file_format=0))
        self.app.clipboard().setText('keep until file ready')
        session=self.capture()
        session.begin_drag((50,60))
        session.end_drag((150,100))
        session.commit('copy')
        self.assertEqual(self.app.clipboard().text(),'keep until file ready')
        self.wait_until(lambda:self.controller.saves.pending==0)
        mime=self.app.clipboard().mimeData()
        self.assertTrue(mime.hasImage())
        path=Path(mime.urls()[0].toLocalFile())
        self.assertTrue(path.is_relative_to(Path(self.temporary.name)/'clipboard'))
        self.assertEqual(QImage(str(path)).pixelColor(20,10),QColor('#2596be'))
        self.assertEqual(QImage.fromData(mime.data('image/png')).size(),QImage(str(path)).size())
        self.assertIn('已复制 101 × 41',self.controller.last_message)

    def test_existing_pin_menu_and_keyboard_copy_share_current_file_policy_and_image_choice(self):
        image=QImage(50,30,QImage.Format.Format_RGB32)
        image.fill(QColor('blue'))
        pin=self.controller.pin_image(image)
        displayed=image.copy()
        displayed.fill(QColor('red'))
        pin.set_display_image(displayed)
        self.controller.apply_settings(replace(self.controller.settings,clipboard_image_file_format=0))
        pin.build_context_menu().actions()[0].trigger()
        self.wait_until(lambda:self.controller.saves.pending==0)
        first=self.app.clipboard().mimeData()
        first_path=Path(first.urls()[0].toLocalFile())
        self.assertEqual(QImage(str(first_path)).pixelColor(20,10),QColor('red'))
        self.controller.apply_settings(replace(self.controller.settings,pin_export_original=True))
        self.app.sendEvent(pin,QKeyEvent(QEvent.Type.KeyPress,Qt.Key.Key_C,Qt.KeyboardModifier.ControlModifier))
        self.wait_until(lambda:self.controller.saves.pending==0)
        second_path=Path(self.app.clipboard().mimeData().urls()[0].toLocalFile())
        self.assertNotEqual(first_path,second_path)
        self.assertEqual(QImage(str(second_path)).pixelColor(20,10),QColor('blue'))
        self.assertTrue(first_path.is_file())

    def test_repeated_trigger_does_not_start_concurrent_capture(self):
        self.controller.start_capture()
        self.controller.start_capture()
        self.wait_until(lambda: self.controller.session is not None)
        self.assertEqual(self.controller.service.calls, ["auto"])

    def test_ocr_click_action_exports_once_saves_bit4_and_copies_text_only(self):
        from test_ocr_capture import ManualRunner
        from core.ocr import OcrLine,OcrResult
        self.controller.apply_settings(replace(self.controller.settings,save_auto_enabled=True,save_auto_types=4,
                                               capture_double_action=5,save_auto_template='ocr-auto.png'))
        self.app.clipboard().setText('keep before text copy')
        with patch('ui.ocr_window.AsyncOcrRunner',ManualRunner):
            session=self.capture()
            session.begin_drag((50,60))
            session.end_drag((150,100))
            session.configured_click((80,80),5)
            self.assertIsNone(self.controller.session)
            self.assertEqual(len(self.controller.ocr_windows),1)
            window=self.controller.ocr_windows[0]
            self.assertEqual(window.image.size().width(),101)
            self.assertEqual(self.app.clipboard().text(),'keep before text copy')
            self.wait_until(lambda:self.controller.saves.pending==0)
            outputs=list(Path(self.temporary.name).rglob('ocr-auto.png'))
            self.assertEqual(len(outputs),1)
            window._runner.completed.emit(window._request_id,OcrResult((OcrLine('text result',PixelRect(0,0,80,20)),)))
            self.assertEqual(self.app.clipboard().text(),'keep before text copy')
            window.copy_button.click()
            self.assertEqual(self.app.clipboard().text(),'text result')
            self.assertFalse(self.controller.ocr_windows)

    def test_ocr_preferences_merge_current_flags_and_sync_open_configuration(self):
        from test_ocr_capture import ManualRunner
        with patch('ui.ocr_window.AsyncOcrRunner',ManualRunner):
            self.controller.open_settings()
            config=self.controller.settings_dialog
            window=self.controller.show_ocr(QImage(100,50,QImage.Format.Format_RGB32))
            self.controller.apply_settings(replace(self.controller.settings,ocr_confirmation=5,local_model='newer-model'))
            window.space_check.setChecked(True)
            self.assertTrue(self.controller.settings.ocr_remove_spaces)
            self.assertTrue(config.extra_controls['ocr_remove_spaces'].isChecked())
            window.dont_ask.setChecked(True)
            window.close()
            self.assertEqual(self.controller.settings.ocr_confirmation,4)
            self.assertEqual(config.candidate().ocr_confirmation,4)
            self.assertEqual(self.controller.settings.local_model,'newer-model')
            self.assertTrue(Settings.load().ocr_remove_spaces)
            self.assertEqual(Settings.load().ocr_confirmation,4)

    def test_desktop_ocr_uses_selection_ocr_action_without_switching_display_mode(self):
        self.controller.apply_settings(replace(self.controller.settings,desktop_toolbar_mode=0))
        self.controller.desktop_action('ocr')
        self.wait_until(lambda:self.controller.session is not None)
        self.assertEqual(self.controller.session.auto_commit_action,'ocr')
        self.assertEqual(self.controller.settings.desktop_toolbar_mode,0)
        self.controller.session.cancel()

    def test_new_hidden_ocr_cancels_older_request_and_shutdown_never_copies(self):
        from test_ocr_capture import ManualRunner
        from core.ocr import OcrLine,OcrResult
        self.controller.apply_settings(replace(self.controller.settings,ocr_confirmation=0))
        self.app.clipboard().setText('unchanged')
        with patch('ui.ocr_window.AsyncOcrRunner',ManualRunner):
            image=QImage(100,50,QImage.Format.Format_RGB32)
            first=self.controller.show_ocr(image)
            old_request=first._request_id
            second=self.controller.show_ocr(image)
            self.assertTrue(first._closing)
            first._runner.completed.emit(old_request,OcrResult((OcrLine('old',PixelRect(0,0,30,20)),)))
            self.assertEqual(self.app.clipboard().text(),'unchanged')
            self.controller.shutdown()
            second._runner.completed.emit(1,OcrResult((OcrLine('late',PixelRect(0,0,30,20)),)))
            self.assertEqual(self.app.clipboard().text(),'unchanged')
            self.assertFalse(self.controller.ocr_windows)

    def test_newer_image_or_direct_text_intent_wins_before_encoding_completes(self):
        from test_ocr_capture import ManualRunner
        from core.ocr import OcrLine,OcrResult
        self.controller.apply_settings(replace(self.controller.settings,ocr_confirmation=0,clipboard_image_file_format=0))
        self.app.clipboard().setText('unchanged')
        image=QImage(100,50,QImage.Format.Format_RGB32)
        outcome=OcrResult((OcrLine('latest text',PixelRect(0,0,80,20)),))
        with patch('ui.ocr_window.AsyncOcrRunner',ManualRunner),patch.object(self.controller.saves,'submit'):
            text=self.controller.show_ocr(image)
            self.controller.copy_pin_image(image)
            self.assertIsNotNone(self.controller.clipboard_images.pending)
            text._runner.completed.emit(text._request_id,outcome)
            self.assertEqual(self.app.clipboard().text(),'unchanged')
            self.assertIsNotNone(self.controller.clipboard_images.pending)
            newer=self.controller.show_ocr(image)
            self.assertIsNone(self.controller.clipboard_images.pending)
            newer._runner.completed.emit(newer._request_id,outcome)
            self.assertEqual(self.app.clipboard().text(),'latest text')

    def test_shutdown_cancels_active_overlay_and_is_safe_to_repeat(self):
        session = self.capture()
        self.controller.shutdown()
        self.controller.shutdown()
        self.assertFalse(session.active)
        self.assertIsNone(self.controller.session)
        self.assertTrue(self.controller.service.stopped)
        self.assertTrue(self.controller.hotkeys.stopped)


if __name__ == "__main__":
    unittest.main()
