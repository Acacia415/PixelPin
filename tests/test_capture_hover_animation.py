"""Known animation timing, displayed-frame confirmation and authored output."""
import os,tempfile,unittest
from dataclasses import replace
from unittest.mock import patch
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from PySide6.QtCore import QEvent,QObject,QRectF,Signal,Qt
from PySide6.QtGui import QColor,QImage,QKeyEvent
from PySide6.QtWidgets import QApplication
from core.capture import ScreenFrame,compose_selection
from core.element_detector import Detection
from core.geometry import PixelRect,ScreenMapping
from ui.capture_hover_transition import HoverTransition
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from utils.settings import Settings,data_directory


class Detector(QObject):
    changed=Signal(object)
    def __init__(self):super().__init__();self.requests=[];self.paused=False
    def request(self,point):self.requests.append(point)
    def pause(self):self.paused=True
    def end_session(self):pass


class CaptureHoverAnimationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([]);cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        self.now=0.0;self.objects=[]
        self.temp=tempfile.TemporaryDirectory(dir=data_directory().parent/'work',prefix='hover-animation-')
        self.env=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name});self.env.start()

    def tearDown(self):
        for obj in self.objects:
            if isinstance(obj,CaptureSession):
                if obj.active:obj.cancel()
            elif isinstance(obj,HoverTransition):obj.stop(clear=True)
            else:obj.close()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete);self.app.processEvents()
        self.env.stop();self.temp.cleanup()

    def transition(self):
        item=HoverTransition(clock=lambda:self.now);self.objects.append(item);return item

    def session(self,enabled=True,frames=None):
        if frames is None:
            geometry=self.app.primaryScreen().geometry();image=QImage(geometry.size(),QImage.Format.Format_RGB32)
            image.fill(QColor('#123456'))
            frames=[ScreenFrame(ScreenMapping('fixture',PixelRect(0,0,image.width(),image.height()),
                PixelRect(geometry.x(),geometry.y(),image.width(),image.height()),1),image,'authored')]
        detector=Detector()
        settings=Settings(desktop_toolbar_mode=0,capture_switch_animation=enabled,
            capture_show_info=False,capture_show_magnifier=False)
        with patch('ui.overlay.cursor_position',return_value=(100,100)), \
             patch('ui.overlay.qt_screen_for_mapping',return_value=self.app.primaryScreen()):
            item=CaptureSession(self.app,frames,10_000_000,detector,preferences=settings)
        item.hover_transition.clock=lambda:self.now
        item.set_toolbar_hidden('test-no-toolbar',True)
        self.objects.append(item);return item,detector

    def detected(self,session,rect,point=None):
        session.detection_changed(Detection(point or session.cursor,1,rect,123,'control','fixture'))
        session.hover_transition.timer.stop()  # Advance a controlled clock only.

    def test_first_frame_is_immediate_and_halfway_uses_out_quad(self):
        model=self.transition();a=PixelRect(50,60,100,80);b=PixelRect(20,30,300,240)
        model.set_target(a);self.assertFalse(model.running);self.assertEqual(model.pixel_rect(),a)
        model.set_target(b);self.assertTrue(model.running);self.assertEqual(model.timer.interval(),17)
        self.assertEqual(model.current,QRectF(50,60,100,80))
        self.now=.060;model.advance()
        self.assertEqual(model.current,QRectF(27.5,37.5,250,200))
        self.now=.120;model.advance()
        self.assertEqual(model.pixel_rect(),b);self.assertFalse(model.running);self.assertFalse(model.timer.isActive())

    def test_repeated_target_does_not_extend_deadline_and_retarget_uses_remaining_time(self):
        model=self.transition();model.set_target(PixelRect(0,0,100,100));model.set_target(PixelRect(100,100,100,100))
        self.now=.060;model.advance();self.assertEqual(model.current.x(),75)
        self.now=.070;model.set_target(PixelRect(100,100,100,100))
        self.assertEqual(model._started,0.0)
        self.now=.080;model.set_target(PixelRect(200,200,100,100))
        self.assertEqual(model.current.x(),75)  # Last delivered frame, not recomputed at .080.
        self.now=.100;model.advance();self.assertAlmostEqual(model.current.x(),168.75)
        self.now=.120;model.advance();self.assertEqual(model.pixel_rect(),PixelRect(200,200,100,100))
        self.assertFalse(model.running)

    def test_disabled_animation_and_new_session_never_reuse_an_old_transition(self):
        model=self.transition();model.set_target(PixelRect(0,0,100,100));model.set_target(PixelRect(50,60,300,200))
        model.set_target(PixelRect(30,40,70,80),False)
        self.assertFalse(model.running);self.assertEqual(model.pixel_rect(),PixelRect(30,40,70,80))
        model.stop(clear=True);model.set_target(PixelRect(-140,-60,90,50))
        self.assertFalse(model.running);self.assertEqual(model.pixel_rect(),PixelRect(-140,-60,90,50))

    def test_late_result_is_accepted_only_when_point_matches_or_result_still_contains_cursor(self):
        session,detector=self.session()
        self.detected(session,PixelRect(10,10,30,30),(25,25));self.assertIsNone(session.hover)
        a=PixelRect(50,60,100,80);self.detected(session,a,(99,100))
        self.assertEqual(session.hover.rect,a)
        with patch('ui.overlay.cursor_position',return_value=(110,110)):session.tick()
        self.assertEqual(detector.requests,[(110,110)])
        self.assertEqual(session.hover.rect,a);self.assertEqual(session.hover_transition.pixel_rect(),a)
        session.detection_changed(None);self.assertIsNone(session.display_selection())

    def test_press_keeps_animation_and_release_freezes_last_delivered_frame(self):
        session,_=self.session();a=PixelRect(50,60,100,80);b=PixelRect(20,30,300,240)
        self.detected(session,a);self.detected(session,b)
        session.begin_drag((100,100));self.assertTrue(session._hover_click_pending)
        self.assertIsNone(session.hover);self.assertTrue(session.hover_transition.running)
        self.now=.060;session.hover_transition.advance()
        displayed=session.display_selection();self.assertEqual(displayed.x,27.5)
        qt_rect=QRectF(27.5,37.5,250,200).toRect()
        expected=PixelRect(qt_rect.x(),qt_rect.y(),qt_rect.width(),qt_rect.height())
        self.now=.110  # No additional frame was delivered before release.
        session.end_drag((101,100))
        self.assertEqual(session.selection,expected);self.assertNotEqual(session.selection,b)
        self.assertEqual(session.display_selection(),displayed)
        self.assertEqual(session.display_information_selection(),expected)
        self.assertFalse(session.hover_transition.running)
        self.now=.300;session.hover_transition.advance();self.assertEqual(session.selection,expected)

    def test_real_drag_and_manual_override_stop_hover_without_changing_drag_geometry(self):
        for manual in (False,True):
            session,_=self.session();self.detected(session,PixelRect(50,60,100,80))
            self.detected(session,PixelRect(20,30,300,240));session.begin_drag((100,100),manual)
            session.update_drag((140,150));session.end_drag((140,150))
            self.assertEqual(session.selection,PixelRect(100,100,41,51))
            self.assertFalse(session.hover_transition.running);self.assertFalse(session._hover_click_pending)
            self.assertEqual(session.display_selection(),session.selection)

    def test_direct_enter_exports_current_frame_pixels_and_cancel_has_no_late_updates(self):
        session,_=self.session();source=session.frames[0].image.copy()
        self.detected(session,PixelRect(50,60,100,80));self.detected(session,PixelRect(20,30,300,240))
        self.now=.060;session.hover_transition.advance();expected=session.hover_transition.pixel_rect()
        output=[];session.completed.connect(lambda image,rect,action:output.append((image,rect,action)))
        event=QKeyEvent(QEvent.Type.KeyPress,Qt.Key.Key_Return,Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(session.windows[0],event)
        self.assertEqual((output[0][1],output[0][2]),(expected,'copy'))
        self.assertEqual(output[0][0],source.copy(expected.x,expected.y,expected.width,expected.height).convertToFormat(output[0][0].format()))
        self.assertFalse(session.hover_transition.running);self.assertFalse(session.active)
        other,_=self.session();self.detected(other,PixelRect(20,30,100,80));self.detected(other,PixelRect(0,0,300,200))
        other.cancel();self.now=1;other.hover_transition.advance()
        self.assertIsNone(other.hover_transition.current);self.assertFalse(other.hover_transition.timer.isActive())

    def test_negative_mixed_dpi_paints_float_frame_but_exports_rounded_source_pixels(self):
        frames=[]
        for name,physical,logical,dpr,color in (
            ('left',PixelRect(-200,0,200,200),PixelRect(-200,0,200,200),1,'#123456'),
            ('right',PixelRect(0,0,400,400),PixelRect(0,0,200,200),2,'#abcdef')):
            image=QImage(physical.width,physical.height,QImage.Format.Format_RGB32);image.fill(QColor(color))
            frames.append(ScreenFrame(ScreenMapping(name,physical,logical,dpr),image,'authored'))
        session,_=self.session(frames=frames);session.cursor=(20,100)
        self.detected(session,PixelRect(-160,20,240,160));self.detected(session,PixelRect(-100,30,420,140))
        self.now=.060;session.hover_transition.advance();displayed=session.display_selection()
        self.assertEqual((displayed.x,displayed.y,displayed.width,displayed.height),(-115,27.5,375,145))
        with patch('ui.overlay.paint_selection_frame') as draw:
            for window in session.windows:window.grab()
            self.assertEqual(draw.call_count,2)
            for call in draw.call_args_list:
                self.assertEqual(call.args[1],QRectF(-115,27.5,375,145));self.assertEqual(call.args[3],2)
        expected=session.hover_transition.pixel_rect();before=compose_selection(frames,expected)
        session.begin_drag((20,100));session.end_drag((20,100))
        self.assertEqual(session.selection,expected);self.assertEqual(compose_selection(frames,session.selection),before)
        self.assertEqual(before.pixelColor(0,0),QColor('#123456'))
        self.assertEqual(before.pixelColor(115,0),QColor('#abcdef'))

    def test_setting_roundtrip_restore_and_single_icon_mode_preserved(self):
        dialog=SettingsDialog(Settings(desktop_toolbar_mode=0));self.objects.append(dialog)
        control=dialog.extra_controls['capture_switch_animation'];self.assertTrue(control.isChecked())
        control.setChecked(False);candidate=dialog.candidate();candidate.save()
        self.assertFalse(Settings.load().capture_switch_animation);self.assertEqual(Settings.load().desktop_toolbar_mode,0)
        self.assertEqual(Settings.load().glass_effect,'liquid')
        events=[];dialog.settings_changed.connect(events.append)
        dialog.load_settings(Settings(desktop_toolbar_mode=0));self.assertTrue(control.isChecked());self.assertEqual(events,[])
        with self.assertRaises(ValueError):replace(Settings(),capture_switch_animation=1).validate()
