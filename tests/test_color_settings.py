"""Color settings, preview transactions and injected-pixel picker lifecycle."""
import os,tempfile,unittest
from pathlib import Path
from dataclasses import replace
from unittest.mock import patch
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from PySide6.QtCore import QEvent,QPoint,QPointF,QSettings,Qt
from PySide6.QtGui import QColor,QKeyEvent,QImage,QPixmap
from PySide6.QtWidgets import QApplication,QDialog,QColorDialog
from core.color_picker_state import ColorPickerState,load_color_format,save_color_format,configure_qt_color_storage
from ui.color_mode_selector import ColorSelectButton
from ui.color_picker import ModernColorDialog,sample_screen_color
from ui.settings_panel import SettingsDialog
from utils.settings import Settings,data_directory


class ColorSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(dir=data_directory().parent/'work',prefix='color-tests-')
        self.env=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name});self.env.start()
        self.widgets=[]

    def tearDown(self):
        for widget in self.widgets:widget.close()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete);self.app.processEvents()
        self.env.stop();self.temp.cleanup()

    def picker(self,color='#803388ff',sampler=None):
        dialog=ModernColorDialog(QColor(color),sampler=sampler);self.widgets.append(dialog);return dialog

    def test_state_preserves_alpha_and_achromatic_hue_and_rejects_partial_hex(self):
        state=ColorPickerState('#803388ff')
        self.assertEqual(state.opacity,50)
        hue=state.hue;state.set_color(QColor('#666666'))
        self.assertEqual(state.hue,hue)
        self.assertEqual(state.color().alpha(),128)
        self.assertFalse(state.set_hex('#fff'));self.assertTrue(state.set_hex('#112233'))
        self.assertEqual(state.color().name(),'#112233');self.assertEqual(state.opacity,50)
        state.set_channels(1,(20,30,40));self.assertEqual(state.channels(1),(20,30,40))

    def test_settings_custom_radio_retains_saved_color_and_restore_is_transactional(self):
        dialog=SettingsDialog(Settings(desktop_toolbar_mode=0));self.widgets.append(dialog)
        selector=dialog.border_color;button=selector.color_button
        self.assertFalse(button.isEnabled());self.assertEqual(selector.value(),'auto')
        selector.custom.click();self.assertTrue(button.isEnabled())
        button.setValue('#40112233');selector.theme.click()
        self.assertEqual(button.value(),'#40112233');self.assertFalse(button.isEnabled())
        candidate=dialog.candidate();candidate.save();loaded=Settings.load()
        self.assertEqual((loaded.capture_border_color_mode,loaded.capture_border_color),('auto','#40112233'))
        self.assertEqual(loaded.desktop_toolbar_mode,0)
        events=[];dialog.settings_changed.connect(events.append)
        dialog.load_settings(Settings(desktop_toolbar_mode=0))
        self.assertEqual(events,[]);self.assertEqual(button.value(),'#ff3388ff')
        self.assertEqual(selector.value(),'auto')
        for key,value in (('capture_border_color_mode','red'),('capture_border_color','#123'),
                          ('capture_border_color','#gg112233'),('color_dialog_style',2),('color_dialog_style',True)):
            with self.assertRaises(ValueError):replace(Settings(),**{key:value}).validate()

    def test_modal_live_preview_cancel_restores_exact_initial_rgba_and_accept_keeps_new(self):
        button=ColorSelectButton('#7f112233');self.widgets.append(button)
        events=[];button.valueChanged.connect(events.append)
        class FakeDialog:
            DialogCode=QDialog.DialogCode
            def __init__(self,accepted):
                class Preview:
                    def connect(_,callback):self.callback=callback
                self.currentColorChanged=Preview();self.accepted=accepted
            def exec(self):
                self.callback(QColor('#22334455'))
                return self.DialogCode.Accepted if self.accepted else self.DialogCode.Rejected
            def selectedColor(self):return QColor('#22334455')
            def deleteLater(self):pass
        for accepted in (False,True):
            with patch('ui.color_mode_selector.ModernColorDialog',return_value=FakeDialog(accepted)):
                button.choose()
            self.assertEqual(button.value(),'#22334455' if accepted else '#7f112233')
        self.assertEqual(events,['#22334455','#7f112233','#22334455'])

    def test_format_switch_does_not_change_color_and_only_persists_to_d(self):
        dialog=self.picker();before=dialog.currentColor()
        self.assertFalse((Path(self.temp.name)/'color_picker.json').exists())
        for index in (1,2,0):
            dialog.format.setCurrentIndex(index)
            self.assertEqual(dialog.currentColor(),before)
            self.assertEqual(load_color_format(),index)
        self.assertEqual([spin.maximum() for spin in dialog.channels],[255]*3)
        dialog.format.setCurrentIndex(2)
        self.assertEqual([spin.maximum() for spin in dialog.channels],[360,100,100])
        with self.assertRaises(ValueError):save_color_format(True)
        configure_qt_color_storage();settings=QSettings(QSettings.Format.IniFormat,QSettings.Scope.UserScope,'PixelPinColorTest','Picker')
        self.assertEqual(settings.format(),QSettings.Format.IniFormat)
        self.assertTrue(Path(settings.fileName()).is_relative_to(Path(self.temp.name)))
        self.assertEqual(Path(settings.fileName()).drive.upper(),'D:')

    def test_classic_uses_qt_alpha_dialog_and_same_cancel_transaction_without_showing(self):
        button=ColorSelectButton('#7f112233');self.widgets.append(button);button.dialog_style=lambda:0
        seen=[]
        def execute(dialog):
            seen.append(dialog.options())
            dialog.currentColorChanged.emit(QColor('#22445566'))
            self.assertEqual(button.value(),'#22445566')
            return QDialog.DialogCode.Rejected
        with patch.object(QColorDialog,'exec',execute):button.choose()
        self.assertEqual(button.value(),'#7f112233')
        self.assertTrue(seen[0]&QColorDialog.ColorDialogOption.ShowAlphaChannel)
        self.assertTrue(seen[0]&QColorDialog.ColorDialogOption.DontUseNativeDialog)

    def test_sv_boundaries_use_inner_eight_pixel_margin_and_no_alpha_loss(self):
        dialog=self.picker();dialog.plane.resize(216,116)
        dialog.plane.choose(QPointF(8,8))
        self.assertEqual((dialog.state.saturation,dialog.state.value),(0,1))
        dialog.plane.choose(QPointF(208,108))
        self.assertEqual((dialog.state.saturation,dialog.state.value),(1,0))
        dialog.plane.choose(QPointF(-500,500))
        self.assertEqual((dialog.state.saturation,dialog.state.value),(0,0))
        self.assertEqual(dialog.state.opacity,50)

    def test_compact_no_buttons_fields_have_room_for_numeric_text(self):
        dialog=self.picker();dialog.setAttribute(Qt.WidgetAttribute.WA_DontShowOnScreen)
        dialog.show();self.app.processEvents()
        for index in (0,1,2):
            dialog.format.setCurrentIndex(index);self.app.processEvents()
            self.assertGreaterEqual(dialog.opacity.lineEdit().width(),32)
            for spin in dialog.channels:
                if not spin.isHidden():self.assertGreaterEqual(spin.lineEdit().width(),25)

    def test_injected_eyedropper_cancel_only_undoes_pick_then_enter_accepts_and_releases(self):
        dialog=self.picker(sampler=lambda point:QColor('#ffabcdef'))
        initial=dialog.currentColor()
        with patch.object(dialog,'grabMouse') as mouse,patch.object(dialog,'grabKeyboard') as keyboard, \
             patch.object(dialog,'releaseMouse') as release_mouse,patch.object(dialog,'releaseKeyboard') as release_keyboard:
            dialog.start_pick();self.assertTrue(dialog._picking)
            self.assertEqual(dialog.currentColor().name(),'#abcdef')
            cancel=QKeyEvent(QEvent.Type.KeyPress,Qt.Key.Key_Escape,Qt.KeyboardModifier.NoModifier)
            self.assertTrue(dialog.eventFilter(dialog,cancel))
            self.assertEqual(dialog.currentColor(),initial)
            self.assertFalse(dialog._picking);self.assertFalse(dialog._timer.isActive())
            self.assertEqual(dialog.result(),QDialog.DialogCode.Rejected)
            dialog.start_pick()
            enter=QKeyEvent(QEvent.Type.KeyPress,Qt.Key.Key_Return,Qt.KeyboardModifier.NoModifier)
            dialog.eventFilter(dialog,enter)
            self.assertEqual(dialog.result(),QDialog.DialogCode.Accepted)
            self.assertFalse(dialog._picking);self.assertFalse(dialog.pick_button.isChecked())
            self.assertFalse(dialog._timer.isActive())
            self.assertEqual((mouse.call_count,keyboard.call_count,release_mouse.call_count,release_keyboard.call_count),(2,2,2,2))

    def test_sampler_uses_screen_local_coordinates_and_returned_dpr_image_without_desktop_capture(self):
        from PySide6.QtCore import QRect
        class Screen:
            def geometry(self):return QRect(-200,100,200,200)
            def grabWindow(self,*args):
                self.args=args;image=QImage(2,2,QImage.Format.Format_RGB32)
                image.fill(QColor('#abcdef'));pixmap=QPixmap.fromImage(image);pixmap.setDevicePixelRatio(2);return pixmap
        screen=Screen()
        with patch('ui.color_picker.QApplication.screenAt',return_value=screen):
            self.assertEqual(sample_screen_color(QPoint(-180,120)),QColor('#abcdef'))
        self.assertEqual(screen.args,(0,20,20,1,1))
        with patch('ui.color_picker.QApplication.screenAt',return_value=None):
            self.assertFalse(sample_screen_color(QPoint(50000,50000)).isValid())

    def test_sampling_error_releases_owned_grabs_and_restores_color(self):
        def unavailable(point):raise OSError('synthetic sampler unavailable')
        dialog=self.picker(sampler=unavailable);before=dialog.currentColor()
        with patch.object(dialog,'grabMouse'),patch.object(dialog,'grabKeyboard'), \
             patch.object(dialog,'releaseMouse') as mouse,patch.object(dialog,'releaseKeyboard') as keyboard:
            dialog.start_pick()
            self.assertEqual(dialog.currentColor(),before)
            self.assertFalse(dialog._picking);self.assertFalse(dialog._timer.isActive())
            self.assertFalse(dialog.pick_button.isChecked());mouse.assert_called_once();keyboard.assert_called_once()
