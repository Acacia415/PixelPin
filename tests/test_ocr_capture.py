"""Local OCR confirmation, mock clipboard and synthetic images; no desktop input."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import threading
import time
import unittest
from dataclasses import replace
from unittest.mock import patch

os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from PySide6.QtCore import QObject, QEvent, QTimer, Qt, Signal
from PySide6.QtGui import QColor, QImage, QTextCursor, QKeyEvent
from PySide6.QtWidgets import QApplication
from core.geometry import PixelRect
from core.ocr import OcrLine, OcrResult, recognize_image_ocr
from core.ocr_preferences import OcrWindowPreferences
from core.ocr_runner import AsyncOcrRunner, ocr_workers_running, shutdown_ocr_workers
from core.ocr_text import format_ocr_result, process_punctuation
from ui.ocr_window import OcrWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings, data_directory


class MemoryClipboard(QObject):
    dataChanged = Signal()

    def __init__(self):
        super().__init__()
        self.value = 'previous content'
        self.writes = []
        self.accept = True

    def text(self):
        return self.value

    def setText(self,text):
        self.writes.append(text)
        if self.accept:
            self.value = text
            self.dataChanged.emit()


class ManualRunner(QObject):
    completed = Signal(int,object)
    failed = Signal(int,str)

    def __init__(self):
        super().__init__()
        self.sequence = 0
        self.calls = []
        self.closed = False

    def start(self,image,language):
        self.sequence += 1
        self.calls.append((image.copy(),language))
        return self.sequence

    def shutdown(self,wait=False):
        self.closed = True


class OcrCaptureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        root = data_directory().parent/'work'
        self.temporary = tempfile.TemporaryDirectory(dir=root,prefix='ocr-test-')
        self.assertTrue(Path(self.temporary.name).resolve().is_relative_to(root.resolve()))
        self.env = patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temporary.name})
        self.env.start()
        self.clipboard = MemoryClipboard()
        self.widgets = []
        self.image = QImage(400,180,QImage.Format.Format_RGB32)
        self.image.fill(QColor('white'))
        self.result = OcrResult((OcrLine('Hello, world!',PixelRect(10,10,200,25)),
                                 OcrLine('中文 文本',PixelRect(10,50,180,25))), 'en-US',(('en-US','English'),))

    def tearDown(self):
        for widget in self.widgets:
            if isinstance(widget,OcrWindow):
                widget.close_for_shutdown()
            else:
                widget.close()
        shutdown_ocr_workers(wait=True)
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temporary.cleanup()

    def window(self,settings=None,runner_factory=ManualRunner):
        widget = OcrWindow(self.image,settings or Settings(),clipboard=self.clipboard,runner_factory=runner_factory)
        self.widgets.append(widget)
        widget.start_recognition()
        return widget

    def complete(self,widget,result=None):
        widget._runner.completed.emit(widget._request_id,result or self.result)

    def wait_until(self,predicate):
        deadline = time.monotonic()+3
        while not predicate() and time.monotonic()<deadline:
            self.app.processEvents()
            time.sleep(.002)
        self.assertTrue(predicate())

    def test_system_controls_save_immediately_to_candidate_and_roundtrip(self):
        dialog = SettingsDialog(Settings(desktop_toolbar_mode=0))
        self.widgets.append(dialog)
        dialog.extra_controls['ocr_layout'].setCurrentIndex(1)
        dialog.extra_controls['ocr_confirmation'].setValue(6)
        dialog.extra_controls['ocr_punctuation'].setCurrentIndex(2)
        dialog.extra_controls['ocr_remove_spaces'].setChecked(True)
        dialog.apply_changes()
        candidate = dialog.candidate()
        self.assertEqual((candidate.ocr_layout,candidate.ocr_confirmation,candidate.ocr_punctuation),(1,6,2))
        self.assertTrue(candidate.ocr_remove_spaces)
        self.assertEqual(candidate.desktop_toolbar_mode,0)
        candidate.save()
        self.assertEqual(Settings.load(),candidate)
        for field,bad in (('ocr_layout',3),('ocr_confirmation',8),('ocr_punctuation',-1),('ocr_remove_spaces',1)):
            with self.assertRaises(ValueError):
                replace(candidate,**{field:bad}).validate()

    def test_memory_backend_raw_words_and_existing_translation_normalization(self):
        output = {'lang':'zh-Hans-CN','lines':[{'text':'中 文  hello','x':20,'y':10,'w':200,'h':40,
                   'words':[{'text':'中','x':20,'y':10,'w':30,'h':40}]}],
                  'languages':[{'tag':'zh-Hans-CN','name':'中文'}]}
        completed = subprocess.CompletedProcess([],0,json.dumps(output), '')
        with patch('core.ocr.subprocess.run',return_value=completed) as call:
            raw = recognize_image_ocr(self.image,'en-US',normalize_text=False)
            normalized = recognize_image_ocr(self.image)
        self.assertEqual(raw.lines[0].text,'中 文  hello')
        self.assertEqual(normalized.lines[0].text,'中文 hello')
        self.assertEqual(raw.lines[0].words[0].rect,PixelRect(10,5,15,20))
        self.assertEqual(raw.available_languages,(('zh-Hans-CN','中文'),))
        self.assertEqual(Path(call.call_args.kwargs['env']['TEMP']).drive.upper(),'D:')
        self.assertNotIn('C:\\',call.call_args.kwargs['input'])
        with self.assertRaises(ValueError):
            recognize_image_ocr(self.image,"en-US|bad")

    def test_layout_and_unicode_whitespace_preserve_linebreaks(self):
        self.assertEqual(format_ocr_result(self.result,2),'Hello, world!\n中文 文本')
        self.assertEqual(format_ocr_result(self.result,1),'Hello, world! 中文 文本')
        result = OcrResult((OcrLine('A\tB\u3000C',PixelRect(0,0,20,20)),OcrLine('D E',PixelRect(0,30,20,20))))
        self.assertEqual(format_ocr_result(result,2,remove_spaces=True),'ABC\nDE')

    def test_backend_resampling_maps_line_and_word_boxes_to_original_pixels(self):
        image=QImage(12000,900,QImage.Format.Format_RGB32)
        image.fill(QColor('white'))
        payload={'lang':'en-US','width':10000,'height':750,'dimension_limit':10000,
                 'scale_x':10000/12000,'scale_y':750/900,
                 'lines':[{'text':'12345','x':100,'y':50,'w':500,'h':100,
                           'words':[{'text':'12345','x':100,'y':50,'w':500,'h':100}]}]}
        with patch('core.ocr.subprocess.run',return_value=subprocess.CompletedProcess([],0,json.dumps(payload),'')):
            result=recognize_image_ocr(image)
        self.assertEqual(result.recognition_size,(10000,750))
        self.assertEqual(result.lines[0].rect,PixelRect(120,60,600,120))
        self.assertEqual(result.lines[0].words[0].rect,result.lines[0].rect)
        self.assertEqual(result.dimension_limit,10000)

    def test_punctuation_preserves_letters_digits_urls_email_paths_and_contractions(self):
        original = 'Ａ１２ Hello, world! 3.14 12:30 https://www.example.com/a?b=1 user@example.com D:\\PixPin\\file.png don\'t'
        wide = process_punctuation(original,2)
        for token in ('Ａ１２','3.14','12:30','https://www.example.com/a?b=1','user@example.com','D:\\PixPin\\file.png',"don't"):
            self.assertIn(token,wide)
        self.assertIn('Hello，world！',wide)
        self.assertEqual(process_punctuation('甲，乙！',1),'甲, 乙!')
        self.assertEqual(process_punctuation('“文字” …… ——',1),'"文字" ... —')
        self.assertEqual(process_punctuation('"文字" ... —',2),'“文字” …… ——')
        self.assertEqual(process_punctuation('(中文) （English）',0),'（中文） (English)')

    def test_confirmation_does_not_publish_until_copy_all_then_closes_once(self):
        widget = self.window()
        closed = []
        widget.closed.connect(closed.append)
        self.assertEqual(widget.state,'loading')
        self.assertFalse(widget.copy_button.isEnabled())
        self.complete(widget)
        self.assertEqual(self.clipboard.writes,[])
        self.assertEqual(widget.state,'ready')
        self.assertEqual(widget.editor.font().pixelSize(),16)
        widget.copy_button.click()
        self.assertEqual(self.clipboard.writes,['Hello, world!\n中文 文本'])
        self.assertEqual(closed,[widget])
        self.assertTrue(widget._runner.closed)

    def test_editor_selection_newlines_edits_and_distinct_close_preferences(self):
        widget = self.window()
        self.complete(widget)
        widget.editor.setPlainText('first\nsecond\nthird')
        cursor = widget.editor.textCursor()
        cursor.setPosition(0)
        cursor.setPosition(12,QTextCursor.MoveMode.KeepAnchor)
        widget.editor.setTextCursor(cursor)
        self.assertEqual(widget.copy_button.text(),'复制选定文本')
        widget.copy_button.click()
        self.assertEqual(self.clipboard.value,'first\nsecond')
        self.assertFalse(widget._closing)
        widget.change_preference('close_after_selection',True)
        widget.copy_button.click()
        self.assertTrue(widget._closing)

    def test_copy_on_close_is_once_and_shutdown_does_not_copy(self):
        widget = self.window()
        self.complete(widget)
        widget.change_preference('copy_on_close',True)
        widget.close()
        self.assertEqual(len(self.clipboard.writes),1)
        other = self.window()
        self.complete(other)
        other.close_for_shutdown()
        self.assertEqual(len(self.clipboard.writes),1)

    def test_escape_closes_confirmation_once_without_copying_or_global_hotkeys(self):
        widget=self.window()
        self.complete(widget)
        closed=[]
        widget.closed.connect(closed.append)
        self.app.sendEvent(widget,QKeyEvent(QEvent.Type.KeyPress,Qt.Key.Key_Escape,Qt.KeyboardModifier.NoModifier))
        self.assertEqual(closed,[widget])
        self.assertEqual(self.clipboard.writes,[])

    def test_copy_key_from_editor_viewport_and_window_uses_close_preferences_once(self):
        for surface_name,key in (('editor',Qt.Key.Key_C),('viewport',Qt.Key.Key_Insert),('window',Qt.Key.Key_C)):
            with self.subTest(surface=surface_name):
                widget=self.window()
                self.complete(widget)
                widget.editor.setPlainText('edited\ntext')
                widget.preferences.copy_on_close=True
                before=len(self.clipboard.writes)
                surface={'editor':widget.editor,'viewport':widget.editor.viewport(),'window':widget}[surface_name]
                event=QKeyEvent(QEvent.Type.KeyPress,key,Qt.KeyboardModifier.ControlModifier)
                self.app.sendEvent(surface,event)
                self.assertTrue(event.isAccepted())
                self.assertEqual(self.clipboard.writes[before:],['edited\ntext'])
                self.assertTrue(widget._closing)

    def test_copy_key_selection_and_rejected_clipboard_do_not_fall_through(self):
        widget=self.window()
        self.complete(widget)
        widget.editor.setPlainText('first\nsecond\nthird')
        cursor=widget.editor.textCursor()
        cursor.setPosition(0)
        cursor.setPosition(12,QTextCursor.MoveMode.KeepAnchor)
        widget.editor.setTextCursor(cursor)
        def copy():
            self.app.sendEvent(widget.editor,QKeyEvent(QEvent.Type.KeyPress,Qt.Key.Key_C,Qt.KeyboardModifier.ControlModifier))
        copy()
        self.assertEqual(self.clipboard.writes,['first\nsecond'])
        self.assertFalse(widget._closing)
        widget.preferences.close_after_selection=True
        self.clipboard.value='other clipboard content'
        self.clipboard.accept=False
        copy()
        self.assertFalse(widget._closing)
        self.clipboard.accept=True
        copy()
        self.assertTrue(widget._closing)
        self.assertEqual(len(self.clipboard.writes),3)

    def test_loading_copy_does_not_publish_and_ctrl_w_copies_on_close_once(self):
        widget=self.window()
        self.app.sendEvent(widget.editor,QKeyEvent(QEvent.Type.KeyPress,Qt.Key.Key_C,Qt.KeyboardModifier.ControlModifier))
        self.assertEqual(self.clipboard.writes,[])
        self.complete(widget)
        widget.preferences.copy_on_close=True
        self.app.sendEvent(widget.editor,QKeyEvent(QEvent.Type.KeyPress,Qt.Key.Key_W,Qt.KeyboardModifier.ControlModifier))
        self.assertEqual(self.clipboard.writes,['Hello, world!\n中文 文本'])
        self.assertTrue(widget._closing)

    def test_tab_leaves_editor_without_inserting_a_character(self):
        widget=self.window()
        self.complete(widget)
        widget.show()
        widget.editor.setFocus()
        self.app.processEvents()
        before=widget.editor.toPlainText()
        self.assertIs(self.app.focusWidget(),widget.editor)
        self.app.sendEvent(widget.editor,QKeyEvent(QEvent.Type.KeyPress,Qt.Key.Key_Tab,Qt.KeyboardModifier.NoModifier))
        self.assertEqual(widget.editor.toPlainText(),before)
        self.assertIsNot(self.app.focusWidget(),widget.editor)

    def test_direct_copy_is_hidden_and_empty_failure_leave_clipboard(self):
        direct = self.window(Settings(ocr_confirmation=6))
        self.complete(direct)
        self.assertFalse(direct.isVisible())
        self.assertTrue(direct._closing)
        self.assertEqual(len(self.clipboard.writes),1)
        for empty in (True,False):
            widget = self.window(Settings(ocr_confirmation=6))
            if empty:
                self.complete(widget,OcrResult(()))
            else:
                widget._runner.failed.emit(widget._request_id,'synthetic failure')
            self.assertTrue(widget._closing)
            self.assertEqual(len(self.clipboard.writes),1)

    def test_external_clipboard_change_and_close_discard_late_results(self):
        widget = self.window(Settings(ocr_confirmation=0))
        self.clipboard.setText('newer content')
        self.complete(widget)
        self.assertEqual(self.clipboard.value,'newer content')
        other = self.window()
        request = other._request_id
        other.close()
        other._runner.completed.emit(request,self.result)
        self.assertEqual(other.editor.toPlainText(),'')
        self.assertEqual(self.clipboard.writes,['newer content'])

    def test_copy_rejection_keeps_window_open_and_preferences_separate(self):
        widget = self.window(Settings(ocr_layout=1,ocr_punctuation=2))
        self.complete(widget)
        self.clipboard.accept = False
        self.assertFalse(widget.copy_text())
        self.assertFalse(widget._closing)
        widget.layout_choice.setCurrentIndex(widget.layout_choice.findData(2))
        self.assertEqual(len(widget._runner.calls),1)
        widget.font_choice.setCurrentIndex(widget.font_choice.findData(1))
        self.assertEqual(widget.editor.font().pixelSize(),20)
        preferences = OcrWindowPreferences.load(Settings(ocr_layout=0,ocr_punctuation=0))
        self.assertEqual((preferences.layout,preferences.punctuation,preferences.font_size),(2,0,1))
        self.assertFalse((Path(self.temporary.name)/'settings.json').exists())

    def test_unrelated_window_preferences_do_not_lock_system_defaults_or_overwrite_other_windows(self):
        first=self.window(Settings(ocr_layout=1,ocr_punctuation=2))
        second=self.window(Settings(ocr_layout=0,ocr_punctuation=0))
        first.change_preference('font_size',1)
        values=json.loads((Path(self.temporary.name)/'ocr_window.json').read_text(encoding='utf-8'))
        self.assertEqual(values,{'font_size':1})
        current=OcrWindowPreferences.load(Settings(ocr_layout=2,ocr_punctuation=0))
        self.assertEqual((current.layout,current.punctuation,current.font_size),(2,0,1))
        first.change_preference('layout',1)
        second.change_preference('topmost',False)
        current=OcrWindowPreferences.load(Settings(ocr_layout=0))
        self.assertEqual((current.layout,current.font_size,current.topmost),(1,1,False))

    def test_async_close_returns_while_backend_runs_then_exits_cleanly(self):
        entered,release = threading.Event(),threading.Event()
        heartbeats = []
        def recognize(*args,**kwargs):
            entered.set()
            release.wait(2)
            return self.result
        with patch('core.ocr_runner.recognize_image_ocr',side_effect=recognize):
            widget = self.window(runner_factory=AsyncOcrRunner)
            self.wait_until(entered.is_set)
            timer = QTimer()
            timer.timeout.connect(lambda:heartbeats.append(1))
            timer.start(2)
            start = time.monotonic()
            widget.close()
            self.assertLess(time.monotonic()-start,.2)
            self.assertTrue(ocr_workers_running())
            release.set()
            self.wait_until(lambda:not ocr_workers_running())
            self.wait_until(lambda:bool(heartbeats))
            timer.stop()
        self.assertEqual(self.clipboard.writes,[])
        self.assertEqual(widget.editor.toPlainText(),'')
