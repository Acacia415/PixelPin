"""Preference changes must affect output and survive safe profile transfer."""
import os
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from dataclasses import asdict,replace
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock,patch
from PySide6.QtCore import QEvent,QPoint,QPointF,Qt
from PySide6.QtGui import QColor,QImage,QMouseEvent,QWheelEvent
from PySide6.QtWidgets import QApplication,QMessageBox
from core.capture import ScreenFrame
from core.geometry import PixelRect,ScreenMapping
from core.image_export import export_image
from core.settings_transfer import export_settings,import_settings,MAX_PROFILE_BYTES
from main import Controller
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


class SettingsMigrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1]/'work',prefix='settings-migration-')
        self.root=Path(self.temp.name)
        self.environment=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name})
        self.environment.start()
        self.widgets=[]
        self.sessions=[]
        self.image=QImage(160,120,QImage.Format.Format_ARGB32)
        self.image.fill(QColor('#318fd2'))

    def tearDown(self):
        for session in self.sessions:
            session.detector=None
            session.dispose()
        for widget in self.widgets:
            widget.close()
            widget.deleteLater()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.environment.stop()
        self.temp.cleanup()

    def pin(self,**values):
        pin=PinWindow(self.image.copy(),preferences=Settings(**values))
        self.widgets.append(pin)
        return pin

    def wheel(self,pin,modifier=Qt.KeyboardModifier.NoModifier):
        point=QPointF(40,40)
        event=QWheelEvent(point,QPointF(pin.mapToGlobal(point.toPoint())),QPoint(),QPoint(0,120),
                          Qt.MouseButton.NoButton,modifier,Qt.ScrollPhase.NoScrollPhase,False)
        self.app.sendEvent(pin,event)

    def profile(self,values,version=1):
        path=self.root/'profile.json'
        path.write_text(json.dumps({'schema':'pixelpin-settings','version':version,'settings':values}),encoding='utf-8')
        return path

    def test_profile_roundtrip_preserves_mode_and_omitted_keys(self):
        source=Settings(desktop_toolbar_mode=1,pin_wheel_step=23,ai_api_key='private-ai-sentinel',
                        youdao_app_secret='private-youdao-sentinel')
        path=self.root/'export.json'
        export_settings(source,path)
        content=path.read_text('utf-8')
        self.assertNotIn('private-ai-sentinel',content)
        self.assertNotIn('private-youdao-sentinel',content)
        current=Settings(desktop_toolbar_mode=0,ai_api_key='retain-local-key')
        imported=import_settings(path,current)
        self.assertEqual(imported.desktop_toolbar_mode,0)
        self.assertEqual(imported.ai_api_key,current.ai_api_key)
        self.assertEqual(imported.pin_wheel_step,23)

    def test_profile_rejects_invalid_values_without_touching_saved_preferences(self):
        current=Settings(desktop_toolbar_mode=0)
        current.save()
        before=(self.root/'settings.json').read_bytes()
        cases=({'pin_wheel_step':0},{'pin_default_opacity':True},{'capture_show_info':'yes'},
               {'capture_directory':'C:\\captures'},{'unknown':1},{'capture_wheel_functions':4},
               {'desktop_toolbar_mode':99})
        for values in cases:
            with self.subTest(values=values),self.assertRaises(ValueError):
                import_settings(self.profile(values),current)
        self.assertEqual((self.root/'settings.json').read_bytes(),before)

    def test_profile_rejects_wrong_version_large_file_and_c_drive(self):
        for version in (2,True):
            with self.assertRaises(ValueError):
                import_settings(self.profile({},version),Settings())
        path=self.root/'large.json'
        path.write_bytes(b' '*(MAX_PROFILE_BYTES+1))
        with self.assertRaises(ValueError):
            import_settings(path,Settings())
        with self.assertRaises(ValueError):
            export_settings(Settings(),'C:\\unwritten-profile.json')

    def test_dialog_import_updates_controls_once_keeps_ball_and_saves_on_close(self):
        dialog=SettingsDialog(Settings(desktop_toolbar_mode=0))
        self.widgets.append(dialog)
        seen=[]
        dialog.settings_changed.connect(seen.append)
        path=self.profile({'pin_wheel_step':27,'capture_wheel_functions':0,'desktop_toolbar_mode':1})
        with patch('ui.settings_panel.QFileDialog.getOpenFileName',return_value=(str(path),'JSON')):
            dialog.import_profile()
        self.assertEqual(len(seen),1)
        self.assertEqual(dialog.candidate().desktop_toolbar_mode,0)
        self.assertEqual(dialog.extra_controls['pin_wheel_step'].value(),27)
        self.assertEqual(dialog.extra_controls['capture_wheel_functions'].value(),0)
        dialog.accept()
        self.assertEqual(Settings.load().pin_wheel_step,27)
        self.assertEqual(Settings.load().desktop_toolbar_mode,0)

    def test_dialog_bad_import_has_no_partial_application(self):
        dialog=SettingsDialog(Settings(desktop_toolbar_mode=0))
        self.widgets.append(dialog)
        before=dialog.candidate()
        seen=[]
        dialog.settings_changed.connect(seen.append)
        with patch('ui.settings_panel.QFileDialog.getOpenFileName',return_value=(str(self.profile({'save_quality':101})),'JSON')):
            dialog.import_profile()
        self.assertEqual(dialog.candidate(),before)
        self.assertEqual(seen,[])
        self.assertIn('导入失败',dialog.status.text())

    def test_new_controls_restore_defaults_without_intermediate_settings(self):
        dialog=SettingsDialog(Settings(pin_default_opacity=30,capture_show_info=False,capture_wheel_functions=0))
        self.widgets.append(dialog)
        seen=[]
        dialog.settings_changed.connect(seen.append)
        with patch('ui.settings_panel.QMessageBox.question',return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertEqual(len(seen),1)
        self.assertEqual(dialog.candidate().pin_default_opacity,100)
        self.assertTrue(dialog.candidate().capture_show_info)
        self.assertEqual(dialog.candidate().capture_wheel_functions,3)

    def test_transfer_buttons_share_row_and_nondefault_labels_can_be_bold(self):
        dialog=SettingsDialog(Settings(settings_nondefault_plain=False,pin_default_opacity=30,
                                       magnifier_color_format='BGR'))
        self.widgets.append(dialog)
        self.assertTrue(dialog.extra_controls['pin_default_opacity']._settings_label.font().bold())
        self.assertTrue(dialog.color_format._settings_label.font().bold())
        self.assertFalse(dialog.extra_controls['pin_wheel_step']._settings_label.font().bold())
        dialog.extra_controls['settings_nondefault_plain'].setChecked(True)
        self.assertFalse(dialog.color_format._settings_label.font().bold())
        transfer_row = next(
            i for i in range(dialog.navigation.count()) if dialog.navigation.item(i).text() == '导出/导入'
        )
        dialog.navigation.setCurrentRow(transfer_row)
        dialog.show();self.app.processEvents()
        left=dialog.export_button.mapTo(dialog,QPoint())
        right=dialog.import_button.mapTo(dialog,QPoint())
        self.assertEqual(left.y(),right.y())
        self.assertLess(left.x(),right.x())

    def test_pin_default_opacity_and_three_wheel_steps_are_effective(self):
        pin=self.pin(pin_default_opacity=80,pin_wheel_step=17,pin_wheel_fine_step=3,pin_wheel_opacity_step=7)
        self.assertAlmostEqual(pin.opacity,.8)
        pin.set_zoom(1.)
        self.wheel(pin)
        self.assertAlmostEqual(pin.zoom,1.17)
        self.wheel(pin,Qt.KeyboardModifier.AltModifier)
        self.assertAlmostEqual(pin.zoom,1.2)
        self.wheel(pin,Qt.KeyboardModifier.ControlModifier)
        self.assertAlmostEqual(pin.opacity,.87)

    def test_pin_preferences_update_without_resetting_position_zoom_or_opacity(self):
        pin=self.pin()
        pin.move(130,140)
        pin.set_zoom(.8)
        pin.set_opacity(.7)
        before=(pin.pos(),pin.zoom,pin.opacity)
        pin.set_preferences(Settings(pin_wheel_step=13,pin_default_opacity=30))
        self.assertEqual((pin.pos(),pin.zoom,pin.opacity),before)
        self.wheel(pin)
        self.assertAlmostEqual(pin.zoom,.93)

    def test_pin_through_limit_and_toolbar_setting(self):
        pin=self.pin(pin_through_opacity=30,pin_through_toolbar=False)
        pin.show()
        pin.set_click_through(True)
        self.assertAlmostEqual(pin.opacity,.3)
        self.assertTrue(pin.penetration_bar is None or not pin.penetration_bar.isVisible())
        pin.set_click_through(False)
        self.assertAlmostEqual(pin.opacity,1.)

    def test_disabled_resize_border_does_not_begin_resize(self):
        pin=self.pin(pin_border_resize=False)
        point=QPointF(pin.width()-pin.MARGIN,60)
        event=QMouseEvent(QEvent.Type.MouseButtonPress,point,QPointF(pin.mapToGlobal(point.toPoint())),
                          Qt.MouseButton.LeftButton,Qt.MouseButton.LeftButton,Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(pin,event)
        self.assertIsNone(pin._resize_handle)
        self.assertIsNotNone(pin.drag_offset)

    def test_shadow_can_be_disabled_and_original_export_preserves_source(self):
        pin=self.pin()
        shadow=pin._backdrop_pixmap().toImage()
        self.assertGreater(shadow.pixelColor(9,shadow.height()//2).alpha(),0)
        pin.set_preferences(Settings(pin_show_shadow=False,pin_export_original=True))
        clean=pin._backdrop_pixmap().toImage()
        self.assertEqual(clean.pixelColor(9,clean.height()//2).alpha(),0)
        changed=self.image.copy()
        changed.fill(QColor('red'))
        pin.set_display_image(changed)
        self.assertEqual(pin.export_image().pixelColor(20,20),self.image.pixelColor(20,20))
        pin.set_preferences(Settings(pin_export_original=False))
        self.assertEqual(pin.export_image().pixelColor(20,20),QColor('red'))

    def test_large_pin_auto_shrink_can_be_disabled(self):
        image=QImage(2200,1800,QImage.Format.Format_RGB32)
        image.fill(QColor('white'))
        small=PinWindow(image,preferences=Settings(pin_auto_shrink=True))
        full=PinWindow(image,preferences=Settings(pin_auto_shrink=False))
        self.widgets.extend((small,full))
        self.assertLess(small.zoom,1.)
        self.assertEqual(full.zoom,1.)

    def test_capture_information_magnifier_and_wheel_flags_are_effective(self):
        size=self.app.primaryScreen().geometry().size()
        rect=PixelRect(0,0,size.width(),size.height())
        image=QImage(size,QImage.Format.Format_RGB32)
        image.fill(QColor('white'))
        with patch('ui.overlay.cursor_position',return_value=(100,100)):
            session=CaptureSession(self.app,[ScreenFrame(ScreenMapping('test',rect,rect,1),image,'test')],
                100_000_000,preferences=Settings(capture_show_info=False,capture_show_magnifier=False,capture_wheel_functions=0))
        self.sessions.append(session)
        self.assertIsNone(session._clean_selection_image())
        session.detector=SimpleNamespace(step_hierarchy=Mock(return_value=object()))
        self.assertFalse(session.handle_wheel((100,100),120))
        session.detector.step_hierarchy.assert_not_called()
        session.preferences=replace(session.preferences,capture_wheel_functions=1)
        self.assertTrue(session.handle_wheel((100,100),120))
        session.selection=PixelRect(50,50,100,100)
        window=session.windows[0]
        self.assertTrue(window.information_geometry(session.selection).isEmpty())
        self.assertFalse(window.should_show_magnifier())
        self.assertFalse(session.handle_wheel((100,100),120))
        session.preferences=replace(session.preferences,capture_wheel_functions=2,capture_show_info=True)
        self.assertTrue(session.handle_wheel((100,100),120))
        self.assertEqual(session.selection.width,102)
        self.assertFalse(window.information_geometry(session.selection).isEmpty())

    def test_screenshot_pin_copy_option_does_not_overwrite_clipboard(self):
        self.app.clipboard().setText('keep clipboard')
        receiver=SimpleNamespace(session=None,desktop_tools=SimpleNamespace(set_capture_active=Mock()),
            settings=Settings(capture_pin_copy=False),_last_capture_mappings=[],_capture_variables={},pin_image=Mock(),app=self.app)
        Controller.selection_completed(receiver,self.image,PixelRect(0,0,160,120),'pin')
        self.assertEqual(self.app.clipboard().text(),'keep clipboard')
        receiver.pin_image.assert_called_once()

    def test_all_available_save_formats_match_extension_and_png_pixels(self):
        for format_name,magic in (('png',b'\x89PNG'),('jpg',b'\xff\xd8'),('webp',b'RIFF'),('bmp',b'BM')):
            target=export_image(self.image,self.root/format_name,format_name,85)
            self.assertEqual(target.suffix,'.'+format_name)
            self.assertTrue(target.read_bytes().startswith(magic))
            result=QImage(str(target))
            self.assertEqual(result.size(),self.image.size())
            if format_name=='png':
                self.assertEqual(result.pixelColor(20,20),self.image.pixelColor(20,20))
        with self.assertRaises(ValueError):
            export_image(self.image,'C:\\unwritten-image.png')

    def test_quality_affects_actual_jpeg_encoding(self):
        for x in range(160):
            for y in range(120):
                self.image.setPixelColor(x,y,QColor((x*11+y*7)%256,(y*23+x)%256,(x*y)%256))
        low=export_image(self.image,self.root/'low.jpg',quality=15)
        high=export_image(self.image,self.root/'high.jpg',quality=95)
        self.assertGreater(high.stat().st_size,low.stat().st_size)
        self.assertEqual(QImage(str(low)).size(),self.image.size())

    def test_avif_encoder_keeps_dimensions_and_alpha_without_temp_images(self):
        from PIL import Image
        image=QImage(17,13,QImage.Format.Format_ARGB32)
        image.fill(QColor(10,40,80,90))
        image.setPixelColor(0,0,QColor(0,0,0,0))
        image.setPixelColor(1,1,QColor(255,255,255,255))
        before=image.copy()
        target=export_image(image,self.root/'alpha.avif','avif',80)
        with Image.open(target) as result:
            self.assertEqual(result.format,'AVIF')
            self.assertEqual(result.size,(17,13))
            self.assertEqual(result.convert('RGBA').getextrema()[3],(0,255))
        self.assertEqual(image,before)
        self.assertEqual([p.name for p in self.root.iterdir()],['alpha.avif'])

