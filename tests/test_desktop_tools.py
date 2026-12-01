"""Desktop entry lifecycle, geometry, persistence and real controller dispatch."""
import os
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from dataclasses import replace
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from PySide6.QtCore import QDate, QDateTime, QEvent, QModelIndex, QPoint, QPointF, QRect, QSize, Qt, QTime, QTimeZone, QTimer
from PySide6.QtGui import QEnterEvent
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication, QDialog
from core.desktop_tools import DesktopPositionStore, action_groups, edge_dock_target, next_day_midnight, popup_position, process_matches
from ui.desktop_tools import DesktopCloseConfirmDialog, DesktopTools
from ui.settings_panel import SettingsDialog
from utils.settings import Settings


class DesktopToolsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1]/'work',prefix='desktop-test-')
        self.env = patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name})
        self.env.start()
        self.entry = DesktopTools(Settings(desktop_toolbar_mode=0))
        self.app.processEvents()

    def tearDown(self):
        self.entry.shutdown()
        self.entry.deleteLater()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_mode_switches_have_one_persistent_entry_and_restore_position(self):
        self.assertTrue(self.entry.ball.isVisible())
        self.entry.ball.move(150,180)
        self.entry.position_finished(QPoint(150,180))
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=1))
        self.assertFalse(self.entry.ball.isVisible())
        self.assertTrue(self.entry.strip.isVisible())
        self.assertEqual(self.entry.strip_ball.size(),QSize(48,48))
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=0))
        self.assertEqual(self.entry.ball.pos(),QPoint(150,180))
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=2))
        self.assertFalse(self.entry.ball.isVisible())
        self.assertFalse(self.entry.strip.isVisible())

    def test_independent_hide_reasons_do_not_restore_over_another_reason(self):
        self.entry.expand()
        self.entry.toggle_more()
        self.entry.set_hidden('fullscreen',True)
        self.entry.set_capture_active(True)
        self.assertFalse(self.entry.more_panel.isVisible())
        self.entry.set_capture_active(False)
        self.assertFalse(self.entry.ball.isVisible())
        self.entry.set_hidden('fullscreen',False)
        self.assertTrue(self.entry.ball.isVisible())
        self.assertFalse(self.entry.strip.isVisible())

    def test_disabling_capture_hide_or_fullscreen_hide_applies_immediately(self):
        self.entry.set_capture_active(True)
        self.entry.set_hidden('fullscreen',True)
        self.entry.apply_settings(replace(self.entry.settings,desktop_hide_screenshot=False,desktop_hide_fullscreen=False))
        self.assertTrue(self.entry.ball.isVisible())
        self.assertEqual(self.entry.hidden_reasons,set())

    def test_more_actions_dispatch_and_unsupported_actions_are_not_fake_buttons(self):
        seen = []
        self.entry.action_requested.connect(seen.append)
        self.entry.expand()
        self.entry.toggle_more()
        self.assertTrue(self.entry.more_panel.isVisible())
        buttons = self.entry.more_panel.findChildren(__import__('ui.desktop_tools',fromlist=['DesktopButton']).DesktopButton)
        self.assertEqual(
            {b.key for b in buttons},
            {'ocr','longScreenshot','gif','translate','documentRecognition','tableRecognition','formulaRecognition'},
        )
        next(b for b in buttons if b.key == 'translate').click()
        self.assertEqual(seen,['translate'])
        self.assertFalse(self.entry.more_panel.isVisible())
        self.entry.activate('ocr')
        self.assertEqual(seen,['translate','ocr'])
        self.entry.activate('longScreenshot')
        self.assertEqual(seen,['translate','ocr','longScreenshot'])
        self.entry.activate('gif')
        self.assertEqual(seen,['translate','ocr','longScreenshot','gif'])
        self.entry.activate('documentRecognition')
        self.entry.activate('tableRecognition')
        self.entry.activate('formulaRecognition')
        self.assertEqual(
            seen,
            ['translate','ocr','longScreenshot','gif','documentRecognition','tableRecognition','formulaRecognition'],
        )

    def test_drag_does_not_trigger_capture_and_persists_position(self):
        ball = self.entry.ball
        seen = []
        self.entry.action_requested.connect(seen.append)
        ball.move(100,100)
        QTest.mousePress(ball,Qt.MouseButton.LeftButton,pos=QPoint(52,52))
        QTest.mouseMove(ball,QPoint(72,62))
        QTest.mouseRelease(ball,Qt.MouseButton.LeftButton,pos=QPoint(72,62))
        self.assertEqual(seen,[])
        self.assertEqual(self.entry.store.load(0),ball.pos())

    def test_hover_expands_inward_and_keeps_controls_in_work_area(self):
        self.entry.ball.move(600,200)
        self.entry.expand()
        self.assertTrue(self.entry.strip.isVisible())
        self.assertTrue(self.entry.area().contains(self.entry.strip.geometry()))
        self.entry.set_capture_active(True)
        self.entry.expand()
        self.assertFalse(self.entry.strip.isVisible())

    def test_group_normalization_removes_unknowns_and_duplicate_assignments(self):
        a,b,c = action_groups('pin,pin,unknown','pin,translate','translate,screenshot')
        self.assertEqual(a,['pin'])
        self.assertEqual(c,['screenshot'])
        self.assertEqual(b[0],'translate')
        self.assertEqual(len(set(a+b+c)),10)

    def test_negative_screen_popup_and_process_name_matching(self):
        area = QRect(-1920,-240,1920,1080)
        point = popup_position(QRect(-55,780,44,44),QSize(116,41),area)
        self.assertTrue(area.contains(QRect(point,QSize(116,41))))
        self.assertTrue(process_matches(r'D:\Tools\CAD\ACAD.EXE','game.exe;acad.exe'))
        self.assertFalse(process_matches(r'D:\Tools\notacad.exe','acad.exe'))

    def test_position_store_corruption_and_c_drive_guard(self):
        store = DesktopPositionStore(self.temp.name)
        store.path.write_text('not json',encoding='utf-8')
        self.assertIsNone(store.load(0))
        store.save(1,QPoint(-100,50))
        store.save(0,QPoint(200,250))
        self.assertEqual(store.load(1),QPoint(-100,50))
        with self.assertRaises(ValueError):
            DesktopPositionStore(r'C:\temp\desktop-test')

    def test_settings_editor_and_external_updates_keep_unrelated_fields(self):
        dialog = SettingsDialog(Settings())
        seen = []
        dialog.settings_changed.connect(seen.append)
        dialog.open_desktop_options()
        child = dialog._desktop_dialog
        dialog.show_position.setChecked(False)
        child.rows['translate'].choice.setCurrentIndex(0)
        child.rows['delayScreenshot'].choice.setCurrentIndex(2)
        child.commit()
        self.assertIn('translate',seen[-1].desktop_always_show)
        self.assertIn('delayScreenshot',seen[-1].desktop_always_hide)
        self.assertFalse(seen[-1].information_show_position)
        self.assertEqual(dialog.candidate().desktop_always_show,seen[-1].desktop_always_show)
        dialog.close()

    def test_invalid_desktop_settings_are_rejected(self):
        for values in ({'desktop_toolbar_mode':True},{'desktop_idle_opacity':1},{'desktop_hide_fullscreen':'yes'},
                       {'desktop_always_show':'pin\n'}):
            with self.assertRaises(ValueError):
                replace(Settings(),**values).validate()

    def test_late_capture_failure_after_windows_deleted_is_safe(self):
        self.entry.set_capture_active(True)
        self.entry.shutdown()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.entry.set_capture_active(False)
        self.entry.set_hidden('fullscreen',False)
        self.entry.shutdown()

    def test_row_reorder_preserves_choices_and_cancel_does_not_emit(self):
        from ui.desktop_tools import DesktopOptionsDialog
        dialog = DesktopOptionsDialog(Settings())
        seen = []
        dialog.settings_changed.connect(seen.append)
        self.assertTrue(dialog.listing.model().moveRow(QModelIndex(),0,QModelIndex(),3))
        dialog.rows['translate'].choice.setCurrentIndex(0)
        dialog.commit()
        self.assertEqual(seen[-1].desktop_always_show,'pin,delayScreenshot,screenshot,translate')
        second = DesktopOptionsDialog(seen[-1])
        second.settings_changed.connect(seen.append)
        second.restore_button.click()
        self.assertEqual(second.listing.item(0).data(Qt.ItemDataRole.UserRole),'screenshot')
        self.assertEqual(second.rows['translate'].choice.currentData(),1)
        second.reject()
        self.assertEqual(len(seen),1)
        dialog.deleteLater()
        second.deleteLater()

    def test_edge_threshold_all_sides_negative_work_area_and_tie_order(self):
        area = QRect(-1920,-240,1920,1080)
        positions = ((QPoint(area.left()+4,0),'left',area.left()-52),
                     (QPoint(area.right()-107,0),'right',area.right()-52),
                     (QPoint(-1000,area.top()+4),'top',area.top()-52),
                     (QPoint(-1000,area.bottom()-107),'bottom',area.bottom()-52))
        for point,edge,target in positions:
            docked,name = edge_dock_target(point,area)
            self.assertEqual(name,edge)
            self.assertEqual(docked.x() if edge in ('left','right') else docked.y(),target)
        self.assertIsNone(edge_dock_target(QPoint(area.left()+5,0),area))
        self.assertEqual(edge_dock_target(QPoint(area.right()-75,area.bottom()-75),area)[1],'right')
        self.assertEqual(edge_dock_target(QPoint(area.left()-28,area.top()-28),area)[1],'left')

    def test_idle_dock_masks_neighbor_screen_and_hover_only_opens_strip(self):
        ball = self.entry.ball
        ball.move(4,200)
        ball.hovered = False
        self.entry.strip.hide()
        with patch.object(self.entry,'area',return_value=QRect(0,0,800,800)):
            ball.fade_idle()
            self.assertTrue(ball.docked)
            self.assertEqual(ball.position_animation.duration(),300)
            ball.position_animation.setCurrentTime(300)
            self.assertEqual(ball.pos(),QPoint(-52,200))
            self.assertGreater(ball.mask().boundingRect().width(),0)
            global_mask = ball.mask().boundingRect().translated(ball.pos())
            self.assertTrue(QRect(0,0,800,800).contains(global_mask))
            event = QEnterEvent(QPointF(60,52),QPointF(60,52),QPointF(8,252))
            ball.enterEvent(event)
            self.assertEqual(ball.pos(),QPoint(-52,200))
            self.assertTrue(self.entry.strip.isVisible())
            self.assertTrue(QRect(0,0,800,800).contains(self.entry.strip.geometry()))

    def test_dragging_docked_ball_restores_origin_and_persists_free_position(self):
        ball = self.entry.ball
        ball.move(4,200)
        ball.dock(QRect(0,0,800,800))
        ball.position_animation.setCurrentTime(300)
        seen = []
        self.entry.action_requested.connect(seen.append)
        QTest.mousePress(ball,Qt.MouseButton.LeftButton,pos=QPoint(60,52))
        QTest.mouseMove(ball,QPoint(80,62))
        QTest.mouseRelease(ball,Qt.MouseButton.LeftButton,pos=QPoint(80,62))
        self.assertFalse(ball.docked)
        self.assertTrue(ball.mask().isEmpty())
        self.assertEqual(self.entry.store.load(0),ball.pos())
        self.assertEqual(seen,[])

    def test_open_panel_capture_and_fixed_toolbar_inhibit_docking(self):
        self.entry.ball.move(4,200)
        self.entry.expand()
        self.entry.dock_ball()
        self.assertFalse(self.entry.ball.docked)
        self.entry.strip.hide()
        self.entry.set_capture_active(True)
        self.entry.dock_ball()
        self.assertFalse(self.entry.ball.docked)
        self.entry.set_capture_active(False)
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=1))
        self.entry.dock_ball()
        self.assertFalse(self.entry.ball.docked)

    def test_today_hidden_survives_restart_and_expiry_preserves_other_reasons(self):
        self.entry.store.save(0,QPoint(12,200))
        self.entry.hide_for_today()
        deadline = self.entry.store.hidden_until()
        self.assertGreater(deadline,QDateTime.currentMSecsSinceEpoch())
        self.assertEqual(self.entry.settings.desktop_toolbar_mode,0)
        another = DesktopTools(self.entry.settings,store=self.entry.store)
        try:
            self.assertFalse(another.ball.isVisible())
            another.set_hidden('fullscreen',True)
            with patch('ui.desktop_tools.QDateTime') as clock:
                clock.currentMSecsSinceEpoch.return_value = deadline+1
                another.refresh_snooze()
            self.assertFalse(another.ball.isVisible())
            self.assertEqual(another.store.hidden_until(),0)
            self.assertEqual(another.store.load(0),QPoint(12,200))
            another.set_hidden('fullscreen',False)
            self.assertTrue(another.ball.isVisible())
        finally:
            another.shutdown()
            another.deleteLater()

    def test_next_midnight_respects_zone_and_dst_not_twenty_four_hours(self):
        zone = QTimeZone(b'America/New_York')
        now = QDateTime(QDate(2026,3,8),QTime(0,30),zone)
        deadline = QDateTime.fromMSecsSinceEpoch(next_day_midnight(now),zone)
        self.assertEqual(deadline.date(),QDate(2026,3,9))
        self.assertEqual(deadline.time(),QTime(0,0))
        self.assertEqual(now.secsTo(deadline),int(22.5*3600))

    def test_close_menu_shape_confirm_cancel_and_accept(self):
        menu = self.entry.build_close_menu()
        self.assertEqual([a.text() for a in menu.actions()],
                         ['今日不再显示','永久关闭','','全屏时隐藏','截图时隐藏','','工具栏模式','设置'])
        seen = []
        self.entry.settings_requested.connect(seen.append)
        with patch.object(DesktopCloseConfirmDialog,'exec',return_value=QDialog.DialogCode.Rejected):
            self.entry.confirm_permanent_close()
        self.assertEqual(seen,[])
        self.assertTrue(self.entry.ball.isVisible())
        self.entry.hide_for_today()
        with patch.object(DesktopCloseConfirmDialog,'exec',return_value=QDialog.DialogCode.Accepted):
            self.entry.confirm_permanent_close()
        self.assertEqual(seen[-1].desktop_toolbar_mode,2)
        self.assertEqual(self.entry.store.hidden_until(),0)
        menu.deleteLater()

    def test_storage_failure_does_not_silently_hide_today(self):
        errors = []
        self.entry.error.connect(errors.append)
        with patch.object(self.entry.store,'set_hidden_until',side_effect=OSError('synthetic')):
            self.entry.hide_for_today()
        self.assertTrue(errors)
        self.assertNotIn('today',self.entry.hidden_reasons)

    def test_capture_hide_preserves_docked_position_and_mode_switch_restores_origin(self):
        ball = self.entry.ball
        ball.move(4,200)
        ball.dock(QRect(0,0,800,800))
        ball.position_animation.setCurrentTime(300)
        self.entry.set_capture_active(True)
        self.entry.set_capture_active(False)
        self.assertTrue(ball.docked)
        self.assertEqual(ball.pos(),QPoint(-52,200))
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=1))
        self.assertFalse(ball.docked)
        self.assertTrue(ball.mask().isEmpty())

    def test_close_press_release_away_never_drags_or_captures(self):
        ball = self.entry.ball
        ball.hovered = True
        seen = []
        self.entry.action_requested.connect(seen.append)
        original = ball.pos()
        QTest.mousePress(ball,Qt.MouseButton.LeftButton,pos=ball.close_rect().center())
        QTest.mouseMove(ball,QPoint(52,52))
        QTest.mouseRelease(ball,Qt.MouseButton.LeftButton,pos=QPoint(52,52))
        self.assertEqual(ball.pos(),original)
        self.assertEqual(seen,[])

    def test_context_close_submenu_contains_only_two_actions(self):
        def inspect(menu,point):
            submenu = next(action.menu() for action in menu.actions() if action.text() == '关闭')
            self.assertEqual([a.text() for a in submenu.actions()],['今日不再显示','永久关闭'])
            menu.deleteLater()
        with patch.object(self.entry,'_exec_menu',side_effect=inspect):
            self.entry.context_menu(QPoint(100,100))

    def test_actual_menu_cancel_resumes_idle_without_hiding_entry(self):
        menu = self.entry.build_close_menu()
        QTimer.singleShot(0,menu.close)
        self.entry._exec_menu(menu,QPoint(100,100))
        self.assertEqual(self.entry._menu_depth,0)
        self.assertTrue(self.entry.ball.idle_timer.isActive())
        self.assertTrue(self.entry.ball.isVisible())

    def test_close_button_menu_anchors_at_cross_bottom_right(self):
        with patch.object(self.entry,'_exec_menu') as execute:
            self.entry.close_menu()
        menu,point = execute.call_args.args
        self.assertEqual(point,self.entry.ball.mapToGlobal(self.entry.ball.close_rect().bottomRight()))
        menu.deleteLater()

