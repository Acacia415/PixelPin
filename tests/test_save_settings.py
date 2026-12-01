import os
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from dataclasses import replace
import json
from pathlib import Path
import tempfile
import time
import unittest
from unittest.mock import patch
from PySide6.QtCore import QEvent
from PySide6.QtGui import QImage,QColor
from PySide6.QtWidgets import QApplication
from PySide6.QtCore import QPoint,Qt,QSignalBlocker
from PySide6.QtTest import QTest
from core.save_service import AutoSaveLedger,ImageSaveService,write_save_request,file_clipboard_data
from core.geometry import PixelRect,ScreenMapping
from core.capture import ScreenFrame
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.settings_flags import SettingsFlagsCombo
from ui.suffix_line_edit import SuffixLineEdit,IMAGE_SUFFIXES,template_suffix,replace_template_suffix
from utils.settings import Settings


class SaveSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        base=Path(__file__).resolve().parents[1]/'work'
        self.temp=tempfile.TemporaryDirectory(dir=base,prefix='save-settings-')
        self.root=Path(self.temp.name)
        self.env=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':str(self.root)})
        self.env.start()
        self.settings=Settings(capture_directory=str(self.root/'shots'))
        self.image=QImage(80,60,QImage.Format.Format_ARGB32)
        self.image.fill(QColor('#287bc2'))
        self.widgets=[]
        self.services=[]
        self.sessions=[]

    def tearDown(self):
        for service in self.services:
            service.shutdown()
        for session in self.sessions:
            session.dispose()
        for widget in self.widgets:
            widget.close()
            widget.deleteLater()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def wait(self,predicate):
        deadline=time.monotonic()+5
        while not predicate() and time.monotonic()<deadline:
            self.app.processEvents()
            time.sleep(.002)
        self.assertTrue(predicate())

    def test_quick_conflict_numbering_and_overwrite_pixels(self):
        settings=replace(self.settings,save_quick_template='multi.part.png')
        results=[write_save_request(self.image,settings,'quick',self.root) for _ in range(3)]
        self.assertEqual([r.path.name for r in results],['multi.part.png','multi_1.png','multi_2.png'])
        self.image.fill(QColor('red'))
        result=write_save_request(self.image,replace(settings,save_quick_conflict=0),'quick',self.root)
        self.assertEqual(result.path,results[0].path)
        self.assertEqual(QImage(str(result.path)).pixelColor(20,20),QColor('red'))

    def test_encoder_failure_removes_only_reserved_new_output(self):
        settings=replace(self.settings,save_quick_template='same.png')
        first=write_save_request(self.image,settings,'quick',self.root)
        before=first.path.read_bytes()
        with patch('core.save_service.export_image',side_effect=OSError('encoding failure')):
            with self.assertRaises(OSError):
                write_save_request(self.image,settings,'quick',self.root)
        self.assertEqual(first.path.read_bytes(),before)
        self.assertFalse(first.path.with_name('same_1.png').exists())

    def test_tiff_and_tif_alias_preserve_rgba_pixels_and_dimensions(self):
        from core.image_export import export_image
        from PIL import Image
        self.image.setPixelColor(30,20,QColor(13,47,91,83))
        for suffix in ('tiff','tif'):
            path=export_image(self.image,self.root/f'alpha.{suffix}',quality=50)
            with Image.open(path) as decoded:
                self.assertEqual(decoded.format,'TIFF')
                self.assertEqual(decoded.size,(80,60))
                self.assertEqual(decoded.convert('RGBA').getpixel((30,20)),(13,47,91,83))

    def test_auto_cleanup_keeps_untracked_and_modified_files(self):
        folder=self.settings.capture_path()/'PixelPinAutoSave'
        folder.mkdir()
        old=folder/'old.png'
        modified=folder/'modified.png'
        untracked=folder/'user.png'
        for path in (old,modified,untracked):
            self.image.save(str(path))
            past=time.time()-10*86400
            os.utime(path,(past,past))
        ledger=AutoSaveLedger(self.root/'autosave-files.json')
        ledger.record(old)
        ledger.record(modified)
        stat=modified.stat()
        contents=bytearray(modified.read_bytes())
        contents[-1]^=1
        modified.write_bytes(contents)
        os.utime(modified,ns=(stat.st_atime_ns,stat.st_mtime_ns))
        ledger.save()
        result=write_save_request(self.image,replace(self.settings,save_auto_cleanup=True,save_auto_days=7),'auto',self.root)
        self.assertFalse(old.exists())
        self.assertTrue(modified.exists())
        self.assertTrue(untracked.exists())
        self.assertTrue(result.path.exists())
        current=AutoSaveLedger(ledger.path)
        self.assertTrue(current.owns(result.path))
        self.assertNotIn(str(modified),current.records)

    def test_auto_overwrite_of_untracked_file_does_not_grant_cleanup_ownership(self):
        settings=replace(self.settings,save_auto_template='existing.png',save_auto_conflict=0)
        folder=settings.capture_path()/'PixelPinAutoSave'
        folder.mkdir()
        target=folder/'existing.png'
        self.image.save(str(target))
        write_save_request(self.image,settings,'auto',self.root)
        ledger=AutoSaveLedger(self.root/'autosave-files.json')
        self.assertFalse(ledger.owns(target))
        self.assertEqual(ledger.records,{})

    def test_serial_queue_reserves_unique_names_and_snapshots_pixels(self):
        service=ImageSaveService()
        self.services.append(service)
        completed=[]
        errors=[]
        service.completed.connect(completed.append)
        service.failed.connect(errors.append)
        settings=replace(self.settings,save_quick_template='queue.png')
        for _ in range(6):
            service.submit(self.image,settings,'quick')
        self.image.fill(QColor('red'))
        self.wait(lambda:service.pending==0)
        self.assertEqual(errors,[])
        self.assertEqual(len({r.path for r in completed}),6)
        self.assertEqual([r.path.name for r in completed],['queue.png']+[f'queue_{i}.png' for i in range(1,6)])
        for result in completed:
            self.assertEqual(QImage(str(result.path)).pixelColor(20,20),QColor('#287bc2'))

    def test_paths_checked_before_any_output_directory_creation(self):
        bad=replace(self.settings,capture_directory='C:/pixelpin-must-not-create')
        with patch('pathlib.Path.mkdir') as mkdir:
            with self.assertRaises(ValueError):
                write_save_request(self.image,bad,'quick',self.root)
            mkdir.assert_not_called()
        self.assertFalse((self.root/'autosave-files.json').exists())
        unknown=replace(self.settings,save_quick_template='%unknown%.png')
        with self.assertRaises(ValueError):
            write_save_request(self.image,unknown,'quick',self.root)
        self.assertFalse((self.root/'shots').exists())

    def test_queue_reports_encoder_path_error_and_recovers_for_next_output(self):
        service=ImageSaveService()
        self.services.append(service)
        errors=[]
        completed=[]
        service.failed.connect(errors.append)
        service.completed.connect(completed.append)
        service.submit(self.image,replace(self.settings,save_quick_template='bad.unsupported'),'quick')
        service.submit(self.image,replace(self.settings,save_quick_template='valid.png'),'quick')
        self.wait(lambda:service.pending==0)
        self.assertEqual(len(errors),1)
        self.assertEqual(len(completed),1)
        self.assertTrue(completed[0].path.is_file())
        self.assertFalse((self.root/'shots'/'bad.unsupported').exists())

    def test_copy_file_and_copy_path_share_one_mime_payload(self):
        path=self.root/'copy.png'
        mime=file_clipboard_data(path,3)
        self.assertEqual(mime.text(),str(path))
        self.assertEqual(mime.urls()[0].toLocalFile(),str(path).replace('\\','/'))
        self.assertFalse(mime.hasImage())

    def test_settings_load_updates_dependencies_and_invalid_preview_is_not_applied(self):
        dialog=SettingsDialog(self.settings)
        self.widgets.append(dialog)
        updated=replace(self.settings,save_auto_enabled=True,save_auto_cleanup=True,save_auto_days=30,
                        save_quick_notification=False,save_manual_template='Shot_%width%.png')
        dialog.load_settings(updated)
        auto=dialog.save_sections[2]
        self.assertTrue(dialog.auto_save_group.isEnabled())
        self.assertTrue(auto.controls['save_auto_days'].isEnabled())
        self.assertEqual(auto.controls['save_auto_days'].value(),30)
        self.assertFalse(dialog.save_sections[1].controls['save_quick_notification_action'].isEnabled())
        self.assertTrue(dialog.apply_changes())
        manual=dialog.save_sections[0]
        self.assertEqual(manual.preview.text(),'Shot_0.png')
        manual.template.setText('%missing%.png')
        self.assertIn('未找到变量',manual.preview.text())
        self.assertFalse(dialog.apply_changes())
        self.assertEqual(dialog._applied.save_manual_template,'Shot_%width%.png')
        dialog.load_settings(self.settings)

    def test_configured_capture_click_no_action_save_and_close(self):
        screen=self.app.primaryScreen().geometry()
        rect=PixelRect(screen.x(),screen.y(),screen.width(),screen.height())
        frame=ScreenFrame(ScreenMapping('test',rect,rect,1),self.image,'synthetic')
        with patch('ui.overlay.cursor_position',return_value=(20,20)):
            session=CaptureSession(self.app,[frame],10000,preferences=self.settings)
            self.sessions.append(session)
            session.timer.stop()
            session.selection=PixelRect(10,10,40,30)
            completed=[]
            session.completed.connect(lambda *args:completed.append(args))
            session.configured_click((20,20),16)
            self.assertTrue(session.active)
            session.configured_click((20,20),7)
            self.assertFalse(session.active)
            self.assertEqual(completed[0][2],'quick_save')
            session2=CaptureSession(self.app,[frame],10000,preferences=self.settings)
            self.sessions.append(session2)
            session2.timer.stop()
            cancelled=[]
            session2.cancelled.connect(lambda:cancelled.append(True))
            session2.configured_click((20,20),9)
            self.assertEqual(cancelled,[True])

    def test_multi_select_popup_toggles_once_and_stays_open_until_escape(self):
        flags=SettingsFlagsCombo((('复制',1),('贴图',2),('翻译',8)),1)
        self.widgets.append(flags)
        flags.resize(220,36)
        flags.show()
        flags.combo.showPopup()
        self.app.processEvents()
        popup=flags.combo.view().window()
        self.assertTrue(popup.isVisible())
        with patch('ui.settings_flags.QCursor.pos',return_value=popup.geometry().center()):
            check=flags.checks[1][0]
            QTest.mouseClick(check,Qt.MouseButton.LeftButton,pos=QPoint(8,check.height()//2))
            self.assertEqual(flags.value(),3)
            self.assertTrue(popup.isVisible())
            flags.combo.activated.emit(2)
            flags.combo.hidePopup()
            self.assertEqual(flags.value(),11)
            self.assertTrue(popup.isVisible())
            QTest.keyClick(flags.combo.list,Qt.Key.Key_Escape)
            self.assertFalse(popup.isVisible())

    def test_multi_select_summary_full_tooltip_and_silent_restore(self):
        choices=tuple((f'很长的功能名称{i}',1<<i) for i in range(4))
        flags=SettingsFlagsCombo(choices,15)
        self.widgets.append(flags)
        full=';'.join(label for label,_ in choices)
        self.assertEqual(flags.combo.lineEdit().text(),full[:16]+'...')
        self.assertEqual(flags.combo.lineEdit().toolTip(),full)
        changed=[]
        flags.valueChanged.connect(changed.append)
        flags.setValue(0)
        self.assertEqual(flags.combo.lineEdit().text(),'')
        self.assertEqual(changed,[])
        flags.toggle_row(2)
        self.assertEqual(changed,[4])

    def test_save_layout_rows_and_format_preview_follow_observed_order(self):
        dialog=SettingsDialog(replace(self.settings,save_auto_enabled=True))
        self.widgets.append(dialog)
        dialog.show()
        row=next(i for i in range(dialog.navigation.count()) if dialog.navigation.item(i).text()=='保存')
        dialog.navigation.setCurrentRow(row)
        self.app.processEvents()
        quick=dialog.save_sections[1]
        auto=dialog.save_sections[2]
        notify=quick.controls['save_quick_notification']
        self.assertLess(notify.mapTo(quick,QPoint()).y(),quick.template.y())
        self.assertEqual(quick.conflict.mapTo(quick,QPoint()).y(),quick.open_button.mapTo(quick,QPoint()).y())
        flags=auto.controls['save_auto_types']
        cleanup=auto.controls['save_auto_cleanup']
        self.assertLess(abs(flags.mapTo(auto,QPoint()).y()-cleanup.mapTo(auto,QPoint()).y()),8)
        selector=dialog.save_sections[0].template.selector
        selector.setCurrentIndex(selector.findText('.jpg'))
        self.assertTrue(dialog.save_sections[0].preview.text().endswith('.jpg'))
        self.assertTrue(dialog.candidate().save_manual_template.endswith('.jpg'))

    def test_suffix_selector_geometry_and_silent_programmatic_restore(self):
        editor=SuffixLineEdit('file.PNG')
        self.widgets.append(editor)
        editor.resize(400,34)
        editor.show()
        self.app.processEvents()
        self.assertEqual(editor.selector.currentText(),'.png')
        self.assertEqual(editor.selector.width(),76)
        self.assertEqual(editor.textMargins().right(),82)
        self.assertLess(editor.separator.x(),editor.selector.x())
        selected=[]
        editor.suffixSelected.connect(selected.append)
        with QSignalBlocker(editor):
            editor.setText('D:/dot.folder/file.TIFF')
        self.assertEqual(editor.selector.currentText(),'.tiff')
        self.assertEqual(selected,[])
        right=editor.selector.geometry().right()
        editor.resize(600,34)
        self.app.processEvents()
        self.assertEqual(editor.selector.geometry().right()-right,200)
        editor.setText('D:/directory/')
        self.assertEqual(editor.selector.currentIndex(),-1)

    def test_suffix_replacement_keeps_directories_and_leading_dot(self):
        for source,expected in (('D:/dot.dir/a.png','D:/dot.dir/a.webp'),
                                ('D:\\dot.dir\\a','D:\\dot.dir\\a.webp'),
                                ('.hidden','.hidden.webp'),('a.','a.webp')):
            self.assertEqual(replace_template_suffix(source,'.webp'),expected)
        self.assertEqual(template_suffix('D:/folder.png/'),'')
        self.assertEqual(template_suffix('.hidden'),'')
        self.assertEqual(template_suffix('file.TIFF'),'.tiff')

    def test_format_choice_updates_template_preview_and_real_output_once(self):
        dialog=SettingsDialog(self.settings)
        self.widgets.append(dialog)
        changed=[]
        dialog.settings_changed.connect(changed.append)
        manual,quick,auto=dialog.save_sections
        self.assertNotIn('save_format',dialog.extra_controls)
        selector=quick.template.selector
        self.assertEqual(tuple(selector.itemText(i) for i in range(selector.count())),IMAGE_SUFFIXES)
        selector.setCurrentIndex(selector.findText('.tiff'))
        self.assertEqual(len(changed),1)
        candidate=dialog.candidate()
        self.assertTrue(candidate.save_quick_template.endswith('.tiff'))
        self.assertTrue(quick.preview.text().endswith('.tiff'))
        result=write_save_request(self.image,candidate,'quick',self.root)
        from PIL import Image
        with Image.open(result.path) as output:
            self.assertEqual(output.format,'TIFF')
        dialog.load_settings(replace(self.settings,save_manual_template='restored.avif'))
        self.assertEqual(manual.template.selector.currentText(),'.avif')


if __name__=='__main__':
    unittest.main()
