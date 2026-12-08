"""Offscreen unit & synthetic-event tests for the shared annotation toolbar, SubBar, items, and undo/redo stack."""
from dataclasses import replace
import os
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PySide6.QtCore import QEvent, QPointF, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent
from PySide6.QtWidgets import QApplication

from core.annotations import (
    TOOL_SLOTS,
    AnnotationStack,
    AnnotationStyle,
    GeometryAnnotation,
    LineAnnotation,
    MosaicAnnotation,
    SerialAnnotation,
    StrokeAnnotation,
    TextAnnotation,
    render_annotations_on_image,
)
from core.capture import ScreenFrame
from core.geometry import PixelRect, ScreenMapping
from ui.overlay import CaptureSession
from ui.theme import apply_theme


class AnnotationEngineAndToolbarTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.sessions: list[CaptureSession] = []

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def make_session(self, fill="#1e293b", custom_image=None):
        geometry = self.app.primaryScreen().geometry()
        if custom_image is None:
            image = QImage(geometry.size(), QImage.Format.Format_RGB32)
            image.fill(QColor(fill))
        else:
            image = custom_image
        mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, image.width(), image.height()),
            PixelRect(geometry.x(), geometry.y(), image.width(), image.height()),
            1.0,
        )
        with patch("ui.overlay.cursor_position", return_value=(120, 120)):
            session = CaptureSession(self.app, [ScreenFrame(mapping, image, "synthetic")], 10_000_000)
        session.selection = PixelRect(80, 80, 320, 220)
        session.show()
        session.timer.stop()
        session.show_selection_tools()
        self.sessions.append(session)
        return session, session.windows[0]

    def send_key(self, widget, key, modifiers=Qt.KeyboardModifier.NoModifier, text="", event_type=QEvent.Type.KeyPress):
        self.app.sendEvent(widget, QKeyEvent(event_type, key, modifiers, text))

    def send_overlay_mouse(self, window, event_type, point, button=Qt.MouseButton.LeftButton, buttons=None,
                           modifiers=Qt.KeyboardModifier.NoModifier):
        if buttons is None:
            buttons = button if event_type != QEvent.Type.MouseButtonRelease else Qt.MouseButton.NoButton
        event = QMouseEvent(event_type, QPointF(*point), QPointF(*point), button, buttons, modifiers)
        with patch("ui.overlay.cursor_position", return_value=(int(point[0]), int(point[1]))):
            self.app.sendEvent(window, event)

    def test_toolbar_slot_order_toggle_and_subbar_expansion(self):
        session, window = self.make_session()
        toolbar = window.toolbar
        self.assertEqual(tuple(toolbar.tool_buttons.keys()), TOOL_SLOTS)
        self.assertIsNone(session.active_tool)
        self.assertTrue(toolbar.subbar.isHidden())
        self.assertEqual(toolbar.height(), 42)
        self.assertFalse(toolbar.undo_button.isEnabled())

        toolbar.tool_buttons["geometry"].click()
        self.assertEqual(session.active_tool, "geometry")
        self.assertFalse(toolbar.subbar.isHidden())
        self.assertEqual(toolbar.height(), 82)
        self.assertTrue(toolbar.tool_buttons["geometry"].active)

        # Clicking the already-active tool button toggles it off and collapses SubBar (0x1401cf840).
        toolbar.tool_buttons["geometry"].click()
        self.assertIsNone(session.active_tool)
        self.assertTrue(toolbar.subbar.isHidden())
        self.assertEqual(toolbar.height(), 42)

    def test_shift_digit_shortcuts_select_submodes_without_switching_color_format(self):
        session, window = self.make_session()
        initial_format = session.magnifier_options.color_format

        # Hold Shift -> press Shift+6 (Marker) -> release Shift: color format must NOT change.
        self.send_key(window, Qt.Key.Key_Shift, Qt.KeyboardModifier.ShiftModifier)
        self.send_key(window, Qt.Key.Key_6, Qt.KeyboardModifier.ShiftModifier)
        self.send_key(window, Qt.Key.Key_Shift, Qt.KeyboardModifier.NoModifier, event_type=QEvent.Type.KeyRelease)
        self.assertEqual(session.active_tool, "pencil")
        self.assertEqual(session.annotation_style.pencil_mode, "marker")
        self.assertEqual(session.magnifier_options.color_format, initial_format)

        # Verify remaining REA-verified Shift+1..9 mappings (including shifted symbol event).
        expected = [
            (Qt.Key.Key_Exclam, "geometry", None),
            (Qt.Key.Key_2, "arrow", ("arrow_mode", "line")),
            (Qt.Key.Key_3, "arrow", ("arrow_mode", "arrow")),
            (Qt.Key.Key_4, "serial", None),
            (Qt.Key.Key_5, "pencil", ("pencil_mode", "pencil")),
            (Qt.Key.Key_7, "mosaic", None),
            (Qt.Key.Key_8, "text", None),
            (Qt.Key.Key_9, "eraser", None),
        ]
        for key, expected_slot, attr_pair in expected:
            self.send_key(window, key, Qt.KeyboardModifier.ShiftModifier)
            self.assertEqual(session.active_tool, expected_slot)
            if attr_pair is not None:
                self.assertEqual(getattr(session.annotation_style, attr_pair[0]), attr_pair[1])

    def test_drawing_clamps_to_selection_and_exports_geometry_marker_arrow(self):
        session, window = self.make_session(fill="#204060")
        # 1. Filled rectangle dragged beyond selection bottom-right must clamp to [80..399] x [80..299].
        session.set_active_tool("geometry")
        session.set_annotation_style(
            AnnotationStyle(color="#ef4444", geometry_shape="rect", geometry_filled=True, size_index=1)
        )
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (350, 260))
        self.send_overlay_mouse(window, QEvent.Type.MouseMove, (600, 500))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (600, 500))
        self.assertEqual(len(session.annotations), 1)
        rect_item = session.annotations.items[0]
        self.assertIsInstance(rect_item, GeometryAnnotation)
        self.assertEqual(rect_item.rect, PixelRect(350, 260, 50, 40))
        self.assertTrue(window.toolbar.undo_button.isEnabled())

        # 2. Semi-transparent highlighter ("marker") blends rather than overwriting solid color.
        session.set_active_tool("pencil")
        session.set_annotation_style(AnnotationStyle(color="#f59e0b", pencil_mode="marker", size_index=1))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (100, 120))
        self.send_overlay_mouse(window, QEvent.Type.MouseMove, (180, 120))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (180, 120))
        self.assertEqual(len(session.annotations), 2)
        self.assertIsInstance(session.annotations.items[1], StrokeAnnotation)

        # 3. Arrow item.
        session.set_active_tool("arrow")
        session.set_annotation_style(AnnotationStyle(color="#22c55e", arrow_mode="arrow", size_index=1))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (110, 180))
        self.send_overlay_mouse(window, QEvent.Type.MouseMove, (220, 180))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (220, 180))
        self.assertEqual(len(session.annotations), 3)
        self.assertIsInstance(session.annotations.items[2], LineAnnotation)

        results = []
        session.completed.connect(lambda img, sel, act: results.append((img, sel, act)))
        session.commit("copy")
        self.assertEqual(len(results), 1)
        exported, exported_sel, action = results[0]
        self.assertEqual(action, "copy")
        self.assertEqual((exported.width(), exported.height()), (320, 220))
        # Filled red rectangle at selection-relative (350-80=270..319, 260-80=180..219):
        self.assertEqual(exported.pixelColor(295, 200), QColor("#ef4444"))
        # Marker at selection-relative (140-80=60, 120-80=40) blended between #204060 and #f59e0b:
        blended = exported.pixelColor(60, 40)
        self.assertNotEqual(blended, QColor("#204060"))
        self.assertNotEqual(blended, QColor("#f59e0b"))
        self.assertGreater(blended.red(), QColor("#204060").red() + 60)

    def test_serial_auto_increment_undo_reuse(self):
        session, window = self.make_session()
        session.set_active_tool("serial")
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (120, 120))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (120, 120))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (160, 120))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (160, 120))
        self.assertTrue(session.active)
        self.assertEqual([item.number for item in session.annotations.items], [1, 2])

        # Undo #2 -> next serial badge reuses #2!
        self.send_key(window, Qt.Key.Key_Z, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual([item.number for item in session.annotations.items], [1])
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (200, 120))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (200, 120))
        self.assertEqual([item.number for item in session.annotations.items], [1, 2])

    def test_continuous_drawing_from_existing_annotation_and_double_click_copy(self):
        tools = (
            ("pencil", {"pencil_mode": "pencil"}),
            ("pencil", {"pencil_mode": "marker"}),
            ("arrow", {"arrow_mode": "arrow"}),
            ("arrow", {"arrow_mode": "line"}),
            ("geometry", {"geometry_shape": "rect", "geometry_filled": True}),
            ("geometry", {"geometry_shape": "ellipse"}),
            ("spotlight", {"spotlight_mode": "magnifier"}),
            ("mosaic", {"mosaic_draw_mode": "rect"}),
            ("mosaic", {"mosaic_draw_mode": "ellipse"}),
            ("mosaic", {"mosaic_draw_mode": "brush"}),
        )
        for tool, settings in tools:
            with self.subTest(tool=tool, settings=settings):
                session, window = self.make_session()
                session.set_active_tool(tool)
                session.set_annotation_style(AnnotationStyle(**settings))

                def drag(start, end):
                    self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, start)
                    self.send_overlay_mouse(window, QEvent.Type.MouseMove, end)
                    self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, end)

                drag((100, 110), (160, 150))
                first_item, = session.annotations.items
                drag((160, 150), (205, 190))
                self.assertEqual(len(session.annotations.items), 2)
                self.assertIs(session.annotations.items[0], first_item)

                before = session.annotations.items
                completed = []
                session.completed.connect(lambda image, rect, action: completed.append(action))
                self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (260, 230))
                self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (260, 230))
                self.send_overlay_mouse(window, QEvent.Type.MouseButtonDblClick, (260, 230))
                self.assertEqual(completed, ["copy"])
                self.assertFalse(session.active)
                self.assertEqual(session.annotations.items, before)

    def test_double_click_on_stroke_uses_configured_action_without_exporting_dot(self):
        session, window = self.make_session()
        session.preferences = replace(session.preferences, capture_double_action=2)
        session.set_active_tool("pencil")
        session.set_annotation_style(AnnotationStyle(color="#ff0000", pencil_mode="pencil"))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (100, 110))
        self.send_overlay_mouse(window, QEvent.Type.MouseMove, (160, 110))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (160, 110))
        before = session.annotations.items

        completed = []
        session.completed.connect(lambda image, rect, action: completed.append(action))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (135, 110))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (135, 110))
        self.assertEqual(len(session.annotations.items), 2)
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonDblClick, (135, 110))
        self.assertEqual(completed, ["pin"])
        self.assertEqual(session.annotations.items, before)

    def test_inline_text_editor_isolates_escape_and_ctrl_z_and_commits_on_export(self):
        session, window = self.make_session(fill="#111827")
        # Place one serial badge first so canvas undo stack has 1 item.
        session.set_active_tool("serial")
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (110, 110))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (110, 110))
        self.assertEqual(len(session.annotations), 1)

        # Switch to text tool and click inside selection -> opens inline QLineEdit.
        session.set_active_tool("text")
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (150, 140))
        self.assertIsNotNone(session.text_editor)
        session.text_editor.setText("Draft")

        # Pressing Esc inside inline editor cancels ONLY the text box, keeping session & badge #1 intact!
        self.send_key(session.text_editor, Qt.Key.Key_Escape)
        self.assertIsNone(session.text_editor)
        self.assertTrue(session.active)
        self.assertEqual(len(session.annotations), 1)

        # Open text editor again; Ctrl+Z on window/editor must NOT undo canvas badge #1 while editor is open.
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (150, 150))
        self.assertIsNotNone(session.text_editor)
        session.text_editor.insert("PixPin Text")
        self.assertFalse(session.undo_annotation())
        self.assertEqual(len(session.annotations), 1)

        # Clicking Copy directly while text editor is still open auto-commits the text into exported image!
        results = []
        session.completed.connect(lambda img, sel, act: results.append(img))
        window.toolbar.buttons["copy"].click()
        self.assertEqual(len(results), 1)
        exported = results[0]
        # Check non-background pixels exist in the text region (selection-relative x=70..190, y=70..105).
        changed = sum(
            1
            for x in range(70, 190)
            for y in range(70, 105)
            if exported.pixelColor(x, y) != QColor("#111827")
        )
        self.assertGreater(changed, 25)

    def test_mosaic_pixelate_and_blur_filter_real_underlying_pixels(self):
        geometry = self.app.primaryScreen().geometry()
        # Build high-contrast alternating 2px vertical black/white stripes!
        striped = QImage(geometry.size(), QImage.Format.Format_RGB32)
        striped.fill(QColor("#000000"))
        for x in range(geometry.width()):
            if (x // 2) % 2 == 1:
                for y in range(80, 220):
                    striped.setPixelColor(x, y, QColor("#ffffff"))
        session, window = self.make_session(custom_image=striped)
        for mode in ("pixelate", "blur"):
            with self.subTest(mode=mode):
                stack = AnnotationStack()
                stack.add(
                    MosaicAnnotation(
                        mode=mode,
                        points=((120, 140), (220, 140)),
                        brush_width=28,
                        strength=16,
                    )
                )
                base = striped.copy(80, 80, 320, 220)
                rendered = render_annotations_on_image(base, PixelRect(80, 80, 320, 220), stack.items)
                # Inside mosaic stroke (rel x=80, y=60 -> abs 160, 140), black & white stripes are averaged to mid-gray!
                mid = rendered.pixelColor(80, 60)
                self.assertGreater(mid.red(), 60)
                self.assertLess(mid.red(), 195)
                # Outside mosaic stroke (rel x=80, y=10 -> abs 160, 90), original pure black/white stripe is preserved!
                untouched = rendered.pixelColor(80, 10)
                self.assertIn(untouched.red(), (0, 255))

    def test_eraser_drag_undo_redo_and_ctrl_shift_z_clear_all(self):
        session, window = self.make_session()
        session.set_active_tool("serial")
        for x in (120, 180, 240):
            self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (x, 150))
            self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (x, 150))
        self.assertEqual(len(session.annotations), 3)

        # Drag eraser across the first two badges in a single stroke -> 1 undoable step!
        # Default serial_auto_update_on_delete=True (0x14062c55c) shifts remaining badge 3 -> 1.
        session.set_active_tool("eraser")
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonPress, (120, 150))
        self.send_overlay_mouse(window, QEvent.Type.MouseMove, (180, 150))
        self.send_overlay_mouse(window, QEvent.Type.MouseButtonRelease, (180, 150))
        self.assertEqual([item.number for item in session.annotations.items], [1])

        # Ctrl+Z restores both erased badges & original numbering at once; Ctrl+Y re-applies!
        self.send_key(window, Qt.Key.Key_Z, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual([item.number for item in session.annotations.items], [1, 2, 3])
        self.send_key(window, Qt.Key.Key_Y, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual([item.number for item in session.annotations.items], [1])

        # Ctrl+Shift+Z clears all remaining annotations as an undoable transaction!
        self.send_key(
            window,
            Qt.Key.Key_Z,
            Qt.KeyboardModifier.ControlModifier | Qt.KeyboardModifier.ShiftModifier,
        )
        self.assertEqual(len(session.annotations), 0)
        self.send_key(window, Qt.Key.Key_Z, Qt.KeyboardModifier.ControlModifier)
        self.assertEqual([item.number for item in session.annotations.items], [1])


if __name__ == "__main__":
    unittest.main()
