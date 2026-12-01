"""Stable state shadows, direct settings and untouched authored image pixels."""
import os,tempfile,unittest
from dataclasses import replace
from pathlib import Path
from unittest.mock import patch
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from PySide6.QtCore import QEvent,Qt
from PySide6.QtGui import QColor,QImage,QPalette
from PySide6.QtWidgets import QApplication
from core.settings_transfer import export_settings,import_settings
from ui.pin import PinWindow
from ui.pin_shadow import SHADOW_MARGIN,_shadow_tile,shadow_backdrop,state_shadow_color
from ui.settings_panel import SettingsDialog
from utils.settings import Settings,data_directory


class PinStateColorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([]);cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(dir=data_directory().parent/'work',prefix='pin-color-')
        self.env=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name});self.env.start()
        self.widgets=[]

    def tearDown(self):
        for widget in self.widgets:widget.close()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete);self.app.processEvents()
        self.env.stop();self.temp.cleanup()

    def test_priority_is_through_then_active_locked_theme_then_inactive_display_mode(self):
        for active in (False,True):
            for locked in (False,True):
                for through in (False,True):
                    for thumbnail in (False,True):
                        color=state_shadow_color(active=active,locked=locked,through=through,
                            thumbnail=thumbnail,theme=QColor('#ff2266aa'),lock='#ccff8800',penetration='#784caf50')
                        expected=('#784caf50' if through else '#ccff8800' if active and locked else
                            '#ff2266aa' if active else '#ff969696' if thumbnail else '#ff646464')
                        self.assertEqual(color,QColor(expected))

    def test_settings_restore_each_field_only_and_roundtrip_preserves_rgba_and_icon_mode(self):
        original=Settings(desktop_toolbar_mode=0,capture_mask_color='#ab112233')
        dialog=SettingsDialog(original);self.widgets.append(dialog)
        lock=dialog.extra_controls['pin_lock_color'];through=dialog.extra_controls['pin_through_shadow_color']
        self.assertEqual(lock.value(),'#ffff9800');self.assertEqual(through.value(),'#784caf50')
        self.assertFalse(lock.restore_button.isEnabled());self.assertFalse(through.restore_button.isEnabled())
        lock.setValue('#80445566');through.setValue('#12345678')
        candidate=dialog.candidate();candidate.save();loaded=Settings.load()
        self.assertEqual((loaded.pin_lock_color,loaded.pin_through_shadow_color),('#80445566','#12345678'))
        target=Path(self.temp.name)/'profile.json';export_settings(candidate,target)
        imported=import_settings(target,original)
        self.assertEqual(imported.pin_lock_color,candidate.pin_lock_color)
        self.assertEqual(imported.pin_through_shadow_color,candidate.pin_through_shadow_color)
        events=[];dialog.settings_changed.connect(events.append);lock.restore_button.click()
        self.assertEqual(len(events),1);restored=dialog.candidate()
        self.assertEqual(restored.pin_lock_color,'#ffff9800');self.assertEqual(restored.pin_through_shadow_color,'#12345678')
        self.assertEqual(restored.capture_mask_color,original.capture_mask_color)
        self.assertEqual((restored.desktop_toolbar_mode,restored.glass_effect),(0,'liquid'))
        through.restore_button.click();self.assertFalse(through.restore_button.isEnabled())
        for field in ('pin_lock_color','pin_through_shadow_color'):
            for invalid in ('#fff','#123456','transparent','#zz112233',123,None):
                with self.assertRaises(ValueError):replace(Settings(),**{field:invalid}).validate()

    def test_shadow_has_only_outer_pixels_and_alpha_is_applied_before_and_after_blur(self):
        for dpr in (1.,1.25,2.):
            width,height=230,150
            opaque=shadow_backdrop(width,height,dpr,QColor('#ff4caf50')).toImage()
            alpha=shadow_backdrop(width,height,dpr,QColor('#784caf50')).toImage()
            disabled=shadow_backdrop(width,height,dpr,QColor('#ff4caf50'),enabled=False).toImage()
            clear=shadow_backdrop(width,height,dpr,QColor('#004caf50')).toImage()
            self.assertEqual(opaque.devicePixelRatio(),dpr)
            x=round(width*dpr/2)
            maximum=max(opaque.pixelColor(x,y).alpha() for y in range(round(SHADOW_MARGIN*dpr)))
            faded=max(alpha.pixelColor(x,y).alpha() for y in range(round(SHADOW_MARGIN*dpr)))
            self.assertGreater(maximum,0)
            # Integer premultiplication and Qt's fixed-point blur can differ
            # by a few levels; a single alpha application is much larger.
            self.assertAlmostEqual(faded,maximum*(120/255)**2,delta=3)
            for image in (opaque,alpha):
                self.assertEqual(image.pixelColor(x,round(60*dpr)).alpha(),0)
                self.assertEqual(image.pixelColor(round(60*dpr),round(60*dpr)).alpha(),0)
            for image in (disabled,clear):
                self.assertEqual(sum(image.constBits()),0)

    def test_cache_and_small_content_do_not_allocate_source_sized_blur_tiles(self):
        _shadow_tile.cache_clear()
        large=shadow_backdrop(1030,730,1.,QColor('#ffff9800'))
        self.assertEqual(large.size().toTuple(),(1030,730))
        before=_shadow_tile.cache_info();shadow_backdrop(4030,2030,1.,QColor('#ffff9800'))
        self.assertEqual(_shadow_tile.cache_info().misses,before.misses)
        self.assertGreater(_shadow_tile.cache_info().hits,before.hits)
        for content in (1,2,3,10,30):
            image=shadow_backdrop(30+content,30+content,1.,QColor('#ffff9800')).toImage()
            self.assertEqual(image.pixelColor(15,15).alpha(),0)
            self.assertGreater(max(image.pixelColor(x,14).alpha() for x in range(image.width())),0)

    def test_pin_refreshes_state_color_without_tinting_transparent_or_opaque_source(self):
        source=QImage(120,80,QImage.Format.Format_ARGB32_Premultiplied);source.fill(Qt.GlobalColor.transparent)
        source.setPixelColor(40,40,QColor('#ff123456'))
        prefs=Settings(desktop_toolbar_mode=0,pin_through_toolbar=False)
        pin=PinWindow(source,preferences=prefs);self.widgets.append(pin)
        pin.setAttribute(Qt.WidgetAttribute.WA_ShowWithoutActivating)
        pin.setWindowFlag(Qt.WindowType.WindowDoesNotAcceptFocus)
        pin.move(-30000,-30000);pin.set_zoom(1.)
        self.assertEqual(pin.MARGIN,15)
        with patch.object(pin,'isActiveWindow',return_value=True):
            pin.set_locked(True);self.assertEqual(pin._shadow_color(),QColor('#ffff9800'))
            old=pin._backdrop_pixmap().cacheKey()
            pin.set_preferences(replace(prefs,pin_lock_color='#ffcc22ff'))
            self.assertEqual(pin._shadow_color(),QColor('#ffcc22ff'))
            self.assertNotEqual(pin._backdrop_pixmap().cacheKey(),old)
            pin.click_through=True;self.assertEqual(pin._shadow_color(),QColor('#784caf50'))
            pin.click_through=False;pin.set_locked(False)
            palette=QPalette(pin.palette());palette.setColor(QPalette.ColorRole.Highlight,QColor('#ff224466'))
            pin.setPalette(palette);self.assertEqual(pin._shadow_color(),QColor('#ff224466'))
        with patch.object(pin,'isActiveWindow',return_value=False):
            pin.set_locked(True);self.assertEqual(pin._shadow_color(),QColor('#ff646464'))
            self.assertIsNotNone(pin._backdrop_pixmap())
            pin.changeEvent(QEvent(QEvent.Type.ActivationChange));self.assertIsNone(pin._backdrop_cache)
        rendered=pin.grab().toImage()
        self.assertEqual(rendered.pixelColor(pin.MARGIN+20,pin.MARGIN+20).alpha(),0)
        self.assertEqual(rendered.pixelColor(pin.MARGIN+40,pin.MARGIN+40),QColor('#ff123456'))
        self.assertEqual(pin.export_image(),source)
        pin.set_preferences(replace(prefs,pin_show_shadow=False))
        self.assertEqual(sum(pin._backdrop_pixmap().toImage().constBits()),0)

