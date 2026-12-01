"""The system OCR language button/menu and default capture language."""
import json,os,subprocess,tempfile,threading,time,unittest
from pathlib import Path
from dataclasses import replace
from unittest.mock import patch
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from PySide6.QtCore import QObject,QEvent,Signal
from PySide6.QtGui import QImage
from PySide6.QtWidgets import QApplication
from core.ocr import available_ocr_languages,recognize_image_ocr,OcrResult
from core.ocr_languages import FOLLOW_SOFTWARE,resolve_ocr_language
from core.ocr_runner import AsyncOcrRunner,ocr_workers_running,shutdown_ocr_workers
from ui.ocr_language_button import OcrLanguageButton
from ui.ocr_window import OcrWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings,data_directory
from test_ocr_capture import ManualRunner,MemoryClipboard

class LanguageRunner(QObject):
    languages_ready=Signal(int,object)
    failed=Signal(int,str)
    def __init__(self):
        super().__init__()
        self.sequence=0
        self.closed=False
    def request_languages(self):
        self.sequence+=1
        return self.sequence
    def shutdown(self,*args,**kwargs):
        self.closed=True

class OcrLanguageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)
    def setUp(self):
        root=data_directory().parent/'work'
        self.temp=tempfile.TemporaryDirectory(dir=root,prefix='ocr-language-test-')
        self.assertTrue(Path(self.temp.name).resolve().is_relative_to(root.resolve()))
        self.env=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name})
        self.env.start()
        self.widgets=[]
    def tearDown(self):
        for widget in self.widgets:
            if isinstance(widget,OcrWindow):widget.close_for_shutdown()
            elif isinstance(widget,OcrLanguageButton):widget.shutdown()
            widget.close()
        shutdown_ocr_workers(wait=True)
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()
    def wait_until(self,predicate):
        until=time.monotonic()+3
        while not predicate() and time.monotonic()<until:
            self.app.processEvents()
            time.sleep(.002)
        self.assertTrue(predicate())
    def button(self,value=FOLLOW_SOFTWARE):
        button=OcrLanguageButton(value,runner_factory=LanguageRunner)
        self.widgets.append(button)
        return button
    def test_menu_current_item_checked_disabled_and_change_updates_value(self):
        button=self.button()
        button._languages=(('en-US','English'),('zh-Hans-CN','中文'))
        button._loaded=True
        menu=button.build_menu()
        self.assertEqual([a.text() for a in menu.actions()],['跟随软件','English','中文'])
        first=menu.actions()[0]
        self.assertTrue(first.isChecked())
        self.assertFalse(first.isEnabled())
        self.assertFalse(menu.actions()[1].isCheckable())
        changed=[]
        button.valueChanged.connect(changed.append)
        menu.actions()[1].trigger()
        self.assertEqual((button.value(),button.text()),('en-US','English'))
        self.assertEqual(changed,['en-US'])
        updated=button.build_menu()
        self.assertTrue(updated.actions()[1].isChecked())
        self.assertFalse(updated.actions()[1].isEnabled())
        self.assertTrue(updated.actions()[0].isEnabled())
    def test_case_insensitive_installed_tag_and_missing_saved_language(self):
        button=self.button('en-us')
        button._languages=(('en-US','English'),)
        button._loaded=True
        button.refresh_label()
        self.assertEqual(button.text(),'English')
        self.assertFalse(button.build_menu().actions()[1].isEnabled())
        button.setValue('ja-JP')
        self.assertIn('未安装',button.text())
        missing=button.build_menu().actions()[-1]
        self.assertFalse(missing.isEnabled())
        self.assertTrue(missing.isChecked())
    def test_async_menu_loading_retry_stale_result_and_shutdown(self):
        button=self.button()
        with patch('ui.ocr_language_button.QMenu.popup') as popup:
            button.show_language_menu()
            popup.assert_called_once()
            self.assertEqual(button._runner.sequence,1)
            self.assertIn('正在读取',button._menu.actions()[-1].text())
            button._runner.failed.emit(1,'language query failed')
            self.assertIn('language query failed',button._menu.actions()[-1].text())
            button.show_language_menu()
            self.assertEqual(button._runner.sequence,2)
            button._runner.languages_ready.emit(1,(('ja-JP','old'),))
            self.assertFalse(button._loaded)
            button._runner.languages_ready.emit(2,(('en-US','English'),))
            self.assertTrue(button._loaded)
            self.assertEqual(button._languages,(('en-US','English'),))
            button.shutdown()
            self.assertTrue(button._runner.closed)
            button._runner.languages_ready.emit(2,(('ja-JP','late'),))
            self.assertEqual(button._languages,(('en-US','English'),))
    def test_readonly_language_enumeration_uses_d_environment_and_handles_empty(self):
        for payload,expected in [([{'tag':'en-US','name':'English'}],(('en-US','English'),)),([],())]:
            with patch('core.ocr.subprocess.run',return_value=subprocess.CompletedProcess([],0,json.dumps(payload),'')) as call:
                self.assertEqual(available_ocr_languages(),expected)
                self.assertEqual(Path(call.call_args.kwargs['env']['TEMP']).drive.upper(),'D:')
                self.assertNotIn('input',call.call_args.kwargs)
        with patch('core.ocr.subprocess.run',return_value=subprocess.CompletedProcess([],1,'','failed')):
            with self.assertRaises(RuntimeError):available_ocr_languages()
    def test_system_language_roundtrip_restore_and_invalid_values(self):
        dialog=SettingsDialog(Settings(desktop_toolbar_mode=0))
        self.widgets.append(dialog)
        dialog.ocr_language.setValue('en-US')
        self.assertEqual(dialog.candidate().ocr_language,'en-US')
        self.assertEqual(dialog._applied.ocr_language,'en-US')
        dialog.candidate().save()
        self.assertEqual(Settings.load().ocr_language,'en-US')
        dialog.load_settings(Settings(desktop_toolbar_mode=0))
        self.assertEqual(dialog.ocr_language.value(),FOLLOW_SOFTWARE)
        self.assertEqual(dialog.candidate().desktop_toolbar_mode,0)
        for invalid in ('', 'en-US|bad','follow_system','C:\\models', 'x'*65):
            with self.assertRaises(ValueError):replace(Settings(),ocr_language=invalid).validate()
    def test_window_uses_system_default_and_per_window_changes_do_not_save_global(self):
        image=QImage(100,50,QImage.Format.Format_RGB32)
        for value,expected in [(FOLLOW_SOFTWARE,'zh-Hans-CN'),('en-us','en-us')]:
            window=OcrWindow(image,Settings(ocr_language=value),clipboard=MemoryClipboard(),runner_factory=ManualRunner)
            self.widgets.append(window)
            window.start_recognition()
            self.assertEqual(window._runner.calls[-1][1],expected)
            window._runner.completed.emit(window._request_id,OcrResult((), 'en-US',(('en-US','English'),)))
            self.assertEqual(window.language.count(),2)
            window.language.setCurrentIndex(0)
            window.start_recognition()
            self.assertEqual(window._runner.calls[-1][1],'zh-Hans-CN')
        self.assertFalse((Path(self.temp.name)/'settings.json').exists())
        self.assertEqual(resolve_ocr_language(FOLLOW_SOFTWARE,'en-US'),'en-US')
    def test_explicit_language_requests_do_not_silently_enable_fallback(self):
        image=QImage(50,30,QImage.Format.Format_RGB32)
        image.fill(0)
        with patch('core.ocr.subprocess.run',return_value=subprocess.CompletedProcess([],0,'{"lines":[]}', '')) as call:
            recognize_image_ocr(image,'ja-JP',strict_language=True)
            self.assertTrue(call.call_args.kwargs['input'].startswith('!ja-JP|'))
            recognize_image_ocr(image,'ja-JP')
            self.assertTrue(call.call_args.kwargs['input'].startswith('ja-JP|'))
            recognize_image_ocr(image,'en',strict_language=True)
            self.assertTrue(call.call_args.kwargs['input'].startswith('!en|'))
        with patch('core.ocr.subprocess.run',return_value=subprocess.CompletedProcess([],1,'',
                   '+ FullyQualifiedErrorId : 未安装所选 OCR 语言组件：en-US')):
            with self.assertRaisesRegex(RuntimeError,'请选择已安装的语言') as raised:
                recognize_image_ocr(image,'en-US',strict_language=True)
            self.assertNotIn('FullyQualifiedErrorId',str(raised.exception))
    def test_real_runner_language_query_stays_alive_until_closed_work_finishes(self):
        entered,release=threading.Event(),threading.Event()
        def languages():
            entered.set()
            release.wait(2)
            return (('en-US','English'),)
        with patch('core.ocr_runner.available_ocr_languages',side_effect=languages):
            runner=AsyncOcrRunner()
            runner.request_languages()
            self.wait_until(entered.is_set)
            before=time.monotonic()
            runner.shutdown()
            self.assertLess(time.monotonic()-before,.2)
            self.assertTrue(ocr_workers_running())
            release.set()
            self.wait_until(lambda:not ocr_workers_running())
