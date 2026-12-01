"""Tests for Shift / Alt / Space selection modifiers and mouse wheel hierarchy + symmetric resize."""
import os
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, QPoint, QPointF, Qt, Signal
from PySide6.QtGui import QColor, QImage, QKeyEvent, QMouseEvent, QWheelEvent
from PySide6.QtWidgets import QApplication

from core.accessibility import normalize_hierarchy
from core.capture import ScreenFrame
from core.element_detector import ElementDetector
from core.geometry import PixelRect, ScreenMapping
from core.selection import drag_rect, move_rect, resize_rect, wheel_resize_rect
from core.window_inventory import WindowCandidate
from ui.overlay import CaptureSession
from ui.theme import apply_theme


class HierarchyFakeProbe(QObject):
    message = Signal(object)
    failed = Signal(str)

    def __init__(self, parent, windows):
        super().__init__(parent)
        self.windows = windows
        self.sent = []
        self.stopped = False

    def start(self, excluded):
        self.excluded = excluded
        self.message.emit({"type": "snapshot", "windows": [w.to_dict() for w in self.windows]})

    def send(self, request):
        self.sent.append(request)

    def reply_chain(self, chain, backend="UIA", request=None):
        request = request or self.sent[-1]
        self.message.emit(
            {
                "type": "probe",
                "id": request["id"],
                "rect": chain[-1] if chain else None,
                "chain": chain,
                "backend": backend,
            }
        )

    def stop(self):
        self.stopped = True


