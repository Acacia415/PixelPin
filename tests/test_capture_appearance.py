"""Selection appearance settings and physical-pixel rendering on authored frames."""
import os,tempfile,unittest
from dataclasses import replace
from pathlib import Path
from unittest.mock import patch
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from PySide6.QtCore import QEvent,QRectF
from PySide6.QtGui import QColor,QImage,QPainter
from PySide6.QtWidgets import QApplication
from core.capture import ScreenFrame,compose_selection
from core.geometry import PixelRect,ScreenMapping
from ui.capture_selection_frame import paint_selection_frame,selection_frame_geometry
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from utils.settings import Settings,data_directory


class CaptureAppearanceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(dir=data_directory().parent/'work',prefix='capture-appearance-')
        self.env=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name});self.env.start()
        self.widgets=[];self.sessions=[]

    def tearDown(self):
        for widget in self.widgets:widget.close()
        for session in self.sessions:
            if session.active:session.cancel()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete);self.app.processEvents()
        self.env.stop();self.temp.cleanup()

    def test_settings_apply_restore_roundtrip_and_reject_invalid_ranges(self):
        dialog=SettingsDialog(Settings(desktop_toolbar_mode=0));self.widgets.append(dialog)
        self.assertEqual(dialog.extra_controls['capture_border_width'].value(),4)
        self.assertEqual(dialog.extra_controls['capture_anchor_display'].currentData(),2)
        dialog.extra_controls['capture_border_width'].setValue(12)
        dialog.extra_controls['capture_anchor_display'].setCurrentIndex(1)
        candidate=dialog.candidate();candidate.save()
        self.assertEqual((Settings.load().capture_border_width,Settings.load().capture_anchor_display),(12,1))
        self.assertEqual(candidate.desktop_toolbar_mode,0)
        dialog.load_settings(Settings(desktop_toolbar_mode=0))
        self.assertEqual(dialog.extra_controls['capture_border_width'].value(),4)
        for name,value in (('capture_border_width',-1),('capture_border_width',21),('capture_border_width',True),('capture_anchor_display',3)):
            with self.assertRaises(ValueError):replace(Settings(),**{name:value}).validate()

    def test_border_stays_outside_source_rectangle_and_zero_is_not_a_cosmetic_pen(self):
        color=QColor('#3288ff')
        for width in (0,1,4,20):
            image=QImage(200,150,QImage.Format.Format_RGB32);image.fill(QColor('white'))
            painter=QPainter(image)
            paint_selection_frame(painter,QRectF(50,40,80,60),width,1,0,color)
            painter.end()
            self.assertEqual(image.pixelColor(50,60),QColor('white'))
            self.assertEqual(image.pixelColor(70,40),QColor('white'))
            self.assertEqual(image.pixelColor(49,60),color if width else QColor('white'))
            self.assertEqual(image.pixelColor(50-width-1,60),QColor('white'))

    def test_markers_have_independent_corner_edge_thresholds_and_outer_centers(self):
        rect=QRectF(50,40,80,60)
        self.assertEqual(selection_frame_geometry(rect,4,1,0)[1],())
        frame,corners=selection_frame_geometry(rect,4,1,1)
        self.assertEqual(len(corners),4)
        self.assertTrue(all(marker.kind=='corner' for marker in corners))
        self.assertEqual(corners[0].center,frame.topLeft())
        self.assertEqual(frame.topLeft(),QRectF(48,38,84,64).topLeft())
        self.assertEqual(len(selection_frame_geometry(rect,4,1,2)[1]),8)
        small=QRectF(0,0,20,20)
        self.assertEqual(selection_frame_geometry(small,4,1,1)[1],())
        self.assertEqual([marker.kind for marker in selection_frame_geometry(small,4,1,2)[1]],['edge']*4)
        self.assertEqual(selection_frame_geometry(QRectF(0,0,5,5),4,1,2)[1],())
        self.assertEqual(selection_frame_geometry(rect,4,1,2,confirmed=False)[1],())
        self.assertEqual(selection_frame_geometry(QRectF(0,0,46,46),4,2,1)[1][0].radius,10)

    def test_cross_screen_paint_uses_physical_width_and_selection_center_dpr_without_changing_output(self):
        frames=[]
        for name,physical,logical,dpr,color in (
            ('left',PixelRect(-200,0,200,200),PixelRect(-200,0,200,200),1,'#123456'),
            ('right',PixelRect(0,0,400,400),PixelRect(0,0,200,200),2,'#abcdef')):
            image=QImage(physical.width,physical.height,QImage.Format.Format_RGB32);image.fill(QColor(color))
            frames.append(ScreenFrame(ScreenMapping(name,physical,logical,dpr),image,'authored'))
        settings=Settings(capture_border_width=12,capture_anchor_display=0,capture_show_info=False,capture_show_magnifier=False)
        with patch('ui.overlay.cursor_position',return_value=(-50,100)), \
             patch('ui.overlay.qt_screen_for_mapping',return_value=self.app.primaryScreen()):
            session=CaptureSession(self.app,frames,10_000_000,preferences=settings)
        self.sessions.append(session);session.selection=PixelRect(-50,40,250,100)
        with patch('ui.overlay.paint_selection_frame',wraps=paint_selection_frame) as draw:
            for window in session.windows:window.grab()
            self.assertEqual(draw.call_count,2)
            for call in draw.call_args_list:
                self.assertEqual(call.args[2:5],(12,2,0))
        self.assertIsNotNone(session.selection_handle((-50,40)))
        output=compose_selection(frames,session.selection)
        self.assertEqual((output.width(),output.height()),(250,100))
        self.assertEqual(output.pixelColor(0,0),QColor('#123456'))
        self.assertEqual(output.pixelColor(49,99),QColor('#123456'))
        self.assertEqual(output.pixelColor(50,0),QColor('#abcdef'))
        self.assertEqual(output.pixelColor(249,99),QColor('#abcdef'))
        source_output=output.copy()
        session.preferences=replace(settings,capture_border_color_mode='color',capture_border_color='#40112233')
        with patch('ui.overlay.paint_selection_frame',wraps=paint_selection_frame) as custom_draw:
            for window in session.windows:window.grab()
            self.assertTrue(all(call.args[5]==QColor('#40112233') for call in custom_draw.call_args_list))
        self.assertEqual(compose_selection(frames,session.selection),source_output)
