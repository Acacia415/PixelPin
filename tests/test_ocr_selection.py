"""Source-image selection with real polygon geometry and an injected clipboard."""
import os,tempfile,unittest
from pathlib import Path
from unittest.mock import patch
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from PySide6.QtCore import QEvent,QPointF,Qt
from PySide6.QtGui import QImage,QMouseEvent,QTextCursor
from PySide6.QtWidgets import QApplication
from core.geometry import PixelRect
from core.ocr import OcrLine,OcrResult,OcrWord
from core.ocr_selection import OcrSelectionData
from ui.ocr_image_view import OcrImageView
from ui.ocr_window import OcrWindow
from utils.settings import Settings,data_directory
from test_ocr_capture import ManualRunner,MemoryClipboard


def fixture():
    return OcrResult((OcrLine('A  B',PixelRect(20,20,120,20),(
        OcrWord('A',PixelRect(20,20,20,20)),OcrWord('B',PixelRect(100,20,20,20)))),
        OcrLine('中😀文',PixelRect(20,70,60,20),(
        OcrWord('中',PixelRect(20,70,20,20)),OcrWord('😀',PixelRect(40,70,20,20)),
        OcrWord('文',PixelRect(60,70,20,20))))))


class OcrSelectionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        root=data_directory().parent/'work'
        self.temp=tempfile.TemporaryDirectory(dir=root,prefix='ocr-selection-test-')
        self.env=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name})
        self.env.start();self.widgets=[]
        self.image=QImage(400,200,QImage.Format.Format_RGB32);self.image.fill(Qt.GlobalColor.white)

    def tearDown(self):
        for widget in self.widgets:
            widget.close_for_shutdown() if isinstance(widget,OcrWindow) else widget.close()
        self.app.processEvents();self.env.stop();self.temp.cleanup()

    def point(self,view,x,y):
        rect=view.image_rect()
        return QPointF(rect.x()+x*rect.width()/view.image.width(),rect.y()+y*rect.height()/view.image.height())

    def mouse(self,view,kind,x,y,button=Qt.MouseButton.LeftButton):
        point=self.point(view,x,y)
        event=QMouseEvent(kind,point,QPointF(view.mapToGlobal(point.toPoint())),
            button,Qt.MouseButton.LeftButton if kind!=QEvent.Type.MouseButtonRelease else Qt.MouseButton.NoButton,
            Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(view,event)

    def drag(self,view,first=(30,30),last=(110,30)):
        self.mouse(view,QEvent.Type.MouseButtonPress,*first)
        self.mouse(view,QEvent.Type.MouseMove,*last,Qt.MouseButton.NoButton)
        self.mouse(view,QEvent.Type.MouseButtonRelease,*last)

    def view(self,image=None):
        view=OcrImageView(image or self.image);view.resize(200,200)
        view.set_result(fixture());self.widgets.append(view)
        return view

    def window(self):
        memory=MemoryClipboard()
        window=OcrWindow(self.image,Settings(),clipboard=memory,runner_factory=ManualRunner)
        self.widgets.append(window);window.start_recognition()
        window._runner.completed.emit(1,fixture())
        window.preferences.close_after_all=False
        window.original_image.resize(200,200)
        return window,memory

    def test_ranges_preserve_source_spaces_newlines_and_non_bmp_characters_both_directions(self):
        data=OcrSelectionData(fixture())
        self.assertEqual(data.selected_text(0,1),'A  B')
        self.assertEqual(data.selected_text(4,0),'A  B\n中😀文')
        self.assertEqual(data.selected_text(3,3),'😀')
        self.assertEqual(data.selected_text(-1,0),'')
        self.assertTrue(data.path([0,1]).contains(QPointF(60,30)))

    def test_rotated_polygon_hit_uses_shape_and_nearest_uses_boundary_distance(self):
        polygon=((20,10),(40,30),(30,40),(10,20))
        word=OcrWord('x',PixelRect(10,10,30,30),polygon)
        data=OcrSelectionData(OcrResult((OcrLine('x',word.rect,(word,),polygon),)))
        self.assertEqual(data.character_at(QPointF(11,11)),-1)
        self.assertEqual(data.character_at(QPointF(20,20)),0)
        self.assertEqual(data.character_at(QPointF(-100,-100),nearest=True),0)
        self.assertTrue(data.path([0]).contains(QPointF(20,20)))

    def test_word_fallback_selects_whole_detected_word_without_estimated_character_boxes(self):
        data=OcrSelectionData(OcrResult((OcrLine('English word',PixelRect(0,0,100,20),(
            OcrWord('English',PixelRect(0,0,70,20)),OcrWord('word',PixelRect(75,0,25,20)))),)))
        self.assertEqual(len(data.units),2)
        self.assertEqual(data.selected_text(0,0),'English')
        self.assertEqual(data.selected_text(0,1),'English word')

    def test_fit_mapping_does_not_scale_twice_at_image_dpr_or_negative_window_positions(self):
        for dpr in (1,1.5,2):
            image=self.image.copy();image.setDevicePixelRatio(dpr)
            view=self.view(image);view.move(-2200,-1000)
            self.drag(view,first=(110,30),last=(30,30))
            self.assertEqual(view.selected_text(),'A  B')
            self.assertEqual(view.source_point(self.point(view,30,30)),QPointF(30,30))

    def test_single_click_blank_press_and_result_replacement_clear_selection(self):
        view=self.view();self.drag(view)
        self.assertEqual(view.selected_text(),'A  B')
        self.mouse(view,QEvent.Type.MouseButtonPress,30,30)
        self.mouse(view,QEvent.Type.MouseButtonRelease,30,30)
        self.assertEqual(view.selected_text(),'')
        self.mouse(view,QEvent.Type.MouseButtonPress,390,190)
        self.mouse(view,QEvent.Type.MouseMove,30,30,Qt.MouseButton.NoButton)
        self.assertEqual(view.selected_text(),'')
        self.drag(view);view.set_result(None)
        self.assertEqual(view.selected_text(),'')
        self.assertIsNone(view.selection_menu())

    def test_original_selection_has_copy_priority_and_hiding_it_uses_editor_selection(self):
        window,memory=self.window()
        window.editor.setPlainText('edited text')
        cursor=window.editor.textCursor();cursor.setPosition(0);cursor.setPosition(6,QTextCursor.MoveMode.KeepAnchor)
        window.editor.setTextCursor(cursor)
        self.drag(window.original_image,first=(110,30),last=(110,30))
        window.copy_text();self.assertEqual(memory.value,'B')
        self.assertFalse(window._closing)
        window.show_original.setChecked(False)
        window.copy_text();self.assertEqual(memory.value,'edited')
        self.assertTrue((Path(self.temp.name)/'ocr_window.json').exists())

    def test_original_copy_menu_uses_selected_close_preference_and_no_direct_clipboard(self):
        window,memory=self.window()
        self.assertIsNone(window.original_image.selection_menu())
        self.drag(window.original_image,last=(70,80))
        self.assertEqual(memory.writes,[])
        window.preferences.close_after_selection=True
        window.preferences.copy_on_close=True
        menu=window.original_image.selection_menu()
        self.assertEqual([action.text() for action in menu.actions()],['复制'])
        menu.actions()[0].trigger()
        self.assertEqual(memory.writes,['A  B\n中😀文'])
        self.assertTrue(window._closing)

    def test_highlights_nfkc_expansion_all_nonoverlapping_matches_and_case_sensitivity(self):
        text='Ａ ﬁ Ａ'
        words=tuple(OcrWord(char,PixelRect(index*20,0,20,20)) for index,char in enumerate(text) if not char.isspace())
        data=OcrSelectionData(OcrResult((OcrLine(text,PixelRect(0,0,100,20),words),)))
        self.assertEqual(data.highlights('A'),(0,2))
        self.assertEqual(data.highlights('fi'),(1,))
        self.assertEqual(data.highlights('a'),())
        words=tuple(OcrWord('a',PixelRect(index*20,0,20,20)) for index in range(3))
        data=OcrSelectionData(OcrResult((OcrLine('aaa',PixelRect(0,0,60,20),words),)))
        self.assertEqual(data.highlights('aa'),(0,1))

    def test_intentionally_selected_whitespace_copies_and_uses_selection_close_policy(self):
        window,memory=self.window()
        cursor=window.editor.textCursor();cursor.setPosition(1);cursor.setPosition(2,QTextCursor.MoveMode.KeepAnchor)
        window.editor.setTextCursor(cursor)
        self.assertTrue(window.copy_button.isEnabled())
        window.copy_button.click()
        self.assertEqual(memory.writes,[' '])
        self.assertFalse(window._closing)

    def test_highlights_remove_spaces_but_do_not_guess_cross_row_blocks(self):
        data=OcrSelectionData(fixture())
        self.assertEqual(data.highlights('A B'),())
        self.assertEqual(data.highlights('A B',remove_spaces=True),(0,1))
        self.assertEqual(data.highlights('A  B\r\n中'),())

    def test_highlight_setting_updates_existing_selection_persists_and_regeneration_clears_drag(self):
        window,memory=self.window()
        cursor=window.editor.textCursor();cursor.setPosition(0);cursor.setPosition(1,QTextCursor.MoveMode.KeepAnchor)
        window.editor.setTextCursor(cursor)
        self.assertEqual(window.original_image.highlight_indices,(0,))
        window.highlight_check.setChecked(False)
        self.assertEqual(window.original_image.highlight_indices,())
        from core.ocr_preferences import OcrWindowPreferences
        self.assertFalse(OcrWindowPreferences.load(Settings()).highlight_selection)
        window.highlight_check.setChecked(True)
        self.assertEqual(window.original_image.highlight_indices,(0,))
        self.drag(window.original_image)
        self.assertEqual(window.original_image.selected_text(),'A  B')
        window.change_remove_spaces(True)
        self.assertEqual(window.original_image.selected_text(),'')
        self.assertEqual(memory.writes,[])
