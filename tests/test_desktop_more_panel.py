"""More Tools geometry and cross-window pointer lifecycle from the REA specification."""
import os
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from dataclasses import replace
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from PySide6.QtCore import QEvent,QPoint,QPointF,QRect,QSize,Qt
from PySide6.QtGui import QEnterEvent,QMouseEvent
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication,QWidget

from core.more_panel_layout import more_panel_layout,more_panel_position
from ui.desktop_tools import DesktopTools
from utils.settings import Settings


class MoreLayoutTests(unittest.TestCase):
    def test_empty_one_full_and_wrapped_rows_keep_icon_and_footer_dimensions(self):
        for count,size in ((0,(84,48)),(1,(84,80)),(4,(160,80)),(5,(160,115)),(7,(160,115)),(10,(160,150))):
            with self.subTest(count=count):
                layout = more_panel_layout(count,60)
                self.assertEqual(layout.size,QSize(*size))
                self.assertEqual(layout.body,QRect(6,6,size[0]-12,size[1]-12))
                self.assertEqual(len(layout.items),count)
                self.assertTrue(all(rect.size() == QSize(31,31) for rect in layout.items))
                self.assertEqual(layout.adjust.height(),32)
                self.assertEqual(layout.adjust.right(),size[0]-13)
        layout = more_panel_layout(7,60)
        self.assertEqual(layout.items[3],QRect(117,12,31,31))
        self.assertEqual(layout.items[4],QRect(12,47,31,31))
        self.assertEqual(layout.adjust,QRect(88,71,60,32))
        self.assertEqual(layout.divider_y,78)
        self.assertIsNone(more_panel_layout(0,60).divider_y)

    def test_wide_footer_expands_panel_without_stretching_icons(self):
        layout = more_panel_layout(4,180)
        self.assertEqual(layout.size.width(),204)
        self.assertEqual(layout.items[-1],QRect(117,12,31,31))
        self.assertEqual(layout.adjust.left(),12)
        for args in ((-1,60),(1,-1)):
            with self.assertRaises(ValueError):
                more_panel_layout(*args)

    def test_anchor_center_below_owner_and_flip_on_bottom_or_overlap(self):
        area,size = QRect(0,0,800,600),QSize(160,115)
        owner = QRect(100,100,140,41)
        self.assertEqual(more_panel_position(QPoint(200,145),size,area,owner),QPoint(120,139))
        bottom_owner = QRect(100,500,140,41)
        self.assertEqual(more_panel_position(QPoint(200,545),size,area,bottom_owner),QPoint(120,387))
        self.assertEqual(more_panel_position(QPoint(200,120),size,area,owner),QPoint(120,0))

    def test_negative_origin_screen_clamping_and_inclusive_edge(self):
        area,size = QRect(-1920,-240,1920,1080),QSize(160,115)
        left = more_panel_position(QPoint(-1910,100),size,area)
        self.assertEqual(left,QPoint(-1920,94))
        right = more_panel_position(QPoint(-1,300),size,area)
        self.assertEqual(right,QPoint(-161,294))
        high = more_panel_position(QPoint(-900,-300),size,area)
        self.assertEqual(high.y(),-240)
        for point in (left,right,high):
            self.assertTrue(area.contains(QRect(point,size)))
        self.assertEqual(more_panel_position(QPoint(0,0),QSize(100,100),QRect(-10,-20,40,50)),QPoint(-10,-20))


class ClickSink(QWidget):
    def __init__(self):
        super().__init__()
        self.received = False

    def mousePressEvent(self,event):
        self.received = True
        event.accept()


class MorePanelTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1]/'work',prefix='more-test-')
        self.env = patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name})
        self.env.start()
        self.entry = DesktopTools(Settings(desktop_toolbar_mode=0))
        self.entry.ball.move(100,150)
        self.app.processEvents()
        self.entry.expand()

    def tearDown(self):
        self.entry.shutdown()
        self.entry.deleteLater()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def enter(self,widget):
        pos = QPointF(widget.rect().center())
        event = QEnterEvent(pos,pos,QPointF(widget.mapToGlobal(pos.toPoint())))
        self.app.sendEvent(widget,event)

    def test_hover_opens_icon_panel_without_focusing_and_click_collapses_floating_strip(self):
        self.enter(self.entry.more_button)
        panel = self.entry.more_panel
        self.assertTrue(panel.isVisible())
        self.assertTrue(panel.testAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating))
        self.assertTrue(panel.windowFlags() & Qt.WindowType.WindowDoesNotAcceptFocus)
        self.assertEqual(
            panel.keys,
            ('ocr','longScreenshot','gif','translate','documentRecognition','tableRecognition','formulaRecognition'),
        )
        self.assertEqual(panel.buttons[0].size(),QSize(31,31))
        self.assertFalse(panel.buttons[0].with_label)
        self.assertEqual(panel.buttons[0].toolTip(),'文本识别')
        self.entry.more_button.click()
        self.assertFalse(panel.isVisible())
        self.assertFalse(self.entry.strip.expanded)
        self.assertTrue(self.entry.strip.isVisible())
        self.entry.strip.expansion_animation.setCurrentTime(200)
        self.assertFalse(self.entry.strip.isVisible())
        self.assertTrue(self.entry.ball.isVisible())

    def test_fixed_toolbar_more_click_only_closes_child_panel(self):
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=1))
        self.enter(self.entry.more_button)
        self.assertTrue(self.entry.more_panel.isVisible())
        self.entry.more_button.click()
        self.assertFalse(self.entry.more_panel.isVisible())
        self.assertTrue(self.entry.strip.isVisible())

    def test_crossing_from_more_button_into_panel_survives_button_leave_timer(self):
        self.enter(self.entry.more_button)
        self.entry.more_button.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,False)
        self.app.sendEvent(self.entry.more_button,QEvent(QEvent.Type.Leave))
        self.assertEqual(self.entry.more_hover_timer.interval(),100)
        self.assertTrue(self.entry.more_hover_timer.isActive())
        self.enter(self.entry.more_panel)
        QTest.qWait(130)
        self.assertTrue(self.entry.more_panel.isVisible())

    def test_button_leave_closes_after_grace_period_when_neither_surface_is_hovered(self):
        self.enter(self.entry.more_button)
        self.entry.more_button.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,False)
        self.app.sendEvent(self.entry.more_button,QEvent(QEvent.Type.Leave))
        self.entry.more_panel.pointer_inside = False
        QTest.qWait(25)
        self.assertTrue(self.entry.more_panel.isVisible())
        QTest.qWait(110)
        self.assertFalse(self.entry.more_panel.isVisible())

    def test_panel_reentry_cancels_own_leave_timer_and_subsequent_leave_closes(self):
        self.enter(self.entry.more_button)
        panel = self.entry.more_panel
        self.enter(panel)
        self.app.sendEvent(panel,QEvent(QEvent.Type.Leave))
        self.assertEqual(panel.leave_timer.interval(),100)
        self.assertTrue(panel.leave_timer.isActive())
        self.enter(panel)
        QTest.qWait(130)
        self.assertTrue(panel.isVisible())
        self.app.sendEvent(panel,QEvent(QEvent.Type.Leave))
        QTest.qWait(130)
        self.assertFalse(panel.isVisible())

    def test_outside_application_click_closes_panel_and_reaches_target_widget(self):
        self.entry.show_more()
        sink = ClickSink()
        try:
            event = QMouseEvent(QEvent.Type.MouseButtonPress,QPointF(5,5),QPointF(2000,2000),
                                Qt.MouseButton.LeftButton,Qt.MouseButton.LeftButton,Qt.KeyboardModifier.NoModifier)
            self.app.sendEvent(sink,event)
            self.assertTrue(sink.received)
            self.assertFalse(self.entry.more_panel.isVisible())
        finally:
            sink.deleteLater()

    def test_press_within_owner_does_not_close_panel_before_button_dispatch(self):
        self.entry.show_more()
        point = self.entry.more_button.mapToGlobal(self.entry.more_button.rect().center())
        event = QMouseEvent(QEvent.Type.MouseButtonPress,QPointF(15,15),QPointF(point),
                            Qt.MouseButton.LeftButton,Qt.MouseButton.LeftButton,Qt.KeyboardModifier.NoModifier)
        self.assertFalse(self.entry.more_panel.eventFilter(self.entry.more_button,event))
        self.assertTrue(self.entry.more_panel.isVisible())

    def test_parent_hide_clears_panel_down_hover_and_delayed_callbacks(self):
        self.entry.show_more()
        panel = self.entry.more_panel
        panel.buttons[0].setDown(True)
        panel.buttons[0].setAttribute(Qt.WidgetAttribute.WA_UnderMouse,True)
        panel.leave_timer.start()
        self.entry.strip.hide()
        self.assertFalse(panel.isVisible())
        self.assertFalse(panel.buttons[0].isDown())
        self.assertFalse(panel.buttons[0].underMouse())
        self.assertFalse(panel.leave_timer.isActive())
        self.assertFalse(panel.pointer_inside)

    def test_action_dispatches_once_and_adjust_hides_before_customizer_opens(self):
        self.entry.show_more()
        seen = []
        self.entry.action_requested.connect(seen.append)
        next(button for button in self.entry.more_panel.buttons if button.key=='translate').click()
        self.assertEqual(seen,['translate'])
        self.assertFalse(self.entry.more_panel.isVisible())
        self.entry.expand()
        self.entry.show_more()
        closed_at_adjust = []
        self.entry.more_panel.adjust_requested.connect(lambda:closed_at_adjust.append(not self.entry.more_panel.isVisible()))
        self.entry.more_panel.adjust_button.click()
        self.assertEqual(closed_at_adjust,[True])
        self.assertIsNotNone(self.entry.options)
        self.assertTrue(self.entry.options.isVisible())
        self.entry.options.reject()

    def test_settings_order_empty_more_and_capture_hide_do_not_leave_old_buttons(self):
        self.entry.show_more()
        self.entry.apply_settings(replace(self.entry.settings,desktop_always_show='',
                                         desktop_more='pin,translate,screenshot,delayScreenshot'))
        self.assertFalse(self.entry.more_panel.isVisible())
        self.assertEqual(
            self.entry.more_panel.keys,
            ('pin','translate','screenshot','delayScreenshot','ocr','longScreenshot','gif','documentRecognition','tableRecognition','formulaRecognition'),
        )
        self.assertEqual(self.entry.more_panel.buttons[3].geometry(),QRect(117,12,31,31))
        self.assertEqual(self.entry.more_panel.buttons[4].geometry(),QRect(12,47,31,31))
        self.entry.expand()
        self.entry.show_more()
        self.entry.set_capture_active(True)
        self.assertFalse(self.entry.more_panel.isVisible())
        self.entry.set_capture_active(False)
        self.entry.apply_settings(
            replace(
                self.entry.settings,
                desktop_always_show='pin,translate,screenshot,delayScreenshot,ocr,longScreenshot,gif,documentRecognition,tableRecognition,formulaRecognition',
                desktop_more='',
            )
        )
        self.assertEqual(self.entry.more_panel.keys,())
        self.entry.expand()
        self.entry.show_more()
        self.assertTrue(self.entry.more_panel.isVisible())
        self.assertTrue(self.entry.more_panel.adjust_button.isVisible())
        self.assertEqual(self.entry.more_panel.height(),48)

    def test_shutdown_removes_app_filter_and_stops_both_leave_timers(self):
        self.entry.show_more()
        self.entry.more_hover_timer.start()
        self.entry.more_panel.leave_timer.start()
        self.entry.shutdown()
        self.assertFalse(self.entry.more_hover_timer.isActive())
        self.assertFalse(self.entry.more_panel.leave_timer.isActive())
        self.assertTrue(self.entry.more_panel._disposed)
        self.entry.show_more()
        self.assertFalse(self.entry.more_panel.isVisible())

    def test_late_callbacks_after_native_window_deletion_do_not_reopen_tools(self):
        self.entry.show_more()
        panel = self.entry.more_panel
        self.entry.shutdown()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.entry.close_more_after_button_leave()
        self.entry.more_clicked()
        self.entry.open_options()
        panel.close_after_leave()
        panel.adjust()
        panel.trigger('translate')
        self.assertIsNone(self.entry.options)
