"""Direct RGBA mask setting, per-field restore and unchanged authored pixels."""
import os,tempfile,unittest
from dataclasses import replace
from pathlib import Path
from unittest.mock import patch
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from PySide6.QtCore import QEvent,QRectF
from PySide6.QtGui import QColor,QImage
from PySide6.QtWidgets import QApplication,QDialog
from core.capture import ScreenFrame,compose_selection
from core.geometry import PixelRect,ScreenMapping
from core.settings_transfer import export_settings,import_settings
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from utils.settings import Settings,data_directory


class CaptureMaskColorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([]);cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(dir=data_directory().parent/'work',prefix='mask-color-')
        self.env=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name});self.env.start()
        self.widgets=[];self.sessions=[]

    def tearDown(self):
        for widget in self.widgets:widget.close()
        for session in self.sessions:
            if session.active:session.cancel()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete);self.app.processEvents()
        self.env.stop();self.temp.cleanup()

    def session(self,color,frames=None):
        if frames is None:
            rect=self.app.primaryScreen().geometry()
            image=QImage(rect.size(),QImage.Format.Format_RGB32);image.fill(QColor(200,120,80))
            frames=[ScreenFrame(ScreenMapping('authored',PixelRect(0,0,image.width(),image.height()),
                PixelRect(rect.x(),rect.y(),image.width(),image.height()),1),image,'authored')]
        settings=Settings(desktop_toolbar_mode=0,capture_mask_color=color,
            capture_show_info=False,capture_show_magnifier=False,capture_anchor_display=0)
        with patch('ui.overlay.cursor_position',return_value=(100,100)), \
             patch('ui.overlay.qt_screen_for_mapping',return_value=self.app.primaryScreen()):
            session=CaptureSession(self.app,frames,10_000_000,preferences=settings)
        self.sessions.append(session);return session

    def test_direct_color_restore_changes_only_mask_and_settings_transfer_preserves_icon_mode(self):
        original=Settings(desktop_toolbar_mode=0,capture_border_width=12,capture_border_color='#aa112233')
        dialog=SettingsDialog(original);self.widgets.append(dialog);control=dialog.mask_color
        self.assertEqual(control.value(),'#78000000');self.assertFalse(control.restore_button.isEnabled())
        control.color_button.setValue('#aabbccdd');self.assertTrue(control.restore_button.isEnabled())
        candidate=dialog.candidate();candidate.save();self.assertEqual(Settings.load().capture_mask_color,'#aabbccdd')
        target=Path(self.temp.name)/'profile.json';export_settings(candidate,target)
        imported=import_settings(target,original)
        self.assertEqual(imported.capture_mask_color,'#aabbccdd');self.assertEqual(imported.desktop_toolbar_mode,0)
        events=[];dialog.settings_changed.connect(events.append)
        control.restore_button.click();self.assertEqual(len(events),1)
        restored=dialog.candidate();self.assertEqual(restored.capture_mask_color,'#78000000')
        self.assertEqual(restored.capture_border_color,original.capture_border_color)
        self.assertEqual(restored.capture_border_width,12);self.assertEqual(restored.desktop_toolbar_mode,0)
        self.assertFalse(control.restore_button.isEnabled())
        for value in ('#fff','#123456','#zz112233','transparent',123):
            with self.assertRaises(ValueError):replace(Settings(),capture_mask_color=value).validate()

    def test_modal_preview_cancel_restores_rgba_and_restore_button_state_without_duplicate_notifications(self):
        dialog=SettingsDialog(Settings(desktop_toolbar_mode=0));self.widgets.append(dialog)
        control=dialog.mask_color;events=[];dialog.settings_changed.connect(lambda settings:events.append(settings.capture_mask_color))
        class FakeDialog:
            DialogCode=QDialog.DialogCode
            def __init__(self):
                class Preview:
                    def connect(_,callback):self.callback=callback
                self.currentColorChanged=Preview()
            def exec(self):
                self.callback(QColor('#cc0044ff'))
                self.assert_preview()
                return self.DialogCode.Rejected
            def assert_preview(self):
                assert control.restore_button.isEnabled()
            def deleteLater(self):pass
        with patch('ui.color_mode_selector.ModernColorDialog',return_value=FakeDialog()):control.color_button.choose()
        self.assertEqual(control.value(),'#78000000');self.assertFalse(control.restore_button.isEnabled())
        self.assertEqual(events,['#cc0044ff','#78000000'])
        control.setValue('#ff123456');events.clear()
        dialog.load_settings(Settings(desktop_toolbar_mode=0))
        self.assertEqual(events,[]);self.assertFalse(control.restore_button.isEnabled())

    def test_rgba_source_over_default_transparent_and_opaque_never_change_raw_capture(self):
        source=QColor(200,120,80)
        for value in ('#78000000','#00abcdef','#ff224466','#803388ff'):
            session=self.session(value);frame=session.frames[0];window=session.windows[0]
            mask=QColor(value);alpha=mask.alpha()
            # RGB32 raster composition rounds the premultiplied source and
            # destination contributions separately to eight-bit channels.
            expected=[(background*(255-alpha)+127)//255+(foreground*alpha+127)//255
                for background,foreground in zip((200,120,80),(mask.red(),mask.green(),mask.blue()))]
            painted=window._dimmed_pixmap.toImage().pixelColor(10,10)
            self.assertEqual(painted.getRgb(),(*expected,255))
            self.assertEqual(window._bright_pixmap.toImage().pixelColor(10,10),source)
            session.selection=PixelRect(50,60,100,80)
            rendered=window.grab().toImage()
            self.assertEqual(rendered.pixelColor(10,10),painted)
            self.assertEqual(rendered.pixelColor(80,90),source)
            output=compose_selection(session.frames,session.selection)
            self.assertEqual(output,frame.image.copy(50,60,100,80).convertToFormat(output.format()))

    def test_each_mixed_dpi_frame_uses_same_rgba_while_selection_spans_negative_origin(self):
        frames=[]
        for name,physical,logical,dpr,color in (
            ('left',PixelRect(-200,0,200,200),PixelRect(-200,0,200,200),1,'#cc8844'),
            ('right',PixelRect(0,0,400,400),PixelRect(0,0,200,200),2,'#4488cc')):
            image=QImage(physical.width,physical.height,QImage.Format.Format_RGB32);image.fill(QColor(color))
            frames.append(ScreenFrame(ScreenMapping(name,physical,logical,dpr),image,'authored'))
        session=self.session('#ff123456',frames);session.selection=PixelRect(-100,50,250,100)
        for window in session.windows:
            self.assertEqual(window._dimmed_pixmap.toImage().pixelColor(10,10),QColor('#123456'))
            window.resize(window.frame.mapping.logical.width,window.frame.mapping.logical.height)
            self.assertFalse(window.grab().isNull())
        output=compose_selection(frames,session.selection)
        self.assertEqual(output.size().toTuple(),(250,100))
        self.assertEqual(output.pixelColor(0,0),QColor('#cc8844'));self.assertEqual(output.pixelColor(100,0),QColor('#4488cc'))
        self.assertEqual(output.pixelColor(249,99),QColor('#4488cc'))
