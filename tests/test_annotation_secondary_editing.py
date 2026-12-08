"""Offline tests for full vector annotation secondary editing in CaptureSession & PinWindow (Module A5)."""
from __future__ import annotations

from dataclasses import replace
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from shiboken6 import isValid

from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent, QPainter
from PySide6.QtWidgets import QApplication

from core.annotations import (
    BOX_RESIZE_HANDLE_ORDER,
    AnnotationStyle,
    GeometryAnnotation,
    LineAnnotation,
    MosaicAnnotation,
    SerialAnnotation,
    SpotlightAnnotation,
    StrokeAnnotation,
    TextAnnotation,
    apply_secondary_edit_drag,
    apply_style_to_annotation,
    compute_box_resize_handles,
    cursor_for_secondary_handle,
    delete_annotation_at_index,
    hit_test_secondary_edit_handle,
    paint_focused_annotation_handles,
    reset_mark_state,
    sync_style_from_annotation,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from ui.overlay import CaptureSession
from ui.pin import PinWindow
from ui.theme import apply_theme
from utils.settings import Settings


class AnnotationSecondaryEditingTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        work_root = Path(__file__).resolve().parents[1] / "work" / "temp-agy"
        work_root.mkdir(parents=True, exist_ok=True)
        self._tmp = tempfile.TemporaryDirectory(dir=work_root, prefix="a5-sec-edit-")
        self.root = Path(self._tmp.name).resolve()
        self._env = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": str(self.root)})
        self._env.start()
        reset_mark_state()
        self.sessions: list[CaptureSession] = []
        self.pins: list[PinWindow] = []

    def tearDown(self):
        for s in self.sessions:
            s.dispose()
        for p in self.pins:
            if isValid(p):
                p.close()
                p.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self._env.stop()
        self._tmp.cleanup()

    def _make_session(self, preferences: Settings | None = None, fill: str = "#111827"):
        prefs = preferences or Settings()
        geo = self.app.primaryScreen().geometry()
        img = QImage(geo.size(), QImage.Format.Format_ARGB32)
        img.fill(QColor(fill))
        mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, img.width(), img.height()),
            PixelRect(geo.x(), geo.y(), img.width(), img.height()),
            1.0,
        )
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            session = CaptureSession(
                self.app,
                [ScreenFrame(mapping, img, "synthetic")],
                10_000_000,
                detector=None,
                preferences=prefs,
            )
            self.sessions.append(session)
            session.selection = PixelRect(40, 40, 500, 380)
            session.show()
            session.timer.stop()
            session.show_selection_tools()
            self.app.processEvents()
        return session, session.windows[0]

    def _make_pin(self, **kwargs) -> PinWindow:
        defaults = {
            "pin_confirmation_flags": 0,
            "pin_default_text_selectable": False,
        }
        defaults.update(kwargs)
        img = QImage(280, 220, QImage.Format.Format_ARGB32)
        img.fill(QColor("#1e293b"))
        pin = PinWindow(img, PixelRect(80, 80, 280, 220), preferences=Settings(**defaults))
        pin.show()
        self.app.processEvents()
        self.pins.append(pin)
        return pin

    def _send_overlay_mouse(
        self,
        window,
        event_type: QEvent.Type,
        point: tuple[int, int],
        button: Qt.MouseButton = Qt.MouseButton.LeftButton,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        buttons = button if event_type != QEvent.Type.MouseButtonRelease else Qt.MouseButton.NoButton
        if event_type == QEvent.Type.MouseMove and button == Qt.MouseButton.NoButton:
            buttons = Qt.MouseButton.NoButton
        local = QPointF(float(point[0]), float(point[1]))
        ev = QMouseEvent(event_type, local, window.mapToGlobal(local), button, buttons, modifiers)
        with patch("ui.overlay.cursor_position", return_value=(int(point[0]), int(point[1]))):
            self.app.sendEvent(window, ev)

    def _drag_overlay(
        self,
        window,
        start: tuple[int, int],
        end: tuple[int, int],
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        self._send_overlay_mouse(window, QEvent.Type.MouseButtonPress, start, modifiers=modifiers)
        mid = ((start[0] + end[0]) // 2, (start[1] + end[1]) // 2)
        self._send_overlay_mouse(window, QEvent.Type.MouseMove, mid, modifiers=modifiers)
        self._send_overlay_mouse(window, QEvent.Type.MouseMove, end, modifiers=modifiers)
        self._send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, end, modifiers=modifiers)

    def _send_key(
        self,
        widget,
        key: Qt.Key,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        ev = QKeyEvent(QEvent.Type.KeyPress, key, modifiers)
        self.app.sendEvent(widget, ev)
        self.app.processEvents()

    def _send_pin_mouse(
        self,
        pin: PinWindow,
        event_type: QEvent.Type,
        local_pt: QPointF,
        button: Qt.MouseButton = Qt.MouseButton.LeftButton,
        buttons: Qt.MouseButton | None = None,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        if buttons is None:
            buttons = button if event_type != QEvent.Type.MouseButtonRelease else Qt.MouseButton.NoButton
        global_pt = QPointF(pin.mapToGlobal(local_pt.toPoint()))
        ev = QMouseEvent(event_type, local_pt, global_pt, button, buttons, modifiers)
        self.app.sendEvent(pin, ev)
        self.app.processEvents()

    def _drag_pin(
        self,
        pin: PinWindow,
        start_local: QPointF,
        end_local: QPointF,
        modifiers: Qt.KeyboardModifier = Qt.KeyboardModifier.NoModifier,
    ) -> None:
        self._send_pin_mouse(pin, QEvent.Type.MouseButtonPress, start_local, modifiers=modifiers)
        mid = QPointF((start_local.x() + end_local.x()) * 0.5, (start_local.y() + end_local.y()) * 0.5)
        self._send_pin_mouse(
            pin,
            QEvent.Type.MouseMove,
            mid,
            Qt.MouseButton.NoButton,
            buttons=Qt.MouseButton.LeftButton,
            modifiers=modifiers,
        )
        self._send_pin_mouse(
            pin,
            QEvent.Type.MouseMove,
            end_local,
            Qt.MouseButton.NoButton,
            buttons=Qt.MouseButton.LeftButton,
            modifiers=modifiers,
        )
        self._send_pin_mouse(pin, QEvent.Type.MouseButtonRelease, end_local, modifiers=modifiers)

    def test_pure_eight_handle_resize_vertices_serial_retract_and_style_sync(self):
        canvas = PixelRect(0, 0, 400, 300)
        rect_item = GeometryAnnotation(shape="rect", rect=PixelRect(100, 80, 120, 80), color="#ef4444", stroke_width=4)
        handles = compute_box_resize_handles(rect_item.rect)
        self.assertEqual(tuple(handles.keys()), BOX_RESIZE_HANDLE_ORDER)
        self.assertEqual(handles["nw"], (100.0, 80.0))
        self.assertEqual(handles["e"], (220.0, 120.0))
        self.assertEqual(handles["s"], (160.0, 160.0))

        # Hit test & cursor shapes for all 8 handles + move
        for key, (hx, hy) in handles.items():
            self.assertEqual(hit_test_secondary_edit_handle(rect_item, (round(hx), round(hy))), key)
            self.assertIsNotNone(cursor_for_secondary_handle(key))
        self.assertEqual(hit_test_secondary_edit_handle(rect_item, (130, 80)), "move")

        # Resize east handle from x=220 to x=280; Shift-drag SE handle snaps to square
        resized_e = apply_secondary_edit_drag(rect_item, "e", (220, 120), (280, 120), canvas)
        self.assertEqual(resized_e.rect, PixelRect(100, 80, 180, 80))
        resized_sq = apply_secondary_edit_drag(rect_item, "se", (220, 160), (210, 230), canvas, shift_down=True)
        self.assertEqual(resized_sq.rect.width, resized_sq.rect.height)

        # Polyline vertex handle drag updates vertex & endpoints cleanly
        poly = LineAnnotation(
            mode="polyline",
            start=(50, 50),
            end=(200, 50),
            color="#22c55e",
            stroke_width=4,
            points=((50, 50), (125, 110), (200, 50)),
        )
        self.assertEqual(hit_test_secondary_edit_handle(poly, (125, 110)), "v1")
        moved_v1 = apply_secondary_edit_drag(poly, "v1", (125, 110), (130, 160), canvas)
        self.assertEqual(moved_v1.points, ((50, 50), (130, 160), (200, 50)))

        # Serial arrow_end retracts to None when dragged back inside badge radius
        serial = SerialAnnotation(center=(100, 100), number=1, color="#ef4444", radius=16, arrow_end=(200, 100))
        self.assertEqual(hit_test_secondary_edit_handle(serial, (200, 100)), "arrow_end")
        retracted = apply_secondary_edit_drag(serial, "arrow_end", (200, 100), (104, 102), canvas)
        self.assertIsNone(retracted.arrow_end)

        # Style reflection & write-back
        base_style = AnnotationStyle()
        slot, synced = sync_style_from_annotation(base_style, rect_item)
        self.assertEqual(slot, "geometry")
        self.assertEqual(synced.color, "#ef4444")
        updated_style = replace(synced, color="#3b82f6", geometry_filled=True, geometry_shape="ellipse")
        mutated = apply_style_to_annotation(rect_item, synced, updated_style)
        self.assertEqual(mutated.color, "#3b82f6")
        self.assertTrue(mutated.filled)
        self.assertEqual(mutated.shape, "ellipse")

        # Paint handles helper returns expected handle counts
        buf = QImage(300, 220, QImage.Format.Format_ARGB32)
        buf.fill(QColor("#000000"))
        painter = QPainter(buf)
        self.assertEqual(paint_focused_annotation_handles(painter, rect_item), 8)
        self.assertEqual(paint_focused_annotation_handles(painter, poly), 3)
        self.assertEqual(paint_focused_annotation_handles(painter, serial), 2)
        painter.end()

    def test_capture_session_resize_move_vertex_style_sync_and_delete(self):
        session, window = self._make_session(Settings(mark_secondary_editing=1), fill="#0f172a")

        # 1) Draw rectangle (100, 100) -> (220, 180), then resize SE handle to (260, 210), then drag top edge to move
        session.set_active_tool("geometry")
        session.set_annotation_style(AnnotationStyle(color="#ef4444", geometry_shape="rect", size_index=1))
        self._drag_overlay(window, (100, 100), (220, 180))
        self.assertEqual(session._focused_item_index, 0)
        self.assertEqual(session.annotations.items[0].rect, PixelRect(100, 100, 121, 81))

        # Hold Alt to edit the rectangle while the drawing tool is still selected.
        alt = Qt.KeyboardModifier.AltModifier
        se_x = session.annotations.items[0].rect.x + session.annotations.items[0].rect.width
        se_y = session.annotations.items[0].rect.y + session.annotations.items[0].rect.height
        self._send_overlay_mouse(
            window, QEvent.Type.MouseMove, (se_x, se_y),
            button=Qt.MouseButton.NoButton, modifiers=alt,
        )
        self.assertEqual(window.cursor().shape(), Qt.CursorShape.SizeFDiagCursor)

        # Drag SE handle to (260, 210)
        self._drag_overlay(window, (se_x, se_y), (260, 210), modifiers=alt)
        self.assertEqual(session.annotations.items[0].rect, PixelRect(100, 100, 160, 110))

        # Drag top border midpoint-offset (140, 100) by (+30, +20) -> moves rectangle to (130, 120, 160, 110)
        self._drag_overlay(window, (140, 100), (170, 120), modifiers=alt)
        self.assertEqual(session.annotations.items[0].rect, PixelRect(130, 120, 160, 110))

        # Live SubBar style mutation on focused rectangle: change color & fill -> updates item in place & is undoable!
        session.set_annotation_style(
            replace(session.annotation_style, color="#22c55e", geometry_filled=True)
        )
        self.assertEqual(session.annotations.items[0].color, "#22c55e")
        self.assertTrue(session.annotations.items[0].filled)

        # 2) Draw an arrow (100, 280) -> (240, 280), then drag its tip ("end") to (300, 320)
        session.set_active_tool("arrow")
        session.set_annotation_style(replace(session.annotation_style, color="#f59e0b", arrow_mode="arrow"))
        self._drag_overlay(window, (100, 280), (240, 280))
        self.assertEqual(session._focused_item_index, 1)
        self._drag_overlay(window, (240, 280), (300, 320), modifiers=alt)
        self.assertEqual(session.annotations.items[1].end, (300, 320))

        # 3) Deselect active tool (None -> pointer mode): click & drag rect 0, then verify SubBar style synced back to #22c55e!
        session.set_active_tool(None)
        self.assertIsNone(session._focused_item_index)
        self._drag_overlay(window, (150, 150), (170, 160))
        self.assertEqual(session._focused_item_index, 0)
        self.assertEqual(session.annotation_style.color, "#22c55e")
        self.assertEqual(session.annotations.items[0].rect, PixelRect(150, 130, 160, 110))

        # 4) Place 3 serial badges, select #2 and press Delete -> #3 shifts down to #2; Ctrl+Z restores all 3!
        session.set_active_tool("serial")
        for x in (90, 150, 210):
            self._send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (x, 360))
            self._send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (x, 360))
        serials = [it for it in session.annotations.items if isinstance(it, SerialAnnotation)]
        self.assertEqual([s.number for s in serials], [1, 2, 3])

        # Click badge #2 at (150, 360) to focus it, then press Delete
        self._send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (150, 360))
        self._send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (150, 360))
        self._send_key(window, Qt.Key.Key_Delete)
        serials_after = [it for it in session.annotations.items if isinstance(it, SerialAnnotation)]
        self.assertEqual([s.number for s in serials_after], [1, 2])
        self.assertEqual([s.center for s in serials_after], [(90, 360), (210, 360)])

        # Ctrl+Z restores deleted serial #2 & original numbering; Ctrl+Y re-deletes!
        self._send_key(window, Qt.Key.Key_Z, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual([s.number for s in session.annotations.items if isinstance(s, SerialAnnotation)], [1, 2, 3])
        self._send_key(window, Qt.Key.Key_Y, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual([s.number for s in session.annotations.items if isinstance(s, SerialAnnotation)], [1, 2])

        # 5) Exported image while rect 0 is focused MUST NOT bake dashed focus frame or white square handles!
        self._send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (160, 150))
        self._send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (160, 150))
        self.assertEqual(session._focused_item_index, 0)
        exported_imgs = []
        session.completed.connect(lambda img, sel, act: exported_imgs.append(img))
        session.commit("copy")
        self.assertEqual(len(exported_imgs), 1)
        out = exported_imgs[0]
        # Top-left corner of rect 0 at world (150, 130) -> selection-local (110, 90): must be green fill, NOT white handle!
        self.assertEqual(out.pixelColor(110, 90), QColor("#22c55e"))

    def test_pin_window_secondary_editing_resize_move_text_reedit_style_and_delete(self):
        pin = self._make_pin(mark_secondary_editing=1, pin_export_original=False)
        pin.set_markup_bar_visible(True)
        m = pin.MARGIN

        # 1) Draw filled red rectangle on PinWindow: source (20, 20) -> (100, 80)
        pin.set_active_mark_tool("geometry")
        pin.set_mark_style(replace(pin.mark_style, color="#ef4444", geometry_shape="rect", geometry_filled=True))
        self._drag_pin(pin, QPointF(m + 20, m + 20), QPointF(m + 100, m + 80))
        self.assertEqual(len(pin.annotations.items), 1)
        self.assertEqual(pin._focused_pin_mark_index, 0)

        # Resize SE handle from source (101, 81) to (140, 110)
        r0 = pin.annotations.items[0].rect
        self._drag_pin(
            pin,
            QPointF(m + r0.x + r0.width, m + r0.y + r0.height),
            QPointF(m + 140, m + 110),
        )
        self.assertEqual(pin.annotations.items[0].rect, PixelRect(20, 20, 120, 90))

        # Change color via set_mark_style while focused -> updates rectangle color to #3b82f6
        pin.set_mark_style(replace(pin.mark_style, color="#3b82f6"))
        self.assertEqual(pin.annotations.items[0].color, "#3b82f6")

        # 2) Add inline text on PinWindow, re-click in text mode to edit in-place, then move text in pointer mode!
        pin.set_active_mark_tool("text")
        pin.set_mark_style(replace(pin.mark_style, color="#facc15", size_index=1))
        self._send_pin_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(m + 30, m + 150))
        self._send_pin_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(m + 30, m + 150))
        self.assertIsNotNone(pin._mark_text_editor)
        pin._mark_text_editor.setText("原文字")
        pin.commit_mark_text_editor()
        self.assertEqual(len(pin.annotations.items), 2)

        # Click existing text in text mode -> opens prefilled editor and updates in place
        self._send_pin_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(m + 42, m + 158))
        self._send_pin_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(m + 42, m + 158))
        self.assertIsNotNone(pin._mark_text_editor)
        self.assertEqual(pin._mark_text_editor.text(), "原文字")
        pin._mark_text_editor.setText("新文字")
        pin.commit_mark_text_editor()
        self.assertEqual(len(pin.annotations.items), 2)
        self.assertEqual(pin.annotations.items[1].text, "新文字")

        # Switch to pointer mode (active_mark_tool=None) while markup bar is open -> drag text by (+40, -10)
        pin.set_active_mark_tool(None)
        old_pos = pin.annotations.items[1].pos
        self._drag_pin(pin, QPointF(m + old_pos[0] + 10, m + old_pos[1] + 8), QPointF(m + old_pos[0] + 50, m + old_pos[1] - 2))
        self.assertEqual(pin.annotations.items[1].pos, (old_pos[0] + 40, old_pos[1] - 10))

        # 3) Export image while text/rect handles are active on screen -> no white handle squares in export_image()!
        self._send_pin_mouse(pin, QEvent.Type.MouseButtonPress, QPointF(m + 60, m + 60))
        self._send_pin_mouse(pin, QEvent.Type.MouseButtonRelease, QPointF(m + 60, m + 60))
        self.assertEqual(pin._focused_pin_mark_index, 0)
        pin.repaint()
        exported = pin.export_image()
        self.assertEqual(exported.pixelColor(20, 20), QColor("#3b82f6"))

        # 4) Press Backspace to delete focused rectangle -> only text remains; Ctrl+Z restores, Ctrl+Y re-deletes!
        self._send_key(pin, Qt.Key.Key_Backspace)
        self.assertEqual(len(pin.annotations.items), 1)
        self.assertIsInstance(pin.annotations.items[0], TextAnnotation)
        self._send_key(pin, Qt.Key.Key_Z, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual(len(pin.annotations.items), 2)
        self._send_key(pin, Qt.Key.Key_Y, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual(len(pin.annotations.items), 1)

    def test_merged_mark_toolbar_columns_live_in_session_and_pin(self):
        merged_cfg = "geometry+spotlight,pencil+mosaic,arrow,text"
        session, window = self._make_session(Settings(mark_toolbar_buttons=merged_cfg))
        self.assertEqual(
            window.toolbar.tool_columns,
            (("geometry", "spotlight"), ("pencil", "mosaic"), ("arrow",), ("text",)),
        )
        pin = self._make_pin(mark_toolbar_buttons=merged_cfg)
        pin.set_markup_bar_visible(True)
        self.assertEqual(
            pin.markup_bar.tool_columns,
            (("geometry", "spotlight"), ("pencil", "mosaic"), ("arrow",), ("text",)),
        )

    def test_delete_annotation_at_index_respects_serial_auto_update_flag(self):
        items = (
            SerialAnnotation(center=(20, 20), number=1, color="#ef4444", radius=14),
            SerialAnnotation(center=(60, 20), number=2, color="#ef4444", radius=14),
            SerialAnnotation(center=(100, 20), number=3, color="#ef4444", radius=14),
        )
        shifted = delete_annotation_at_index(items, 0, auto_update_serial=True)
        self.assertEqual([it.number for it in shifted], [1, 2])
        unshifted = delete_annotation_at_index(items, 0, auto_update_serial=False)
        self.assertEqual([it.number for it in unshifted], [2, 3])


if __name__ == "__main__":
    unittest.main()
