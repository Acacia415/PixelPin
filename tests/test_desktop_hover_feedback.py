"""Activity feedback across ball, floating strip and delayed More notifications."""
import os
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from dataclasses import replace
from pathlib import Path
import tempfile
import time
import unittest
from unittest.mock import patch

from PySide6.QtCore import QEvent,QPointF,QRect,Qt
from PySide6.QtGui import QEnterEvent
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication
from ui.desktop_tools import DesktopTools
from utils.settings import Settings


class DesktopHoverFeedbackTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        root=Path(__file__).resolve().parents[1]
        self.temp=tempfile.TemporaryDirectory(dir=root/'work',prefix='hover-feedback-')
        self.env=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name})
        self.env.start()
        self.entry=DesktopTools(Settings(desktop_toolbar_mode=0))
        self.entry.area=lambda point=None:QRect(-30000,-30000,800,600)
        self.entry.ball.move(-29700,-29800)
        self.app.processEvents()
        self.entry.expand()
        self.entry.strip.expansion_animation.setCurrentTime(200)
        self.ball,self.strip,self.panel=self.entry.ball,self.entry.strip,self.entry.more_panel

    def tearDown(self):
        self.entry.shutdown()
        self.entry.deleteLater()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def enter(self,widget):
        point=QPointF(widget.rect().center())
        self.app.sendEvent(widget,QEnterEvent(point,point,QPointF(widget.mapToGlobal(point.toPoint()))))

    def outside(self):
        self.ball.hovered=False
        for widget in (self.ball,self.strip):
            widget.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,False)
        self.panel.pointer_inside=False

    def settle_ball(self):
        self.ball.opacity_animation.setCurrentTime(200)
        self.ball.scale_animation.setCurrentTime(150)

    def test_strip_enter_restores_full_opacity_enlarges_ball_and_stops_idle(self):
        self.ball._opacity=.4
        self.ball.idle_timer.start()
        self.enter(self.strip)
        self.settle_ball()
        self.assertTrue(self.ball.tool_active)
        self.assertAlmostEqual(self.ball._opacity,1)
        self.assertAlmostEqual(self.ball._scale,1.1)
        self.assertFalse(self.ball.idle_timer.isActive())

    def test_leaving_ball_for_active_strip_keeps_scale_and_ignores_late_idle(self):
        self.enter(self.ball)
        self.enter(self.strip)
        self.settle_ball()
        self.strip.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,True)
        self.app.sendEvent(self.ball,QEvent(QEvent.Type.Leave))
        QTest.qWait(80)
        self.ball.fade_idle()
        self.assertTrue(self.ball.tool_active)
        self.assertAlmostEqual(self.ball._scale,1.1)
        self.assertAlmostEqual(self.ball._opacity,1)
        self.assertFalse(self.ball.idle_timer.isActive())
        self.assertFalse(self.ball.docked)

    def test_more_leave_fifty_ms_feedback_does_not_close_panel_or_parent(self):
        self.entry.show_more()
        self.enter(self.panel)
        self.settle_ball()
        self.outside()
        self.app.sendEvent(self.panel,QEvent(QEvent.Type.Leave))
        # Isolate the 50ms notification from the independently verified 100ms close.
        self.panel.leave_timer.stop()
        deadline=time.monotonic()+1
        while self.ball.tool_active and time.monotonic()<deadline:
            QTest.qWait(5)
        self.assertFalse(self.ball.tool_active)
        self.assertEqual(self.ball.scale_animation.endValue(),1)
        self.assertTrue(self.ball.idle_timer.isActive())
        self.assertTrue(self.panel.isVisible())
        self.assertTrue(self.strip.expanded)

    def test_return_to_more_before_feedback_preserves_activity(self):
        self.entry.show_more()
        self.enter(self.panel)
        self.outside()
        self.app.sendEvent(self.panel,QEvent(QEvent.Type.Leave))
        QTest.qWait(20)
        self.enter(self.panel)
        QTest.qWait(70)
        self.assertTrue(self.ball.tool_active)
        self.assertFalse(self.ball.idle_timer.isActive())
        self.assertTrue(self.panel.isVisible())

    def test_return_to_strip_before_feedback_preserves_activity(self):
        self.entry.show_more()
        self.enter(self.panel)
        self.outside()
        self.entry.more_left()
        self.enter(self.strip)
        QTest.qWait(80)
        self.assertTrue(self.ball.tool_active)
        self.assertFalse(self.ball.idle_timer.isActive())

    def test_ball_itself_hovered_does_not_shrink_when_tool_feedback_releases(self):
        self.enter(self.ball)
        self.entry.tools_entered()
        self.settle_ball()
        self.strip.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,False)
        self.panel.pointer_inside=False
        self.entry.more_leave_feedback(self.entry._hover_epoch)
        self.assertFalse(self.ball.tool_active)
        self.assertAlmostEqual(self.ball._scale,1.1)
        self.assertFalse(self.ball.idle_timer.isActive())

    def test_activity_release_shrinks_then_waits_three_seconds_before_dim(self):
        self.entry.tools_entered()
        self.settle_ball()
        self.outside()
        self.entry.more_leave_feedback(self.entry._hover_epoch)
        self.settle_ball()
        self.assertAlmostEqual(self.ball._scale,1)
        self.assertAlmostEqual(self.ball._opacity,1)
        self.assertTrue(self.ball.idle_timer.isActive())
        self.assertEqual(self.ball.idle_timer.interval(),3000)
        self.strip.hide()
        self.ball.fade_idle()
        self.assertEqual(self.ball.opacity_animation.endValue(),.6)

    def test_repeated_enter_notifications_do_not_restart_scale_animation(self):
        self.entry.tools_entered()
        self.ball.scale_animation.setCurrentTime(60)
        self.entry.tools_entered()
        self.assertEqual(self.ball.scale_animation.currentTime(),60)

    def test_each_leave_queues_its_own_check_instead_of_resetting_one_timer(self):
        self.entry.tools_entered()
        self.outside()
        # Capture independent deliveries rather than relying on a 15ms interval
        # between two Windows timer deadlines under load. Other tests exercise
        # actual delayed delivery and cancellation through the event loop.
        with patch('ui.desktop_tools.QTimer.singleShot') as schedule:
            self.entry.more_left()
            self.entry.more_left()
        self.assertEqual(schedule.call_count,2)
        first,second=[call.args for call in schedule.call_args_list]
        self.assertEqual(first[:2],(50,self.entry))
        self.assertEqual(second[:2],(50,self.entry))
        first[2]()
        self.assertFalse(self.ball.tool_active)
        second[2]()
        self.assertFalse(self.ball.tool_active)

    def test_settings_dialog_protects_activity_from_old_more_notification(self):
        self.entry.open_options()
        self.entry.tools_entered()
        self.outside()
        self.entry.more_leave_feedback(self.entry._hover_epoch)
        self.assertTrue(self.ball.tool_active)
        self.assertTrue(self.entry.options.isVisible())
        self.entry.options.reject()

    def test_capture_invalidates_pending_feedback_before_tools_reopen(self):
        self.entry.tools_entered()
        self.outside()
        self.entry.more_left()
        self.entry.set_capture_active(True)
        self.assertFalse(self.ball.tool_active)
        self.entry.set_capture_active(False)
        self.entry.expand()
        self.entry.tools_entered()
        QTest.qWait(80)
        self.assertTrue(self.ball.tool_active)

    def test_mode_switch_invalidates_feedback_and_does_not_animate_hidden_ball(self):
        self.entry.tools_entered()
        self.entry.more_left()
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=1))
        self.enter(self.strip)
        self.assertFalse(self.ball.tool_active)
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=0))
        self.entry.expand()
        self.entry.tools_entered()
        QTest.qWait(80)
        self.assertTrue(self.ball.tool_active)

    def test_parent_hide_and_shutdown_clear_activity_and_make_late_callbacks_safe(self):
        self.entry.tools_entered()
        self.entry.more_left()
        epoch=self.entry._hover_epoch
        self.strip.hide()
        self.assertFalse(self.ball.tool_active)
        self.entry.shutdown()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.entry.more_leave_feedback(epoch)
        QTest.qWait(80)
        self.assertTrue(self.entry.stopped)
