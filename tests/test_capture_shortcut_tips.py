"""Tests for Screenshot/showShortCutTips (capture_shortcut_tips & ShortcutTipsWidget)."""
from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QVariantAnimation, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent
from PySide6.QtWidgets import QApplication, QMessageBox

from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.magnifier import MagnifierOptions, magnifier_hints
from core.settings_transfer import export_settings, import_settings
from core.shortcut_tips import shortcut_tip_rows, shortcut_tips_corner_rect
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class ShortcutTipsCoreTests(unittest.TestCase):
    def test_stage_and_preference_filtering_of_tip_rows(self):
        disabled = Settings(capture_shortcut_tips=False)
        self.assertEqual(shortcut_tip_rows(disabled, has_selection=False), ())
        self.assertEqual(shortcut_tip_rows(disabled, has_selection=True), ())

        pre_full = Settings(element_detection=2, capture_wheel_functions=3, capture_auxiliary_timing=1)
        pre_rows = shortcut_tip_rows(pre_full, has_selection=False)
        pre_descs = [desc for _, desc in pre_rows]
        self.assertIn("切换父/子界面元素", pre_descs)
        self.assertIn("显示/隐藏辅助线", pre_descs)

        pre_window_only = Settings(element_detection=1, capture_wheel_functions=3, capture_auxiliary_timing=0)
        pre_win_descs = [desc for _, desc in shortcut_tip_rows(pre_window_only, has_selection=False)]
        self.assertNotIn("切换父/子界面元素", pre_win_descs)
        self.assertNotIn("显示/隐藏辅助线", pre_win_descs)

        sel_rows = shortcut_tip_rows(Settings(capture_wheel_functions=3), has_selection=True, active_tool=None)
        sel_descs = [desc for _, desc in sel_rows]
        self.assertIn("调整选区大小", sel_descs)
        self.assertIn("贴图到屏幕", sel_descs)

        sel_no_wheel = shortcut_tip_rows(Settings(capture_wheel_functions=1), has_selection=True, active_tool=None)
        self.assertNotIn("调整选区大小", [desc for _, desc in sel_no_wheel])

        mark_rows = shortcut_tip_rows(Settings(), has_selection=True, active_tool="pencil")
        mark_descs = [desc for _, desc in mark_rows]
        self.assertIn("撤销 / 重做标注", mark_descs)
        self.assertIn("清空全部标注", mark_descs)

    def test_four_corner_order_bl_tl_tr_br_and_full_screen_hide(self):
        screen = PixelRect(0, 0, 800, 600)
        size = (200, 120)

        # 1. Default corner is Bottom-Left with 10px margin: (10, 600 - 10 - 120 = 470)
        bl = PixelRect(10, 470, 200, 120)
        tl = PixelRect(10, 10, 200, 120)
        tr = PixelRect(590, 10, 200, 120)
        br = PixelRect(590, 470, 200, 120)

        self.assertEqual(shortcut_tips_corner_rect(screen, size, (400, 300)), bl)

        # 2. Cursor inside BL flips to TL.
        self.assertEqual(shortcut_tips_corner_rect(screen, size, (50, 500)), tl)

        # 3. Pre-selection (avoid_enabled=False) ignores hover obstacle in BL.
        self.assertEqual(
            shortcut_tips_corner_rect(screen, size, (400, 300), (PixelRect(0, 450, 300, 150),), avoid_enabled=False),
            bl,
        )

        # 4. Confirmed selection (avoid_enabled=True): BL blocked by selection & TL blocked by cursor -> TR.
        self.assertEqual(
            shortcut_tips_corner_rect(screen, size, (30, 30), (PixelRect(0, 450, 300, 150),), avoid_enabled=True),
            tr,
        )

        # 5. BL, TL, TR blocked -> BR.
        self.assertEqual(
            shortcut_tips_corner_rect(
                screen,
                size,
                (650, 50),
                (PixelRect(0, 0, 250, 600),),
                avoid_enabled=True,
            ),
            br,
        )

        # 6. Full-screen selection blocks all four corners -> None (auto-hide).
        self.assertIsNone(
            shortcut_tips_corner_rect(screen, size, (400, 300), (screen,), avoid_enabled=True)
        )

        # 7. Screen smaller than panel + margins -> None.
        self.assertIsNone(shortcut_tips_corner_rect(PixelRect(0, 0, 180, 100), size, (90, 50)))


class ShortcutTipsSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1] / "work", prefix="tips-cfg-")
        self.root = Path(self.temp.name)
        self.env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env.start()
        self.dialogs = []

    def tearDown(self):
        for dialog in self.dialogs:
            dialog.close()
            dialog.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_settings_validation_persistence_transfer_and_independence_from_magnifier_tips(self):
        defaults = Settings()
        self.assertTrue(defaults.capture_shortcut_tips)
        raw_defaults = json.loads(
            (Path(__file__).resolve().parents[1] / "config" / "defaults.json").read_text(encoding="utf-8")
        )
        self.assertTrue(raw_defaults["capture_shortcut_tips"])

        for bad_value in ("no", 0, None):
            with self.subTest(bad_value=bad_value), self.assertRaises(ValueError):
                replace(defaults, capture_shortcut_tips=bad_value).validate()

        saved = Settings(capture_shortcut_tips=False, magnifier_shortcut_tips=True, desktop_toolbar_mode=0)
        saved.save()
        loaded = Settings.load()
        self.assertFalse(loaded.capture_shortcut_tips)
        self.assertTrue(loaded.magnifier_shortcut_tips)
        self.assertTrue(len(magnifier_hints(MagnifierOptions.from_settings(loaded), True)) > 0)

        profile = self.root / "tips-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertFalse(imported.capture_shortcut_tips)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

        dialog = SettingsDialog(Settings(capture_shortcut_tips=False, settings_nondefault_plain=False))
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)

        box = dialog.extra_controls["capture_shortcut_tips"]
        mag_box = dialog.extra_controls["magnifier_shortcut_tips"]
        self.assertFalse(box.isChecked())
        self.assertTrue(mag_box.isChecked())
        self.assertTrue(box.font().bold())

        box.setChecked(True)
        self.assertTrue(emitted[-1].capture_shortcut_tips)
        self.assertFalse(box.font().bold())

        box.setChecked(False)
        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertTrue(dialog.candidate().capture_shortcut_tips)


class ShortcutTipsOverlayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        geometry = self.app.primaryScreen().geometry()
        self.width = max(700, geometry.width())
        self.height = max(550, geometry.height())
        self.mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, self.width, self.height),
            PixelRect(geometry.x(), geometry.y(), self.width, self.height),
            1,
        )
        self.image = QImage(self.width, self.height, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#1e293b"))
        self.sessions = []

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def make_session(self, cursor=(400, 300), selection=None, **pref_overrides):
        prefs = Settings(element_detection=2, **pref_overrides)
        with patch("ui.overlay.cursor_position", return_value=cursor):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image.copy(), "synthetic")],
                10_000_000,
                preferences=prefs,
            )
            if selection is not None:
                session.selection = selection
            session.show()
            if selection is not None:
                session.show_selection_tools()
        session.timer.stop()
        self.app.processEvents()
        self.sessions.append(session)
        return session

    def test_overlay_renders_switches_corners_and_hides_on_fullscreen_or_disable(self):
        session = self.make_session(cursor=(400, 300), capture_shortcut_tips=True, capture_switch_animation=True)
        win = session.windows[0]
        tips = win.shortcut_tips

        self.assertTrue(tips.isVisible())
        self.assertTrue(tips.testAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents))
        self.assertEqual(tips.target_rect.x, 10)
        self.assertEqual(tips.target_rect.y, win.height() - 10 - tips.height())

        # Offscreen render sanity check
        rendered = tips.grab()
        self.assertFalse(rendered.isNull())

        # Move cursor into Bottom-Left corner -> animates toward Top-Left (10, 10).
        session.cursor = (20, win.height() - 20)
        win.place_magnifier()
        self.assertEqual((tips.target_rect.x, tips.target_rect.y), (10, 10))
        self.assertEqual(tips._move_anim.state(), QVariantAnimation.State.Running)

        # Entering selection and active tool updates displayed tip rows; full-screen selection hides panel.
        session.selection = PixelRect(250, 200, 150, 100)
        session.set_active_tool("pencil")
        self.assertIn("清空全部标注", [desc for _, desc in tips.rows])

        self.app.sendEvent(win, QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_A, Qt.KeyboardModifier.ControlModifier))
        self.app.processEvents()
        self.assertFalse(tips.isVisible())

        # Disabled capture_shortcut_tips hides corner panel while keeping magnifier active.
        session2 = self.make_session(
            cursor=(300, 250),
            capture_shortcut_tips=False,
            capture_show_magnifier=True,
            magnifier_shortcut_tips=True,
        )
        win2 = session2.windows[0]
        self.assertFalse(win2.shortcut_tips.isVisible())
        self.assertTrue(win2.magnifier.isVisible())


if __name__ == "__main__":
    unittest.main()
