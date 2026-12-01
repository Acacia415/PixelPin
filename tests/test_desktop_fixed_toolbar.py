"""Fixed toolbar geometry, transparent header and menu/input contract."""
import os
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from dataclasses import replace
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from PySide6.QtCore import QEvent,QPoint,QPointF,QRect,QSize,Qt
from PySide6.QtGui import QContextMenuEvent,QEnterEvent,QImage,QMouseEvent,QPainter
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication
from core.fixed_toolbar_layout import fixed_toolbar_layout
from ui.fixed_toolbar_surface import fixed_toolbar_shadow,paint_fixed_toolbar
from ui.desktop_tools import DesktopTools
from utils.settings import Settings


class FixedToolbarTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        root=Path(__file__).resolve().parents[1]
        self.temp=tempfile.TemporaryDirectory(dir=root/'work',prefix='fixed-toolbar-')
        self.env=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name})
        self.env.start()
        self.entry=DesktopTools(Settings(desktop_toolbar_mode=2))
        self.entry.area=lambda point=None:QRect(-70000,-70000,800,600)
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=1))
        self.strip=self.entry.strip
        self.strip.move(-69700,-69800)
        self.app.processEvents()
        self.actions=[]
        self.entry.action_requested.connect(self.actions.append)
        self.menus=[]

    def tearDown(self):
        for menu in self.menus:
            menu.deleteLater()
        self.entry.shutdown()
        self.entry.deleteLater()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def mouse(self,widget,kind,button,buttons,pos):
        event=QMouseEvent(kind,QPointF(pos),QPointF(widget.mapToGlobal(pos)),
                          button,buttons,Qt.KeyboardModifier.NoModifier)
        self.app.sendEvent(widget,event)

    def record_menu(self,menu,point):
        self.menus.append(menu)
        self.menu_point=QPoint(point)

    def hover(self):
        point=QPointF(100,50)
        self.app.sendEvent(self.strip,QEnterEvent(point,point,QPointF(self.strip.mapToGlobal(point.toPoint()))))

    def test_default_geometry_has_separate_body_glyph_hit_and_sensor(self):
        layout=self.strip.fixed_layout
        self.assertEqual(self.strip.size(),QSize(259,99))
        self.assertEqual(layout.body,QRect(20,31,208,48))
        self.assertEqual(self.entry.strip_ball.geometry(),QRect(20,31,48,48))
        self.assertEqual(layout.logo,QRect(27,38,34,34))
        self.assertEqual([b.geometry() for b in self.strip.buttons],
                         [QRect(x,39,31,31) for x in (80,115,150,185)])
        self.assertEqual(layout.close,QRect(225,20,14,14))
        self.assertEqual(self.strip.close_button.geometry(),QRect(223,18,18,18))
        self.assertEqual(layout.close_sensor,QRect(221,16,22,22))
        self.assertFalse(layout.close_hit.contains(layout.close_sensor.topLeft()))

    def test_button_counts_keep_header_and_body_height_without_stretching_icons(self):
        for count,width in ((0,123),(1,154),(4,259),(11,504)):
            layout=fixed_toolbar_layout(count)
            self.assertEqual(layout.size,QSize(width,99))
            self.assertEqual(layout.body.height(),48)
            self.assertTrue(all(r.size()==QSize(31,31) for r in layout.buttons))
            self.assertTrue(all(layout.body.contains(r) for r in layout.buttons))
        for args in ((-1,), (1,-1)):
            with self.assertRaises(ValueError):
                fixed_toolbar_layout(*args)
        with self.assertRaises(ValueError):
            fixed_toolbar_layout(0).more_anchor()

    def test_surface_preserves_transparent_margins_and_split_light_material(self):
        layout=self.strip.fixed_layout
        image=QImage(layout.size,QImage.Format.Format_ARGB32_Premultiplied)
        image.fill(Qt.GlobalColor.transparent)
        painter=QPainter(image)
        paint_fixed_toolbar(painter,layout,'solid',fixed_toolbar_shadow(layout))
        painter.end()
        self.assertEqual(image.pixelColor(0,0).alpha(),0)
        self.assertEqual(image.pixelColor(250,10).alpha(),0)
        self.assertEqual(image.pixelColor(225,20).alpha(),1)
        self.assertGreater(image.pixelColor(44,55).lightness(),image.pixelColor(205,55).lightness())
        self.assertGreater(image.pixelColor(17,55).alpha(),0)
        self.assertEqual(image.pixelColor(44,55).alpha(),255)

    def test_shadow_is_dpr_aware_cached_and_does_not_fill_body(self):
        layout=self.strip.fixed_layout
        alphas=[]
        for ratio in (1.,2.):
            shadow=fixed_toolbar_shadow(layout,ratio)
            self.assertEqual(shadow.size(),QSize(int(259*ratio),int(99*ratio)))
            self.assertEqual(shadow.devicePixelRatioF(),ratio)
            image=shadow.toImage()
            self.assertEqual(image.pixelColor(int(100*ratio),int(55*ratio)).alpha(),0)
            alphas.append(image.pixelColor(int(17*ratio),int(55*ratio)).alpha())
        self.assertGreater(min(alphas),0)
        self.assertLess(abs(alphas[0]-alphas[1]),8)
        first=self.strip.shadow_pixmap()
        self.assertIs(first,self.strip.shadow_pixmap())
        with patch.object(self.strip,'devicePixelRatioF',return_value=2.):
            self.assertEqual(self.strip.shadow_pixmap().devicePixelRatioF(),2.)
            self.assertIsNot(first,self.strip.shadow_pixmap())

    def test_close_glyph_appears_on_parent_hover_and_changes_to_red(self):
        self.strip.header_hovered=False
        self.strip.close_button.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,False)
        quiet=self.strip.grab().toImage()
        self.hover()
        normal=self.strip.grab().toImage()
        self.strip.close_button.setAttribute(Qt.WidgetAttribute.WA_UnderMouse,True)
        hot=self.strip.grab().toImage()
        self.assertLess(quiet.pixelColor(230,25).alpha(),5)
        self.assertGreater(normal.pixelColor(230,25).alpha(),100)
        self.assertEqual(normal.pixelColor(230,25).red(),normal.pixelColor(230,25).green())
        self.assertGreater(hot.pixelColor(230,25).red(),hot.pixelColor(230,25).green())
        self.app.sendEvent(self.strip,QEvent(QEvent.Type.Leave))
        self.assertFalse(self.strip.header_hovered)
        self.assertLess(self.strip.grab().toImage().pixelColor(230,25).alpha(),5)

    def test_close_click_opens_existing_menu_at_glyph_corner_without_capture(self):
        self.hover()
        with patch.object(self.entry,'_exec_menu',side_effect=self.record_menu):
            QTest.mouseClick(self.strip.close_button,Qt.MouseButton.LeftButton,pos=QPoint(9,9))
        self.assertEqual(len(self.menus),1)
        self.assertEqual(self.menu_point,self.strip.mapToGlobal(QPoint(238,33)))
        self.assertIn('今日不再显示',[a.text() for a in self.menus[0].actions()])
        self.assertIn('永久关闭',[a.text() for a in self.menus[0].actions()])
        self.assertEqual(self.entry.settings.desktop_toolbar_mode,1)
        self.assertTrue(self.strip.isVisible())
        self.assertEqual(self.actions,[])

    def test_close_press_then_release_outside_cancels(self):
        self.hover()
        with patch.object(self.entry,'_exec_menu',side_effect=self.record_menu):
            QTest.mousePress(self.strip.close_button,Qt.MouseButton.LeftButton,pos=QPoint(9,9))
            QTest.mouseRelease(self.strip.close_button,Qt.MouseButton.LeftButton,pos=QPoint(-5,-5))
        self.assertEqual(self.menus,[])
        self.assertFalse(self.strip.close_button.isDown())

    def test_parent_gap_release_uses_hit_rect_not_larger_sensor(self):
        self.hover()
        with patch.object(self.entry,'_exec_menu',side_effect=self.record_menu):
            self.mouse(self.strip,QEvent.Type.MouseButtonRelease,Qt.MouseButton.LeftButton,
                       Qt.MouseButton.NoButton,QPoint(221,16))
            self.assertEqual(self.menus,[])
            self.mouse(self.strip,QEvent.Type.MouseButtonRelease,Qt.MouseButton.LeftButton,
                       Qt.MouseButton.NoButton,QPoint(224,19))
        self.assertEqual(len(self.menus),1)
        self.assertEqual(self.actions,[])

    def test_fixed_right_press_and_context_event_do_not_duplicate_menu(self):
        point=QPoint(100,72)
        with patch.object(self.entry,'_exec_menu',side_effect=self.record_menu):
            self.mouse(self.strip,QEvent.Type.MouseButtonPress,Qt.MouseButton.RightButton,
                       Qt.MouseButton.RightButton,point)
            self.app.sendEvent(self.strip,QContextMenuEvent(QContextMenuEvent.Reason.Mouse,
                               point,self.strip.mapToGlobal(point)))
        self.assertEqual(len(self.menus),1)
        self.assertIn('自定义按钮',[a.text() for a in self.menus[0].actions()])

    def test_more_uses_body_anchor_and_avoid_region(self):
        with patch.object(self.entry.more_panel,'show_at') as show:
            self.entry.show_more()
        anchor,area,avoid=show.call_args.args
        self.assertEqual(anchor,self.strip.mapToGlobal(QPoint(200,83)))
        self.assertEqual(avoid,QRect(-69680,-69769,208,48))
        self.assertEqual(area,self.entry.area())

    def test_mode_switch_restores_float_layout_then_fixed_geometry(self):
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=0))
        self.assertIsNone(self.strip.fixed_layout)
        self.assertTrue(self.strip.layout.isEnabled())
        self.assertTrue(self.strip.close_button.isHidden())
        self.assertFalse(self.strip.minimumSize()==QSize(259,99))
        self.entry.apply_settings(replace(self.entry.settings,desktop_toolbar_mode=1))
        self.assertEqual(self.strip.size(),QSize(259,99))
        self.assertFalse(self.strip.layout.isEnabled())
        self.assertTrue(self.strip.close_button.isVisible())
        self.assertEqual(self.strip.get_expansion(),1.)

    def test_button_reconfiguration_updates_width_shadow_and_more_position(self):
        old=self.strip.shadow_pixmap()
        self.entry.apply_settings(replace(self.entry.settings,desktop_always_show=''))
        self.assertEqual([b.key for b in self.strip.buttons],['__more__'])
        self.assertEqual(self.strip.size(),QSize(154,99))
        self.assertEqual(self.entry.more_button.geometry(),QRect(80,39,31,31))
        self.assertIsNot(old,self.strip.shadow_pixmap())

    def test_capture_hides_pressed_close_and_cancels_late_release(self):
        self.hover()
        QTest.mousePress(self.strip.close_button,Qt.MouseButton.LeftButton,pos=QPoint(9,9))
        self.entry.set_capture_active(True)
        self.assertFalse(self.strip.isVisible())
        self.assertFalse(self.strip.close_button.isDown())
        self.assertFalse(self.strip.header_hovered)
        self.entry.set_capture_active(False)
        with patch.object(self.entry,'_exec_menu',side_effect=self.record_menu):
            QTest.mouseRelease(self.strip.close_button,Qt.MouseButton.LeftButton,pos=QPoint(9,9))
        self.assertEqual(self.menus,[])
        self.assertEqual(self.actions,[])
        self.assertEqual(self.strip.get_expansion(),1.)

    def test_no_native_full_window_surface_or_system_shadow(self):
        self.assertFalse(self.strip.native_backdrop_enabled)
        self.assertTrue(self.strip.windowFlags() & Qt.WindowType.NoDropShadowWindowHint)
        self.assertTrue(self.strip.testAttribute(Qt.WidgetAttribute.WA_TranslucentBackground))

