"""Round 4 Track A offline regression suite: A6 (right-click & spotlight smoothness), A7 (text editor & feathered outline), A8 (frosted glass & pin restore dedup)."""
from __future__ import annotations

import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

import numpy as np
from shiboken6 import isValid
from PySide6.QtCore import QEvent, QObject, QPoint, QPointF, QRect, Qt, Signal
from PySide6.QtGui import QColor, QFontInfo, QImage, QKeyEvent, QMouseEvent, QPainter, QWheelEvent
from PySide6.QtWidgets import QApplication, QComboBox, QPlainTextEdit

from core.annotations import (
    _SPOTLIGHT_SAMPLE_CACHE,
    AnnotationStyle,
    GeometryAnnotation,
    LineAnnotation,
    SpotlightAnnotation,
    TextAnnotation,
    build_capture_cross_cursor,
    paint_annotation_items,
    render_annotations_on_image,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from core.pin_history import ClosedPinEntry, PinRecord
from main import Controller
from ui.glass import paint_frosted_overlay_panel, paint_glass
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class _DummyCapture(QObject):
    ready = Signal(object, dict)
    failed = Signal(str, dict)

    def __init__(self, app):
        super().__init__(app)

    def capture_async(self):
        pass

    def shutdown(self):
        pass


class _DummyHotkeys(QObject):
    activated = Signal(str)

    def __init__(self, app):
        super().__init__(app)
        self.status = {}

    def configure(self, capture, pin, translate="", disabled=False):
        return {}

    def configure_settings(self, settings):
        return {}

    def shutdown(self):
        pass


class Round4TrackATests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_temp = Path(__file__).resolve().parents[1] / "work" / "temp-agy"
        work_temp.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=work_temp, prefix="round4-track-a-")
        self.env_patch = patch.dict(
            os.environ,
            {
                "PIXELPIN_DATA_DIR": self.temp.name,
                "TEMP": self.temp.name,
                "TMP": self.temp.name,
            },
        )
        self.env_patch.start()
        self.sessions: list[CaptureSession] = []
        self.widgets: list = []
        self.controllers: list[Controller] = []

        screen_geo = self.app.primaryScreen().geometry()
        sw, sh = screen_geo.width(), screen_geo.height()
        self.mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, sw, sh),
            PixelRect(screen_geo.x(), screen_geo.y(), sw, sh),
            1.0,
        )
        self.base_img = QImage(sw, sh, QImage.Format.Format_ARGB32_Premultiplied)
        self.base_img.fill(QColor("#1e293b"))
        p = QPainter(self.base_img)
        for y in range(0, min(sh, 640), 16):
            for x in range(0, min(sw, 800), 16):
                if ((x // 16) + (y // 16)) % 2 == 0:
                    p.fillRect(x, y, 16, 16, QColor("#f97316"))
                else:
                    p.fillRect(x, y, 16, 16, QColor("#0ea5e9"))
        p.end()

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        for ctrl in self.controllers:
            if ctrl.session:
                ctrl.session.cancel()
            ctrl.shutdown()
            try:
                self.app.aboutToQuit.disconnect(ctrl.shutdown)
            except (RuntimeError, TypeError):
                pass
            ctrl.deleteLater()
        for w in self.widgets:
            if isValid(w):
                w.close()
                w.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        apply_theme(self.app)
        self.env_patch.stop()
        self.temp.cleanup()

    def _new_session(self, settings: Settings | None = None) -> CaptureSession:
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.base_img.copy(), "synthetic")],
                10_000_000,
                preferences=settings or Settings(capture_directory=self.temp.name, element_detection=False),
            )
        session.cursor = (120, 120)
        session.timer.stop()
        self.sessions.append(session)
        return session

    def test_a6_right_click_does_not_close_capture_but_preserves_sub_actions(self):
        session = self._new_session()
        session.show()
        window = session.windows[0]

        # 1) Right-clicking in preselection does not cancel session
        with patch("ui.overlay.cursor_position", return_value=(140, 140)):
            ev = QMouseEvent(
                QEvent.Type.MouseButtonPress,
                QPointF(140, 140),
                QPointF(140, 140),
                Qt.MouseButton.RightButton,
                Qt.MouseButton.RightButton,
                Qt.KeyboardModifier.NoModifier,
            )
            self.app.sendEvent(window, ev)
        self.assertTrue(session.active)

        # 2) Finalize selection, right-clicking inside selection or on toolbar does not cancel
        session.begin_drag((80, 80))
        session.end_drag((360, 280))
        self.assertTrue(session.active)
        with patch("ui.overlay.cursor_position", return_value=(200, 180)):
            ev2 = QMouseEvent(
                QEvent.Type.MouseButtonPress,
                QPointF(200, 180),
                QPointF(200, 180),
                Qt.MouseButton.RightButton,
                Qt.MouseButton.RightButton,
                Qt.KeyboardModifier.NoModifier,
            )
            self.app.sendEvent(window, ev2)
        self.assertTrue(session.active)

        tb_pt = window.toolbar.main_bar_rect().center()
        ev_tb = QMouseEvent(
            QEvent.Type.MouseButtonPress,
            tb_pt,
            window.toolbar.mapToGlobal(tb_pt.toPoint()).toPointF(),
            Qt.MouseButton.RightButton,
            Qt.MouseButton.RightButton,
            Qt.KeyboardModifier.NoModifier,
        )
        self.app.sendEvent(window.toolbar, ev_tb)
        self.assertTrue(session.active)

        # 3) Right-click while dragging an annotation cancels only the in-progress stroke
        session.set_active_tool("geometry")
        session.begin_annotation((100, 100), window)
        session.update_annotation((180, 170))
        self.assertTrue(session.annotation_dragging)
        with patch("ui.overlay.cursor_position", return_value=(180, 170)):
            ev_cancel_stroke = QMouseEvent(
                QEvent.Type.MouseButtonPress,
                QPointF(180, 170),
                QPointF(180, 170),
                Qt.MouseButton.RightButton,
                Qt.MouseButton.RightButton,
                Qt.KeyboardModifier.NoModifier,
            )
            self.app.sendEvent(window, ev_cancel_stroke)
        self.assertFalse(session.annotation_dragging)
        self.assertEqual(len(session.annotations.items), 0)
        self.assertTrue(session.active)

        # 4) Right-click finishes a polyline annotation without closing capture
        session.set_annotation_style(AnnotationStyle(arrow_mode="polyline"))
        session.set_active_tool("arrow")
        session.begin_annotation((110, 110), window)
        session.end_annotation((160, 130))
        session.begin_annotation((210, 120), window)
        session.end_annotation((210, 120))
        with patch("ui.overlay.cursor_position", return_value=(220, 130)):
            ev_poly = QMouseEvent(
                QEvent.Type.MouseButtonPress,
                QPointF(220, 130),
                QPointF(220, 130),
                Qt.MouseButton.RightButton,
                Qt.MouseButton.RightButton,
                Qt.KeyboardModifier.NoModifier,
            )
            self.app.sendEvent(window, ev_poly)
        self.assertTrue(session.active)
        self.assertEqual(len(session.annotations.items), 1)
        self.assertIsInstance(session.annotations.items[0], LineAnnotation)

    def test_a6_spotlight_sample_cache_and_odd_even_fill_correctness(self):
        _SPOTLIGHT_SAMPLE_CACHE.clear()
        selection = PixelRect(0, 0, 640, 480)
        prior_rect = GeometryAnnotation(
            shape="rect",
            rect=PixelRect(40, 40, 120, 90),
            color="#ff0000",
            stroke_width=3,
        )
        canvas = QImage(640, 480, QImage.Format.Format_ARGB32_Premultiplied)
        for step in range(30):
            canvas.fill(Qt.GlobalColor.transparent)
            p = QPainter(canvas)
            spot = SpotlightAnnotation(
                rect=PixelRect(60 + step * 5, 50 + step * 3, 120, 100),
                mode="magnifier",
                shape="ellipse",
                magnification=2.0,
            )
            paint_annotation_items(
                p,
                selection,
                (prior_rect, spot),
                base_image=self.base_img,
            )
            p.end()
        # Moving the spotlight 30 times reuses a single cached base composite
        self.assertEqual(len(_SPOTLIGHT_SAMPLE_CACHE), 1)

        # Verify OddEvenFill dims outside while keeping inside bright in spotlight mode
        uniform = QImage(200, 200, QImage.Format.Format_ARGB32_Premultiplied)
        uniform.fill(QColor(220, 220, 220))
        dim_spot = SpotlightAnnotation(
            rect=PixelRect(60, 60, 80, 80),
            mode="spotlight",
            shape="rect",
            show_shadow=False,
        )
        out = render_annotations_on_image(uniform, PixelRect(0, 0, 200, 200), (dim_spot,))
        self.assertEqual(out.pixelColor(100, 100).red(), 220)
        self.assertLess(out.pixelColor(10, 10).red(), 130)

    def test_a7_transparent_multiline_text_editor_subbar_controls_and_feathered_outline(self):
        session = self._new_session()
        session.show()
        session.begin_drag((40, 40))
        session.end_drag((520, 380))
        window = session.windows[0]
        session.set_active_tool("text")
        subbar = window.toolbar.subbar

        # Default style has soft white feathered outline enabled & clean QComboBox size selector
        self.assertTrue(session.annotation_style.text_outline)
        self.assertFalse(subbar.combo_text_font.isHidden())
        self.assertIsInstance(subbar.combo_text_size, QComboBox)
        self.assertFalse(subbar.combo_text_size.isHidden())
        self.assertTrue(all(dot.isHidden() for dot in subbar.size_buttons))
        self.assertTrue(subbar.btn_text_outline._selected)

        # Open inline canvas editor: must be transparent QPlainTextEdit without gray/white box
        session.open_text_editor((120, 110), window)
        editor = session.text_editor
        self.assertIsInstance(editor, QPlainTextEdit)
        self.assertTrue(editor.testAttribute(Qt.WidgetAttribute.WA_TranslucentBackground))
        self.assertFalse(editor.viewport().autoFillBackground())
        self.assertIn("background: transparent", editor.styleSheet())

        # Shift+Enter inserts newline; Enter commits multi-line TextAnnotation
        editor.setText("第一行")
        cursor = editor.textCursor()
        cursor.movePosition(cursor.MoveOperation.End)
        editor.setTextCursor(cursor)
        self.app.sendEvent(
            editor,
            QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Return, Qt.KeyboardModifier.ShiftModifier, "\r"),
        )
        editor.insertPlainText("第二行")
        self.app.sendEvent(
            editor,
            QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_Return, Qt.KeyboardModifier.NoModifier, "\r"),
        )
        self.assertEqual(len(session.annotations.items), 1)
        committed = session.annotations.items[0]
        self.assertIsInstance(committed, TextAnnotation)
        self.assertEqual(committed.text, "第一行\n第二行")
        self.assertTrue(committed.outline)

        # Subbar dropdown font/size controls & wheel size adjustment update focused TextAnnotation
        idx_kaiti = subbar.combo_text_font.findData("KaiTi")
        self.assertGreaterEqual(idx_kaiti, 0)
        subbar.combo_text_font.setCurrentIndex(idx_kaiti)
        idx_36 = subbar.combo_text_size.findData(36)
        self.assertGreaterEqual(idx_36, 0)
        subbar.combo_text_size.setCurrentIndex(idx_36)
        subbar.btn_text_italic.click()
        subbar.btn_text_bg.click()
        updated = session.annotations.items[0]
        self.assertEqual(updated.font_family, "KaiTi")
        self.assertEqual(updated.font_size, 36)
        self.assertTrue(updated.italic)
        self.assertTrue(updated.background)

        session.handle_wheel((200, 180), 1)
        self.assertEqual(session.annotation_style.font_size, 38)
        self.assertEqual(subbar.combo_text_size.currentData(), 38)

        # Cross-session persistence: a brand-new screenshot session remembers font family & font size AND actually applies it to editor + committed item!
        self.assertGreaterEqual(subbar.combo_text_size.width(), 72)
        session.cancel()
        session2 = self._new_session(
            Settings(capture_directory=self.temp.name, element_detection=False, mark_remember_toolbar_selection=False)
        )
        session2.show()
        session2.begin_drag((40, 40))
        session2.end_drag((480, 340))
        win2 = session2.windows[0]
        session2.set_active_tool("text")
        self.assertEqual(session2.annotation_style.text_font_family, "KaiTi")
        self.assertEqual(session2.annotation_style.font_size, 38)
        self.assertTrue(session2.annotation_style.text_italic)
        session2.open_text_editor((120, 110), win2)
        ed2 = session2.text_editor
        self.assertEqual(QFontInfo(ed2.font()).pixelSize(), 38)
        self.assertEqual(ed2.document().defaultFont().pixelSize(), 38)
        ed2.setText("新会话生效")
        session2.commit_text_editor()
        self.assertEqual(session2.annotations.items[0].font_size, 38)
        self.assertEqual(session2.annotations.items[0].font_family, "KaiTi")

        # Also verify choosing preset 28 (== FONT_SIZES[2]) never resets to 20 across sessions after focus sync
        idx_28 = win2.toolbar.subbar.combo_text_size.findData(28)
        win2.toolbar.subbar.combo_text_size.setCurrentIndex(idx_28)
        session2.cancel()
        session3 = self._new_session(
            Settings(capture_directory=self.temp.name, element_detection=False, mark_remember_toolbar_selection=False)
        )
        self.assertEqual(session3.annotation_style.font_size, 28)

        # Verify F1 initial capture cursor is original PixPin's custom bitmap crosshair cursor (0x18008b790)
        ov_cur = session3.windows[0].cursor()
        self.assertEqual(ov_cur.shape(), Qt.CursorShape.BitmapCursor)
        cur_img = ov_cur.pixmap().toImage()
        self.assertEqual((cur_img.width(), cur_img.height()), (23, 23))
        self.assertEqual((ov_cur.hotSpot().x(), ov_cur.hotSpot().y()), (11, 11))
        self.assertEqual(cur_img.pixelColor(0, 0).alpha(), 0)
        self.assertEqual(cur_img.pixelColor(11, 11), QColor(255, 255, 255))
        self.assertEqual(cur_img.pixelColor(5, 10), QColor(0, 0, 0))
        cur_150 = build_capture_cross_cursor(1.5)
        self.assertEqual((cur_150.pixmap().width(), cur_150.pixmap().height()), (35, 35))

        # Verify tight ~2px Gaussian-feathered white halo (0x1401b4e30: subtle feather, zero wide over-blur)
        dark_bg = QImage(280, 120, QImage.Format.Format_ARGB32_Premultiplied)
        dark_bg.fill(QColor(20, 24, 32))
        text_item = TextAnnotation(
            pos=(24, 28),
            text="PixPin羽化",
            color="#e11d48",
            font_size=30,
            outline=True,
            outline_color="#ffffff",
        )
        rendered = render_annotations_on_image(dark_bg, PixelRect(0, 0, 280, 120), (text_item,)).convertToFormat(
            QImage.Format.Format_RGBA8888
        )
        arr = np.frombuffer(rendered.bits(), dtype=np.uint8).reshape((120, rendered.bytesPerLine() // 4, 4))[
            :, :280, :
        ]
        bright_halo = (arr[:, :, 0] > 170) & (arr[:, :, 1] > 170) & (arr[:, :, 2] > 170)
        soft_feather = (
            (arr[:, :, 0] > 45)
            & (arr[:, :, 0] < 170)
            & (arr[:, :, 1] > 45)
            & (arr[:, :, 2] > 45)
            & (np.abs(arr[:, :, 0].astype(np.int32) - arr[:, :, 2].astype(np.int32)) < 28)
        )
        red_mask = (arr[:, :, 0] > 180) & (arr[:, :, 1] < 80)
        self.assertGreater(int(np.count_nonzero(red_mask)), 20)
        self.assertGreater(int(np.count_nonzero(bright_halo)), 40)
        self.assertGreater(int(np.count_nonzero(soft_feather)), 60)
        # Ensure feather stays tight (no fog 8+px above pos[1]=28 -> rows 0..18 stay dark 20)
        self.assertTrue(bool(np.all(arr[:18, :, 0] == 20)))

        # Verify PinWindow also inherits persisted KaiTi + 28px & applies exact pixelSize on editor
        pin = PinWindow(
            self.base_img.copy(0, 0, 240, 180),
            PixelRect(80, 80, 240, 180),
            [self.mapping],
            preferences=Settings(capture_directory=self.temp.name),
        )
        self.widgets.append(pin)
        self.assertEqual(pin.mark_style.text_font_family, "KaiTi")
        self.assertEqual(pin.mark_style.font_size, 28)
        pin.show()
        pin.set_markup_bar_visible(True)
        pin.set_active_mark_tool("text")
        # text_background=True was also persisted from session 1; toggling it off restores transparent background
        self.assertTrue(pin.mark_style.text_background)
        pin.markup_bar.subbar.btn_text_bg.click()
        self.assertFalse(pin.mark_style.text_background)
        pin_editor = pin._open_mark_text_editor(QPointF(40, 40), (22, 22), initial_text="贴图文字")
        self.assertIsInstance(pin_editor, QPlainTextEdit)
        self.assertEqual(QFontInfo(pin_editor.font()).pixelSize(), 28)
        self.assertTrue(pin_editor.testAttribute(Qt.WidgetAttribute.WA_TranslucentBackground))
        self.assertIn("background: transparent", pin_editor.styleSheet())
        pin_editor.returnPressed.emit()
        self.assertEqual(len(pin.annotations.items), 1)
        self.assertTrue(pin.annotations.items[0].outline)
        self.assertEqual(pin.annotations.items[0].font_family, "KaiTi")
        self.assertEqual(pin.annotations.items[0].font_size, 28)

        prev_size = pin.mark_style.font_size
        wheel_ev = QWheelEvent(
            QPointF(60, 60),
            QPointF(140, 140),
            QPoint(0, 0),
            QPoint(0, 120),
            Qt.MouseButton.NoButton,
            Qt.KeyboardModifier.NoModifier,
            Qt.ScrollPhase.NoScrollPhase,
            False,
        )
        self.app.sendEvent(pin, wheel_ev)
        self.assertEqual(pin.mark_style.font_size, prev_size + 2)

    def test_a8_frosted_glass_surfaces_settings_choices_and_pin_restore_dedup(self):
        # 1) Frosted glass vs solid pixel alpha & card contrast
        frosted_win = QImage(100, 80, QImage.Format.Format_ARGB32)
        frosted_win.fill(QColor(0, 0, 0, 0))
        p1 = QPainter(frosted_win)
        paint_glass(p1, QRect(0, 0, 100, 80), "liquid", radius=12, card=False, dark=False)
        p1.end()
        win_px = frosted_win.pixelColor(50, 40)
        self.assertGreaterEqual(win_px.alpha(), 95)
        self.assertLessEqual(win_px.alpha(), 170)

        frosted_card = QImage(100, 80, QImage.Format.Format_ARGB32)
        frosted_card.fill(QColor(0, 0, 0, 0))
        p2 = QPainter(frosted_card)
        paint_glass(p2, QRect(0, 0, 100, 80), "liquid", radius=12, card=True, dark=False)
        p2.end()
        card_px = frosted_card.pixelColor(50, 40)
        self.assertGreater(card_px.alpha(), win_px.alpha())
        self.assertLessEqual(card_px.alpha(), 210)

        # 2) Overlay floating toolbar Gaussian-blurs high-frequency checkerboard beneath it
        session = self._new_session(Settings(capture_directory=self.temp.name, glass_effect="liquid"))
        session.show()
        session.begin_drag((40, 40))
        session.end_drag((420, 300))
        window = session.windows[0]
        tb = window.toolbar
        rendered_tb = QImage(tb.size(), QImage.Format.Format_RGBA8888)
        rendered_tb.fill(QColor(0, 0, 0, 0))
        ptb = QPainter(rendered_tb)
        paint_frosted_overlay_panel(ptb, tb, tb.main_bar_rect(), effect="liquid", radius=9.0, dark=False)
        ptb.end()
        self.assertTrue(bool(getattr(tb, "_frosted_patch_cache", None)))
        blurred_patch = next(iter(tb._frosted_patch_cache.values())).convertToFormat(QImage.Format.Format_RGBA8888)
        b_arr = np.frombuffer(blurred_patch.bits(), dtype=np.uint8).reshape(
            (blurred_patch.height(), blurred_patch.bytesPerLine() // 4, 4)
        )[:, : blurred_patch.width(), :3].astype(np.float32)
        raw_crop = self.base_img.copy(0, 0, blurred_patch.width(), blurred_patch.height()).convertToFormat(
            QImage.Format.Format_RGBA8888
        )
        r_arr = np.frombuffer(raw_crop.bits(), dtype=np.uint8).reshape(
            (raw_crop.height(), raw_crop.bytesPerLine() // 4, 4)
        )[:, : raw_crop.width(), :3].astype(np.float32)
        self.assertLess(float(np.std(b_arr)), float(np.std(r_arr)) * 0.75)

        # 3) SettingsDialog material choices consolidated to ("毛玻璃", "纯色") + legacy "acrylic" normalized
        dlg = SettingsDialog(Settings(capture_directory=self.temp.name, glass_effect="acrylic"))
        self.widgets.append(dlg)
        items = [(dlg.material.itemText(i), dlg.material.itemData(i)) for i in range(dlg.material.count())]
        self.assertEqual(items, [("毛玻璃", "liquid"), ("纯色", "solid")])
        self.assertEqual(dlg.material.currentData(), "liquid")
        self.assertIn("rgba(255,255,255,134)", dlg.styleSheet())
        dlg.material.setCurrentIndex(dlg.material.findData("solid"))
        self.assertIn("QWidget#settingsSidebar {background:white;", dlg.styleSheet())

        # 4) Rapid consecutive restore_last_closed_pin never duplicates an already-live pin key
        patches = [
            patch("main.CaptureService", _DummyCapture),
            patch("main.HotkeyManager", _DummyHotkeys),
            patch("main.screen_mappings", return_value=[self.mapping]),
            patch("ui.overlay.cursor_position", return_value=(100, 100)),
        ]
        for p_item in patches:
            p_item.start()
        try:
            ctrl = Controller(
                self.app,
                Settings(capture_directory=self.temp.name, element_detection=False),
                archive_root=Path(self.temp.name),
            )
            self.controllers.append(ctrl)
            img1 = QImage(80, 60, QImage.Format.Format_RGB32)
            img1.fill(QColor("#22c55e"))
            img2 = QImage(80, 60, QImage.Format.Format_RGB32)
            img2.fill(QColor("#3b82f6"))
            p_a = ctrl.pin_image(img1)
            p_b = ctrl.pin_image(img2)
            key_a = ctrl._pin_records[p_a].key
            key_b = ctrl._pin_records[p_b].key
            p_a.close()
            p_b.close()
            if ctrl._pin_archive is not None:
                ctrl._pin_archive.pool.waitForDone(2000)
            self.app.processEvents()

            # Simulate cold-archive fallback where closed_pins memory list only holds stale/empty entries
            # while SQLite still marks both key_a and key_b as closed before async save completes
            ctrl.closed_pins.clear()
            with patch.object(ctrl._pin_archive, "write", lambda *args, **kwargs: None):
                r1 = ctrl.restore_last_closed_pin()
                r2 = ctrl.restore_last_closed_pin()
                r3 = ctrl.restore_last_closed_pin()
            self.assertIsNotNone(r1)
            self.assertIsNotNone(r2)
            self.assertIsNone(r3)
            live_keys = [ctrl._pin_records[p].key for p in ctrl.pins]
            self.assertEqual(len(live_keys), 2)
            self.assertEqual(set(live_keys), {key_a, key_b})
        finally:
            for p_item in reversed(patches):
                p_item.stop()


if __name__ == "__main__":
    unittest.main()