class SelectionModifiersGeometryTests(unittest.TestCase):
    def test_axis_locked_move_respects_vertical_tie_breaker_and_bounds(self):
        bounds = PixelRect(-500, -300, 1500, 1200)
        rect = PixelRect(100, 200, 120, 80)
        self.assertEqual(move_rect(rect, 45, 20, bounds, axis_lock=True), PixelRect(145, 200, 120, 80))
        self.assertEqual(move_rect(rect, 20, 45, bounds, axis_lock=True), PixelRect(100, 245, 120, 80))
        # Equal |dx| == |dy| locks horizontally to 0 (vertical motion wins, matching 0x1400d2f90)
        self.assertEqual(move_rect(rect, 30, -30, bounds, axis_lock=True), PixelRect(100, 170, 120, 80))
        self.assertEqual(move_rect(rect, -9000, 10, bounds, axis_lock=True), PixelRect(-500, 200, 120, 80))

    def test_drag_rect_shift_square_alt_symmetric_and_combined(self):
        bounds = PixelRect(0, 0, 500, 400)
        # Shift 1:1 square drag in SE and NW quadrants
        sq_se = drag_rect((100, 120), (160, 145), bounds, aspect_ratio=1.0, symmetric=False)
        self.assertEqual(sq_se, PixelRect(100, 120, 61, 61))
        sq_nw = drag_rect((200, 220), (150, 205), bounds, aspect_ratio=1.0, symmetric=False)
        self.assertEqual(sq_nw, PixelRect(150, 170, 51, 51))
        # Shift square clamped against bottom desktop edge preserves 1:1
        sq_clamped = drag_rect((300, 350), (450, 390), bounds, aspect_ratio=1.0, symmetric=False)
        self.assertEqual(sq_clamped.width, sq_clamped.height)
        self.assertEqual(sq_clamped, PixelRect(300, 350, 50, 50))

        # Alt center-anchored drag
        sym = drag_rect((200, 150), (240, 180), bounds, aspect_ratio=None, symmetric=True)
        self.assertEqual(sym, PixelRect(160, 120, 81, 61))
        # Alt + Shift centered 1:1 square clamped symmetrically near left edge (x=30 -> max_rx=30 -> 61x61)
        sym_sq = drag_rect((30, 150), (120, 190), bounds, aspect_ratio=1.0, symmetric=True)
        self.assertEqual(sym_sq, PixelRect(0, 120, 61, 61))

    def test_resize_rect_symmetric_edges_corners_and_aspect_lock(self):
        bounds = PixelRect(0, 0, 1000, 800)
        even_rect = PixelRect(200, 150, 100, 80)  # center = (249.5, 189.5)
        self.assertEqual(
            resize_rect(even_rect, "e", 15, 0, bounds, symmetric=True),
            PixelRect(185, 150, 130, 80),
        )
        self.assertEqual(
            resize_rect(even_rect, "nw", -20, -10, bounds, symmetric=True),
            PixelRect(180, 140, 140, 100),
        )
        odd_rect = PixelRect(200, 150, 101, 81)  # center = (250, 190)
        self.assertEqual(
            resize_rect(odd_rect, "s", 0, 25, bounds, symmetric=True),
            PixelRect(200, 125, 101, 131),
        )
        # Symmetric + 1:1 Shift square on East handle
        sq_sym = resize_rect(odd_rect, "e", 20, 0, bounds, aspect_ratio=1.0, symmetric=True)
        self.assertEqual(sq_sym, PixelRect(180, 120, 141, 141))
        # Symmetric clamp near left edge keeps original center (cx = 40 -> max_w = 81)
        near_edge = PixelRect(20, 150, 41, 41)
        clamped_sym = resize_rect(near_edge, "e", 100, 0, bounds, symmetric=True)
        self.assertEqual(clamped_sym, PixelRect(0, 150, 81, 41))

    def test_wheel_resize_rect_symmetric_step_and_5px_minimum(self):
        bounds = PixelRect(0, 0, 400, 300)
        rect = PixelRect(10, 20, 7, 6)
        # Expand +1px all sides
        expanded = wheel_resize_rect(rect, 120, bounds)
        self.assertEqual(expanded, PixelRect(9, 19, 9, 8))
        # Shrink down to 7x6 -> 5x4 is blocked because height would become 4 (< 5)
        shrunk_once = wheel_resize_rect(expanded, -120, bounds)
        self.assertEqual(shrunk_once, PixelRect(10, 20, 7, 6))
        self.assertEqual(wheel_resize_rect(shrunk_once, -120, bounds), shrunk_once)

        five_by_five = PixelRect(50, 50, 7, 7)
        at_floor = wheel_resize_rect(five_by_five, -120, bounds)
        self.assertEqual(at_floor, PixelRect(51, 51, 5, 5))
        self.assertEqual(wheel_resize_rect(at_floor, -120, bounds), PixelRect(51, 51, 5, 5))

        # Near desktop edge: refuses expansion instead of shifting center
        touching_left = PixelRect(0, 20, 100, 80)
        self.assertEqual(wheel_resize_rect(touching_left, 120, bounds), touching_left)

    def test_normalize_hierarchy_sorts_enclosing_ancestors_to_deepest_leaf(self):
        window = PixelRect(0, 0, 1000, 800)
        point = (150, 160)
        raw = [
            PixelRect(140, 150, 40, 24),   # leaf button
            PixelRect(0, 0, 1000, 800),    # identical to window -> excluded from control list
            PixelRect(100, 120, 300, 80),  # toolbar
            PixelRect(140, 150, 40, 24),   # duplicate leaf
            PixelRect(130, 145, 35, 30),   # overlapping sibling (area 1050 > 960) that does NOT contain leaf (right=165 < 180) -> excluded
            PixelRect(-20, 80, 600, 400),  # panel extending outside window -> clipped to (0, 80, 580, 400)
        ]
        chain = normalize_hierarchy(raw, point, window)
        self.assertEqual(
            chain,
            [
                PixelRect(0, 80, 580, 400),
                PixelRect(100, 120, 300, 80),
                PixelRect(140, 150, 40, 24),
            ],
        )


class OverlayModifiersAndWheelWorkflowTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        apply_theme(cls.app)

    def setUp(self):
        self.sessions = []
        self.detectors = []
        self.now = 0.0

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        for det in self.detectors:
            det.shutdown()
            det.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def make_detector(self, window_rect=PixelRect(0, 0, 1200, 900)):
        clients = []
        win_candidate = WindowCandidate(321, window_rect)

        def factory(parent):
            client = HierarchyFakeProbe(parent, [win_candidate])
            clients.append(client)
            return client

        detector = ElementDetector(probe_factory=factory, clock=lambda: self.now)
        self.detectors.append(detector)
        return detector, clients, win_candidate

    def make_session(self, detector=None, physical=None):
        geometry = self.app.primaryScreen().geometry()
        physical = physical or PixelRect(0, 0, geometry.width(), geometry.height())
        mapping = ScreenMapping(
            "primary",
            physical,
            PixelRect(geometry.x(), geometry.y(), geometry.width(), geometry.height()),
            physical.width / geometry.width(),
        )
        image = QImage(physical.width, physical.height, QImage.Format.Format_RGB32)
        image.fill(QColor("#1e293b"))
        with patch("ui.overlay.cursor_position", return_value=(200, 200)):
            session = CaptureSession(self.app, [ScreenFrame(mapping, image, "synthetic")], 20_000_000, detector=detector)
        self.sessions.append(session)
        return session

    def send_key(self, widget, event_type, key, modifiers=Qt.KeyboardModifier.NoModifier):
        self.app.sendEvent(widget, QKeyEvent(event_type, key, modifiers))

    def send_wheel(self, widget, pos, delta_y, phase=Qt.ScrollPhase.NoScrollPhase):
        pt = QPointF(pos[0], pos[1])
        ev = QWheelEvent(
            pt,
            pt,
            QPoint(0, 0),
            QPoint(0, delta_y),
            Qt.MouseButton.NoButton,
            Qt.KeyboardModifier.NoModifier,
            phase,
            False,
        )
        self.app.sendEvent(widget, ev)

    def test_pre_selection_wheel_steps_parent_and_child_hierarchy_and_resets_on_move(self):
        win_rect = PixelRect(20, 30, 900, 700)
        panel_rect = PixelRect(60, 80, 600, 450)
        toolbar_rect = PixelRect(100, 120, 400, 60)
        button_rect = PixelRect(180, 130, 80, 36)

        detector, clients, _ = self.make_detector(win_rect)
        session = self.make_session(detector=detector, physical=PixelRect(0, 0, 1200, 900))
        window = session.windows[0]
        detector.begin_session(exclude=[int(window.winId())])

        hover_pt = (200, 145)
        session.cursor = hover_pt
        detector.request(hover_pt)
        detector.pump()
        clients[0].reply_chain(
            [
                [panel_rect.x, panel_rect.y, panel_rect.width, panel_rect.height],
                [toolbar_rect.x, toolbar_rect.y, toolbar_rect.width, toolbar_rect.height],
                [button_rect.x, button_rect.y, button_rect.width, button_rect.height],
            ]
        )
        self.assertEqual(session.hover.rect, button_rect)
        self.assertEqual(session.hover.kind, "control")

        with patch("ui.overlay.cursor_position", return_value=hover_pt):
            # Step UP: button -> toolbar -> panel -> window (clamped at root window)
            self.send_wheel(window, hover_pt, 120)
            self.assertEqual(session.hover.rect, toolbar_rect)
            self.send_wheel(window, hover_pt, 120)
            self.assertEqual(session.hover.rect, panel_rect)
            self.send_wheel(window, hover_pt, 120)
            self.assertEqual(session.hover.rect, win_rect)
            self.assertEqual(session.hover.kind, "window")
            self.send_wheel(window, hover_pt, 120)
            self.assertEqual(session.hover.rect, win_rect)

            # Step DOWN: window -> panel -> toolbar -> button (clamped at deepest leaf)
            self.send_wheel(window, hover_pt, -120)
            self.assertEqual(session.hover.rect, panel_rect)
            self.send_wheel(window, hover_pt, -120)
            self.assertEqual(session.hover.rect, toolbar_rect)
            self.send_wheel(window, hover_pt, -120)
            self.assertEqual(session.hover.rect, button_rect)
            self.send_wheel(window, hover_pt, -120)
            self.assertEqual(session.hover.rect, button_rect)

            # Step UP to panel, then move cursor within button: cache hit resets back to deepest leaf!
            self.send_wheel(window, hover_pt, 120)
            self.send_wheel(window, hover_pt, 120)
            self.assertEqual(session.hover.rect, panel_rect)

        moved_pt = (210, 150)
        session.cursor = moved_pt
        detector.request(moved_pt)
        self.assertEqual(session.hover.rect, button_rect)

    def test_post_selection_wheel_resizes_symmetrically_and_ignores_momentum_or_toolbar(self):
        session = self.make_session()
        window = session.windows[0]
        window.show()
        session.begin_drag((100, 100))
        session.end_drag((108, 106))  # 9 x 7
        self.assertEqual(session.selection, PixelRect(100, 100, 9, 7))

        with patch("ui.overlay.cursor_position", return_value=(104, 103)):
            # ScrollMomentum is ignored
            self.send_wheel(window, (104, 103), 120, phase=Qt.ScrollPhase.ScrollMomentum)
            self.assertEqual(session.selection, PixelRect(100, 100, 9, 7))

            # Wheel UP expands to 11x9 at (99, 99)
            self.send_wheel(window, (104, 103), 120)
            self.assertEqual(session.selection, PixelRect(99, 99, 11, 9))

            # Wheel DOWN twice shrinks to 9x7 -> 7x5, then stops because next height would be 3 (< 5)
            self.send_wheel(window, (104, 103), -120)
            self.send_wheel(window, (104, 103), -120)
            self.assertEqual(session.selection, PixelRect(101, 101, 7, 5))
            self.send_wheel(window, (104, 103), -120)
            self.assertEqual(session.selection, PixelRect(101, 101, 7, 5))

            # Wheel over visible toolbar is ignored
            window.place_toolbar()
            tb_center = window.toolbar.geometry().center()
            self.send_wheel(window, (tb_center.x(), tb_center.y()), 120)
            self.assertEqual(session.selection, PixelRect(101, 101, 7, 5))

    def test_live_shift_alt_and_space_modifiers_during_drag_and_persistent_ratio_preservation(self):
        session = self.make_session()
        window = session.windows[0]
        initial_format = session.magnifier_options.color_format

        # 1. Start new drag, press Shift mid-drag -> snaps immediately to 1:1 square;
        # press Space mid-drag -> pans selection without toggling toolbar; release Space -> resumes resize!
        session.begin_drag((100, 100))
        session.update_drag((160, 130))
        self.assertEqual(session.selection, PixelRect(100, 100, 61, 31))

        self.send_key(window, QEvent.Type.KeyPress, Qt.Key.Key_Shift, Qt.KeyboardModifier.ShiftModifier)
        self.assertEqual(session.selection, PixelRect(100, 100, 61, 61))

        self.send_key(window, QEvent.Type.KeyPress, Qt.Key.Key_Space, Qt.KeyboardModifier.ShiftModifier)
        session.update_drag((200, 150))  # pan by (+40, +20)
        self.assertEqual(session.selection, PixelRect(140, 120, 61, 61))
        self.assertNotIn("user", session._toolbar_hidden_reasons)

        self.send_key(window, QEvent.Type.KeyRelease, Qt.Key.Key_Space, Qt.KeyboardModifier.ShiftModifier)
        # Releasing Space keeps exact panned position without jumping, and subsequent drag continues smoothly
        self.assertEqual(session.selection, PixelRect(140, 120, 61, 61))
        session.update_drag((210, 155))
        self.assertEqual(session.selection, PixelRect(140, 120, 71, 71))

        # Releasing Shift mid-drag restores free aspect ratio and does NOT switch magnifier color format
        self.send_key(window, QEvent.Type.KeyRelease, Qt.Key.Key_Shift)
        self.assertEqual(session.selection, PixelRect(140, 120, 71, 36))
        session.end_drag((210, 155))
        self.assertEqual(session.magnifier_options.color_format, initial_format)
        self.assertFalse(window.toolbar.isHidden())

        # 2. Persistent locked_aspect_ratio (2:1) is temporarily overridden by Shift (1:1) and restored on Shift release
        session.selection = PixelRect(200, 200, 200, 100)
        session.locked_aspect_ratio = 2.0
        se = (399, 299)
        session.begin_drag(se)
        session.update_drag((439, 309))
        self.assertEqual((session.selection.width, session.selection.height), (240, 120))

        self.send_key(window, QEvent.Type.KeyPress, Qt.Key.Key_Shift, Qt.KeyboardModifier.ShiftModifier)
        self.assertEqual(session.selection.width, session.selection.height)

        self.send_key(window, QEvent.Type.KeyRelease, Qt.Key.Key_Shift)
        self.assertAlmostEqual(session.locked_aspect_ratio, 2.0)
        self.assertEqual((session.selection.width, session.selection.height), (240, 120))
        session.end_drag((439, 309))

        # 3. Alt live toggle during handle resize switches to/from center-anchored symmetric resize
        session.locked_aspect_ratio = None
        session.selection = PixelRect(200, 200, 101, 81)  # center = (250, 240)
        session.begin_drag((300, 240))  # East handle
        session.update_drag((320, 240))
        self.assertEqual(session.selection, PixelRect(200, 200, 121, 81))

        self.send_key(window, QEvent.Type.KeyPress, Qt.Key.Key_Alt, Qt.KeyboardModifier.AltModifier)
        self.assertEqual(session.selection, PixelRect(180, 200, 141, 81))

        self.send_key(window, QEvent.Type.KeyRelease, Qt.Key.Key_Alt)
        self.assertEqual(session.selection, PixelRect(200, 200, 121, 81))
        session.end_drag((320, 240))

    def test_shift_left_press_on_existing_selection_moves_or_resizes_instead_of_resetting(self):
        session = self.make_session()
        window = session.windows[0]
        session.selection = PixelRect(100, 100, 201, 101)

        # Shift + LeftMousePress inside existing selection -> axis-locked move (not reset to 1x1!)
        press_inside = QMouseEvent(
            QEvent.Type.MouseButtonPress,
            QPointF(180, 150),
            QPointF(180, 150),
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.ShiftModifier,
        )
        with patch("ui.overlay.cursor_position", return_value=(180, 150)):
            self.app.sendEvent(window, press_inside)
        self.assertEqual(session.drag_operation, "move")
        session.update_drag((230, 165))  # |dx|=50 > |dy|=15 -> horizontal lock
        self.assertEqual(session.selection, PixelRect(150, 100, 201, 101))
        session.end_drag((230, 165))
        self.send_key(window, QEvent.Type.KeyRelease, Qt.Key.Key_Shift)

        # Shift + LeftMousePress on SE corner handle -> 1:1 square resize
        se_pt = (session.selection.right - 1, session.selection.bottom - 1)
        press_se = QMouseEvent(
            QEvent.Type.MouseButtonPress,
            QPointF(*se_pt),
            QPointF(*se_pt),
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.ShiftModifier,
        )
        with patch("ui.overlay.cursor_position", return_value=se_pt):
            self.app.sendEvent(window, press_se)
        self.assertEqual(session.drag_operation, "se")
        target_pt = (se_pt[0] + 40, se_pt[1] + 10)
        session.end_drag(target_pt)
        self.assertEqual(session.selection.width, session.selection.height)


if __name__ == "__main__":
    unittest.main()
