"""Floating toolbar visibility, pointer paths and animation interruption."""
import os
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from dataclasses import replace
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from PySide6.QtCore import QAbstractAnimation,QEvent,QPointF,QRect,Qt
from PySide6.QtGui import QEnterEvent
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication
from ui.desktop_tools import DesktopTools
from utils.settings import Settings


class DesktopStripMotionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1]/'work',prefix='strip-motion-')
        self.env = patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name})
        self.env.start()
        self.entry = DesktopTools(Settings(desktop_toolbar_mode=0))
        # Other tests move Qt's synthetic cursor. Keep this fixture away from it
        # so a queued Enter cannot replace an explicitly simulated Leave.
        self.entry.area = lambda point=None:QRect(-30000,-30000,800,600)
        self.entry.ball.move(-29700,-29800)
        self.app.processEvents()
        self.entry.expand()
        self.strip = self.entry.strip

    def tearDown(self):
        self.entry.shutdown()
        self.entry.deleteLater()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def pointer_outside(self):
        for widget in (self.entry.ball,self.strip):
            widget.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,False)
        self.entry.more_panel.pointer_inside = False

    def wait_until(self,predicate):
        for _ in range(50):
            if predicate():
                return
            QTest.qWait(10)
        self.assertTrue(predicate())

    def test_open_and_close_fade_without_changing_geometry_or_button_positions(self):
        geometry = self.strip.geometry()
        buttons = [button.geometry() for button in self.strip.buttons]
        self.assertEqual(self.strip.expansion_animation.duration(),200)
        self.assertEqual(self.strip.get_expansion(),0)
        self.strip.expansion_animation.setCurrentTime(100)
        self.assertAlmostEqual(self.strip.get_expansion(),0.875)
        self.assertTrue(all(button.visual_opacity == 0.875 for button in self.strip.buttons))
        self.strip.expansion_animation.setCurrentTime(200)
        self.assertTrue(self.strip.isVisible())
        self.assertEqual(self.strip.get_expansion(),1)
        self.strip.retract()
        self.strip.expansion_animation.setCurrentTime(100)
        self.assertAlmostEqual(self.strip.get_expansion(),0.125)
        self.assertEqual(self.strip.geometry(),geometry)
        self.assertEqual([button.geometry() for button in self.strip.buttons],buttons)
        self.assertTrue(self.strip.isVisible())
        self.strip.expansion_animation.setCurrentTime(200)
        self.assertFalse(self.strip.isVisible())
        self.assertTrue(self.entry.ball.idle_timer.isActive())

    def test_repeated_expand_does_not_restart_active_animation(self):
        self.strip.expansion_animation.setCurrentTime(70)
        progress = self.strip.get_expansion()
        self.entry.expand()
        self.assertEqual(self.strip.expansion_animation.currentTime(),70)
        self.assertEqual(self.strip.get_expansion(),progress)

    def test_returning_to_ball_during_close_reopens_and_old_finish_does_not_hide(self):
        self.strip.expansion_animation.setCurrentTime(200)
        self.entry.retract_strip()
        self.strip.expansion_animation.setCurrentTime(90)
        point = QPointF(52,52)
        self.app.sendEvent(self.entry.ball,QEnterEvent(point,point,QPointF(self.entry.ball.mapToGlobal(point.toPoint()))))
        self.assertTrue(self.strip.expanded)
        self.assertEqual(self.strip.get_expansion(),0)
        self.strip.expansion_animation.setCurrentTime(200)
        self.strip.expansion_animation.finished.emit()
        self.assertTrue(self.strip.isVisible())

    def test_ball_leave_waits_fifty_ms_then_animates_and_reentry_cancels_check(self):
        self.strip.expansion_animation.setCurrentTime(200)
        self.pointer_outside()
        self.entry.ball.left.emit()
        self.assertEqual(self.entry.collapse_timer.interval(),50)
        QTest.qWait(20)
        self.assertTrue(self.strip.expanded)
        self.wait_until(lambda:not self.strip.expanded)
        # Fade visibility is checked with the controlled animation clock above;
        # an overloaded event loop may deliver both timer and animation together.
        self.entry.expand()
        self.pointer_outside()
        self.entry.ball.left.emit()
        self.strip.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,True)
        self.strip.entered.emit()
        QTest.qWait(80)
        self.assertTrue(self.strip.expanded)

    def test_strip_leave_starts_close_immediately_except_when_more_is_open(self):
        self.strip.expansion_animation.setCurrentTime(200)
        self.pointer_outside()
        self.strip.left.emit()
        self.assertFalse(self.strip.expanded)
        self.assertTrue(self.strip.isVisible())
        self.entry.expand()
        self.entry.show_more()
        self.pointer_outside()
        self.strip.left.emit()
        self.assertTrue(self.strip.expanded)
        self.assertTrue(self.entry.more_panel.isVisible())

    def test_more_closed_checks_owner_after_fifty_ms_and_clears_buttons(self):
        self.strip.expansion_animation.setCurrentTime(200)
        self.entry.show_more()
        self.pointer_outside()
        self.entry.more_panel.hide()
        self.assertTrue(self.entry.collapse_timer.isActive())
        QTest.qWait(80)
        self.assertFalse(self.strip.expanded)
        self.assertTrue(all(not button.isDown() for button in self.strip.buttons))

    def test_ball_leave_checks_panel_hover_without_requiring_panel_to_be_hidden(self):
        self.strip.expansion_animation.setCurrentTime(200)
        self.entry.show_more()
        self.pointer_outside()
        self.entry.ball.left.emit()
        QTest.qWait(80)
        self.assertFalse(self.entry.more_panel.isVisible())
        self.assertFalse(self.strip.expanded)

    def test_pressed_action_and_options_protect_delayed_collapse(self):
        self.strip.expansion_animation.setCurrentTime(200)
        self.pointer_outside()
        self.strip.buttons[0].setDown(True)
        self.entry.schedule_collapse()
        QTest.qWait(80)
        self.assertTrue(self.strip.expanded)
        self.strip.buttons[0].setDown(False)
        self.entry.open_options()
        self.pointer_outside()
        self.entry.collapse()
        self.assertTrue(self.strip.expanded)
        self.entry.options.reject()

    def test_fixed_toolbar_is_opaque_and_never_uses_float_animation(self):
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=1))
        self.pointer_outside()
        self.strip.left.emit()
        self.entry.collapse()
        self.assertTrue(self.strip.isVisible())
        self.assertEqual(self.strip.get_expansion(),1)
        self.assertEqual(self.strip.expansion_animation.state(),QAbstractAnimation.State.Stopped)
        self.entry.show_more()
        self.entry.more_clicked()
        self.assertTrue(self.strip.isVisible())
        self.assertFalse(self.entry.more_panel.isVisible())

    def test_capture_and_drag_immediately_stop_fade_without_late_restore(self):
        self.strip.expansion_animation.setCurrentTime(100)
        self.entry.set_capture_active(True)
        self.assertFalse(self.strip.isVisible())
        self.assertEqual(self.strip.expansion_animation.state(),QAbstractAnimation.State.Stopped)
        self.entry.set_capture_active(False)
        self.strip.expansion_animation.finished.emit()
        self.assertFalse(self.strip.isVisible())
        self.entry.expand()
        self.entry.drag_started()
        self.assertFalse(self.strip.isVisible())
        self.assertEqual(self.strip.expansion_animation.state(),QAbstractAnimation.State.Stopped)

    def test_settings_switch_during_close_cancels_pending_hide(self):
        self.entry.retract_strip()
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=1))
        self.strip.expansion_animation.finished.emit()
        QTest.qWait(230)
        self.assertTrue(self.strip.isVisible())
        self.assertEqual(self.strip.get_expansion(),1)

    def test_shutdown_during_animation_leaves_late_callbacks_safe(self):
        self.entry.retract_strip()
        self.entry.shutdown()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.entry.collapse()
        self.entry.schedule_collapse()
        self.strip.expansion_finished()
        self.strip.present()
        self.strip.retract()
        self.assertTrue(self.strip._disposed)
