"""Click dispatch and the pinned toolbar logo's independent drag behavior."""
import os
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from dataclasses import replace
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from PySide6.QtCore import QEvent,QPoint,QPointF,QRect,Qt
from PySide6.QtGui import QEnterEvent,QMouseEvent
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication
from ui.desktop_tools import DesktopTools
from utils.settings import Settings


class DesktopClickActionsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        root=Path(__file__).resolve().parents[1]
        self.temp=tempfile.TemporaryDirectory(dir=root/'work',prefix='click-actions-')
        self.env=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name})
        self.env.start()
        self.entry=DesktopTools(Settings(desktop_toolbar_mode=0))
        # QTest.mouseMove changes the offscreen synthetic cursor. Use a separate
        # work area from the hover fixtures so queued Enter events cannot leak.
        self.entry.area=lambda point=None:QRect(-50000,-50000,800,600)
        self.entry.ball.move(-49700,-49800)
        self.actions=[]
        self.entry.action_requested.connect(self.actions.append)
        self.app.processEvents()

    def tearDown(self):
        self.entry.shutdown()
        self.entry.deleteLater()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def pinned(self):
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=1))
        self.entry.strip.move(-49700,-49800)
        return self.entry.strip_ball

    def send_mouse(self,widget,kind,button,buttons,pos):
        event=QMouseEvent(kind,QPointF(pos),QPointF(widget.mapToGlobal(pos)),button,buttons,Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(widget,event)

    def test_ball_dispatches_screenshot_on_release_without_double_click_delay(self):
        ball=self.entry.ball
        QTest.mousePress(ball,Qt.MouseButton.LeftButton,pos=QPoint(52,52))
        self.assertEqual(self.actions,[])
        QTest.mouseRelease(ball,Qt.MouseButton.LeftButton,pos=QPoint(52,52))
        self.assertEqual(self.actions,['screenshot'])

    def test_hidden_screenshot_button_does_not_remove_ball_shortcut(self):
        self.entry.apply_settings(replace(self.entry.settings,desktop_always_show='pin,translate',
                                         desktop_always_hide='screenshot'))
        QTest.mouseClick(self.entry.ball,Qt.MouseButton.LeftButton,pos=QPoint(52,52))
        self.assertEqual(self.actions,['screenshot'])

    def test_ball_drag_double_click_does_not_reset_drag_origin_or_capture(self):
        ball=self.entry.ball
        QTest.mousePress(ball,Qt.MouseButton.LeftButton,pos=QPoint(52,52))
        QTest.mouseMove(ball,QPoint(58,52))
        self.assertTrue(ball.dragging)
        origin=QPoint(ball._start)
        self.send_mouse(ball,QEvent.Type.MouseButtonDblClick,Qt.MouseButton.LeftButton,Qt.MouseButton.LeftButton,QPoint(58,52))
        self.assertTrue(ball.dragging)
        self.assertEqual(ball._start,origin)
        QTest.mouseRelease(ball,Qt.MouseButton.LeftButton,pos=QPoint(58,52))
        self.assertEqual(self.actions,[])

    def test_pinned_logo_click_is_a_grip_and_saves_position_without_capture(self):
        grip=self.pinned()
        QTest.mousePress(grip,Qt.MouseButton.LeftButton,pos=QPoint(24,24))
        self.assertTrue(grip.dragging)
        self.assertEqual(grip.cursor().shape(),Qt.CursorShape.ClosedHandCursor)
        QTest.mouseRelease(grip,Qt.MouseButton.LeftButton,pos=QPoint(24,24))
        self.assertEqual(self.actions,[])
        self.assertFalse(grip.dragging)
        self.assertEqual(self.entry.store.load(1),self.entry.strip.pos())
        self.assertEqual(grip.cursor().shape(),Qt.CursorShape.ArrowCursor)
        self.assertTrue(self.entry.strip.isVisible())

    def test_pinned_logo_moves_two_pixels_without_ball_drag_threshold(self):
        grip=self.pinned()
        before=QPoint(self.entry.strip.pos())
        QTest.mousePress(grip,Qt.MouseButton.LeftButton,pos=QPoint(24,24))
        QTest.mouseMove(grip,QPoint(26,24))
        self.assertEqual(self.entry.strip.pos(),before+QPoint(2,0))
        QTest.mouseRelease(grip,Qt.MouseButton.LeftButton,pos=QPoint(26,24))
        self.assertEqual(self.entry.store.load(1),before+QPoint(2,0))
        self.assertEqual(self.actions,[])

    def test_pinned_logo_double_click_uses_base_sequence_without_screenshot(self):
        grip=self.pinned()
        QTest.mouseClick(grip,Qt.MouseButton.LeftButton,pos=QPoint(24,24))
        self.send_mouse(grip,QEvent.Type.MouseButtonDblClick,Qt.MouseButton.LeftButton,Qt.MouseButton.LeftButton,QPoint(24,24))
        self.send_mouse(grip,QEvent.Type.MouseButtonRelease,Qt.MouseButton.LeftButton,Qt.MouseButton.NoButton,QPoint(24,24))
        self.assertEqual(self.actions,[])
        self.assertFalse(grip.dragging)
        self.assertIsNone(grip._start)

    def test_pinned_logo_has_no_capture_signal_binding(self):
        self.pinned().clicked.emit()
        self.assertEqual(self.actions,[])

    def test_pinned_logo_hover_and_idle_keep_fixed_scale_and_opacity(self):
        grip=self.pinned()
        point=QPointF(24,24)
        self.app.sendEvent(grip,QEnterEvent(point,point,QPointF(grip.mapToGlobal(point.toPoint()))))
        grip.scale_animation.setCurrentTime(150)
        grip.opacity_animation.setCurrentTime(200)
        self.app.sendEvent(grip,QEvent(QEvent.Type.Leave))
        grip.fade_idle()
        self.assertEqual(grip._scale,1)
        self.assertEqual(grip._opacity,1)
        self.assertFalse(grip.idle_timer.isActive())
        self.assertIn('拖动',grip.toolTip())
        self.assertNotIn('截图',grip.toolTip())

    def test_nonleft_release_does_not_end_pinned_left_drag(self):
        grip=self.pinned()
        QTest.mousePress(grip,Qt.MouseButton.LeftButton,pos=QPoint(24,24))
        self.send_mouse(grip,QEvent.Type.MouseButtonRelease,Qt.MouseButton.RightButton,Qt.MouseButton.LeftButton,QPoint(24,24))
        self.assertTrue(grip.dragging)
        self.assertIsNotNone(grip._start)
        QTest.mouseRelease(grip,Qt.MouseButton.LeftButton,pos=QPoint(24,24))
        self.assertFalse(grip.dragging)
        self.assertEqual(self.actions,[])

    def test_mode_switch_while_grip_pressed_cancels_late_release(self):
        grip=self.pinned()
        QTest.mousePress(grip,Qt.MouseButton.LeftButton,pos=QPoint(24,24))
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=0))
        with patch.object(self.entry.store,'save') as save:
            self.send_mouse(grip,QEvent.Type.MouseButtonRelease,Qt.MouseButton.LeftButton,Qt.MouseButton.NoButton,QPoint(24,24))
        self.assertEqual(self.actions,[])
        self.assertFalse(grip.dragging)
        self.assertEqual(grip.cursor().shape(),Qt.CursorShape.ArrowCursor)
        save.assert_not_called()

    def test_capture_hiding_pressed_grip_cancels_without_action_or_position_write(self):
        grip=self.pinned()
        QTest.mousePress(grip,Qt.MouseButton.LeftButton,pos=QPoint(24,24))
        self.entry.set_capture_active(True)
        self.entry.set_capture_active(False)
        with patch.object(self.entry.store,'save') as save:
            QTest.mouseRelease(grip,Qt.MouseButton.LeftButton,pos=QPoint(24,24))
        save.assert_not_called()
        self.assertEqual(self.actions,[])
        self.assertEqual(grip.cursor().shape(),Qt.CursorShape.ArrowCursor)

    def test_pinned_screenshot_button_remains_executable(self):
        self.pinned()
        button=next(b for b in self.entry.strip.buttons if b.key=='screenshot')
        button.click()
        self.assertEqual(self.actions,['screenshot'])

    def test_pinned_grip_right_click_opens_context_without_capture(self):
        grip=self.pinned()
        with patch.object(self.entry,'_exec_menu') as execute:
            QTest.mouseClick(grip,Qt.MouseButton.RightButton,pos=QPoint(24,24))
        self.assertEqual(execute.call_count,1)
        self.assertEqual(self.actions,[])
        menu,_=execute.call_args.args
        self.assertIn('设置',[a.text() for a in menu.actions()])
        menu.deleteLater()
