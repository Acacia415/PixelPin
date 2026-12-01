"""Tests for Screenshot/UIDetection modes and ElementDetectionPadding settings."""
from dataclasses import replace
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QObject, QPointF, QRect, QSize, Qt, Signal
from PySide6.QtGui import QColor, QImage, QMouseEvent
from PySide6.QtWidgets import QApplication, QMessageBox

from core.capture import ScreenFrame
from core.capture_detection import (
    DEFAULT_DETECTION_PADDING,
    DEFAULT_UI_DETECTION,
    MAX_DETECTION_PADDING,
    MIN_DETECTION_PADDING,
    UIDetectionMode,
    apply_detection_padding,
)
from core.element_detector import Detection, ElementDetector
from core.geometry import PixelRect, ScreenMapping
from core.settings_transfer import export_settings, import_settings
from ui.overlay import CaptureSession
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings


class _ModeStubProbe(QObject):
    message = Signal(object)
    failed = Signal(str)

    def __init__(self, parent=None):
        super().__init__(parent)
        self.started = False
        self.sent = []

    def start(self, exclude):
        self.started = True

    def send(self, message):
        self.sent.append(message)

    def stop(self):
        pass


class _SessionDetectorStub(QObject):
    changed = Signal(object)

    def __init__(self, mode=2):
        super().__init__()
        self.mode = mode
        self.begun = False
        self.requested = []
        self.stepped = []

    def begin_session(self, exclude=()):
        self.begun = True

    def request(self, point):
        self.requested.append(point)

    def step_hierarchy(self, point, delta):
        self.stepped.append((point, delta))
        return None

    def pause(self):
        pass

    def end_session(self):
        pass


class CaptureDetectionPureLogicTests(unittest.TestCase):
    def test_constants_and_qrect_padding_parity(self):
        self.assertEqual(DEFAULT_UI_DETECTION, int(UIDetectionMode.ELEMENTS))
        self.assertEqual(DEFAULT_DETECTION_PADDING, 0)
        self.assertEqual(MIN_DETECTION_PADDING, -50)
        self.assertEqual(MAX_DETECTION_PADDING, 999)

        bounds = PixelRect(-100, -50, 1000, 700)
        base = PixelRect(10, 20, 100, 60)
        self.assertEqual(apply_detection_padding(base, 0, bounds), base)
        self.assertEqual(apply_detection_padding(PixelRect(-95, -45, 50, 40), 12, bounds), PixelRect(-100, -50, 67, 57))
        self.assertIsNone(apply_detection_padding(PixelRect(950, 680, 40, 30), 0, bounds))

        for x in (-17, -4, 0, 15):
            for y in (-19, 0, 22):
                for width, height in ((1, 1), (5, 7), (20, 14), (101, 80)):
                    for pad in (-50, -9, -1):
                        src = PixelRect(x, y, width, height)
                        clipped = src.intersection(bounds)
                        qrect = QRect(clipped.x, clipped.y, clipped.width, clipped.height)
                        center = qrect.center()
                        qrect.setSize(QSize(max(1, clipped.width + 2 * pad), max(1, clipped.height + 2 * pad)))
                        qrect.moveCenter(center)
                        expected = PixelRect(qrect.x(), qrect.y(), qrect.width(), qrect.height())
                        self.assertEqual(apply_detection_padding(src, pad, bounds), expected)


class ElementDetectorModeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.detectors = []

    def tearDown(self):
        for detector in self.detectors:
            detector.shutdown()
            detector.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def test_detector_none_window_only_and_elements_modes(self):
        created = []

        def factory(parent):
            probe = _ModeStubProbe(parent)
            created.append(probe)
            return probe

        now = [10.0]
        none_detector = ElementDetector(probe_factory=factory, clock=lambda: now[0], mode=UIDetectionMode.NONE)
        self.detectors.append(none_detector)
        emitted = []
        none_detector.changed.connect(emitted.append)
        none_detector.begin_session()
        self.assertEqual(len(created), 0)
        none_detector.request((100, 100))
        self.assertEqual(emitted, [None])
        self.assertIsNone(none_detector.step_hierarchy((100, 100), 120))
        none_detector.end_session()

        win_detector = ElementDetector(probe_factory=factory, clock=lambda: now[0], mode=UIDetectionMode.WINDOW_ONLY)
        self.detectors.append(win_detector)
        win_events = []
        win_detector.changed.connect(win_events.append)
        win_detector.begin_session()
        self.assertEqual(len(created), 1)
        win_rect = PixelRect(20, 20, 300, 200)
        win_detector.received({
            "type": "snapshot",
            "windows": [{"hwnd": 101, "rect": [20, 20, 300, 200], "class_name": "TestWin", "title": "Win"}],
        })
        win_detector.request((80, 90))
        self.assertEqual(len(win_events), 1)
        self.assertEqual(win_events[0].kind, "window")
        self.assertEqual(win_events[0].rect, win_rect)
        self.assertEqual(created[0].sent, [])
        self.assertFalse(win_detector.pump_timer.isActive())
        self.assertIsNone(win_detector.step_hierarchy((80, 90), 120))
        win_detector.end_session()

        elem_detector = ElementDetector(probe_factory=factory, clock=lambda: now[0], mode=UIDetectionMode.ELEMENTS)
        self.detectors.append(elem_detector)
        elem_events = []
        elem_detector.changed.connect(elem_events.append)
        elem_detector.begin_session()
        elem_detector.received({
            "type": "snapshot",
            "windows": [{"hwnd": 101, "rect": [20, 20, 300, 200], "class_name": "TestWin", "title": "Win"}],
        })
        elem_detector.request((80, 90))
        elem_detector.pump()
        self.assertEqual(len(created[1].sent), 1)
        self.assertEqual(created[1].sent[0]["command"], "probe")
        elem_detector.received({
            "type": "probe",
            "id": created[1].sent[0]["id"],
            "hwnd": 101,
            "rect": [40, 50, 100, 60],
            "chain": [[30, 30, 200, 120], [40, 50, 100, 60]],
            "backend": "UIA",
        })
        self.assertEqual(elem_events[-1].kind, "control")
        stepped = elem_detector.step_hierarchy((80, 90), 120)
        self.assertEqual(stepped.rect, PixelRect(30, 30, 200, 120))
        elem_detector.end_session()


class CaptureDetectionSettingsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1] / "work", prefix="detect-cfg-")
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

    def test_validation_bool_compatibility_and_transfer(self):
        defaults = Settings()
        self.assertEqual(defaults.element_detection, 2)
        self.assertEqual(defaults.capture_detection_padding, 0)
        self.assertEqual(Settings(element_detection=True).element_detection, 2)
        self.assertEqual(Settings(element_detection=False).element_detection, 0)

        for field, bad_value in (
            ("element_detection", -1),
            ("element_detection", 3),
            ("element_detection", "2"),
            ("capture_detection_padding", -51),
            ("capture_detection_padding", 1000),
            ("capture_detection_padding", True),
            ("capture_detection_padding", "0"),
        ):
            with self.subTest(field=field, bad_value=bad_value), self.assertRaises(ValueError):
                replace(defaults, **{field: bad_value}).validate()

        legacy_file = self.root / "settings.json"
        legacy_file.write_text(json.dumps({"element_detection": False}), encoding="utf-8")
        self.assertEqual(Settings.load().element_detection, 0)
        legacy_file.write_text(json.dumps({"element_detection": True}), encoding="utf-8")
        self.assertEqual(Settings.load().element_detection, 2)

        saved = Settings(element_detection=1, capture_detection_padding=-15, desktop_toolbar_mode=0)
        saved.save()
        loaded = Settings.load()
        self.assertEqual(loaded.element_detection, 1)
        self.assertEqual(loaded.capture_detection_padding, -15)

        profile = self.root / "detect-profile.json"
        export_settings(saved, profile)
        imported = import_settings(profile, Settings(desktop_toolbar_mode=0))
        self.assertEqual(imported.element_detection, 1)
        self.assertEqual(imported.capture_detection_padding, -15)
        self.assertEqual(imported.desktop_toolbar_mode, 0)

        legacy_profile = self.root / "legacy-profile.json"
        legacy_profile.write_text(
            json.dumps({"schema": "pixelpin-settings", "version": 1, "settings": {"element_detection": False}}),
            encoding="utf-8",
        )
        self.assertEqual(import_settings(legacy_profile, Settings(desktop_toolbar_mode=0)).element_detection, 0)

    def test_settings_dialog_controls_bolding_and_restore(self):
        initial = Settings(element_detection=1, capture_detection_padding=12, settings_nondefault_plain=False)
        dialog = SettingsDialog(initial)
        self.dialogs.append(dialog)
        emitted = []
        dialog.settings_changed.connect(emitted.append)

        mode_combo = dialog.element_detection
        padding_spin = dialog.extra_controls["capture_detection_padding"]
        self.assertEqual(mode_combo.currentData(), 1)
        self.assertEqual(padding_spin.value(), 12)
        self.assertTrue(mode_combo._settings_label.font().bold())
        self.assertTrue(padding_spin._settings_label.font().bold())

        mode_combo.setCurrentIndex(mode_combo.findData(0))
        padding_spin.setValue(-25)
        self.assertEqual(emitted[-1].element_detection, 0)
        self.assertEqual(emitted[-1].capture_detection_padding, -25)

        with patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes):
            dialog.restore_defaults()
        self.assertEqual(dialog.candidate().element_detection, 2)
        self.assertEqual(dialog.candidate().capture_detection_padding, 0)
        self.assertFalse(mode_combo._settings_label.font().bold())
        self.assertFalse(padding_spin._settings_label.font().bold())


class CaptureDetectionOverlayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        geometry = self.app.primaryScreen().geometry()
        self.width = max(400, geometry.width())
        self.height = max(300, geometry.height())
        self.mapping = ScreenMapping(
            "synthetic",
            PixelRect(0, 0, self.width, self.height),
            PixelRect(geometry.x(), geometry.y(), self.width, self.height),
            1,
        )
        self.image = QImage(self.width, self.height, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#101010"))
        self.sessions = []

    def tearDown(self):
        for session in self.sessions:
            if session.active:
                session.cancel()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def make_session(self, cursor=(150, 120), detector=None, **pref_overrides):
        prefs = Settings(capture_switch_animation=False, **pref_overrides)
        with patch("ui.overlay.cursor_position", return_value=cursor):
            session = CaptureSession(
                self.app,
                [ScreenFrame(self.mapping, self.image.copy(), "synthetic")],
                10_000_000,
                detector=detector,
                preferences=prefs,
            )
            session.cursor = cursor
            session.show()
        session.timer.stop()
        self.app.processEvents()
        self.sessions.append(session)
        return session

    def test_overlay_detection_modes_padding_wheel_guard_and_negative_click(self):
        stub_none = _SessionDetectorStub()
        s_none = self.make_session(detector=stub_none, element_detection=0)
        self.assertIsNone(s_none.detector)
        self.assertFalse(stub_none.begun)
        self.assertEqual(stub_none.requested, [])

        stub_win = _SessionDetectorStub()
        s_win = self.make_session(detector=stub_win, element_detection=1, capture_detection_padding=10)
        self.assertEqual(stub_win.mode, 1)
        self.assertTrue(stub_win.begun)
        self.assertFalse(s_win.handle_wheel((150, 120), 120))
        self.assertEqual(stub_win.stepped, [])
        stub_win.changed.emit(Detection((150, 120), 1, PixelRect(5, 5, 180, 140), 101))
        self.assertEqual(s_win.hover.rect, PixelRect(0, 0, 195, 155))

        # Negative padding shrinks hover rect inside cursor at edge, yet plain click confirms it.
        stub_neg = _SessionDetectorStub()
        edge_cursor = (102, 102)
        s_neg = self.make_session(
            cursor=edge_cursor,
            detector=stub_neg,
            element_detection=2,
            capture_detection_padding=-10,
        )
        raw = PixelRect(100, 100, 100, 80)
        stub_neg.changed.emit(Detection((160, 140), 1, raw, 202, "control", "UIA"))
        self.assertEqual(s_neg.hover.rect, PixelRect(110, 110, 80, 60))

        win = s_neg.windows[0]
        local_pt = QPointF(*edge_cursor)
        press = QMouseEvent(
            QEvent.Type.MouseButtonPress,
            local_pt,
            local_pt,
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.NoModifier,
        )
        release = QMouseEvent(
            QEvent.Type.MouseButtonRelease,
            local_pt,
            local_pt,
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.NoButton,
            Qt.KeyboardModifier.NoModifier,
        )
        self.app.sendEvent(win, press)
        self.app.sendEvent(win, release)
        self.assertEqual(s_neg.selection, PixelRect(110, 110, 80, 60))
        self.assertIsNone(s_neg.hover)

        # Shift+Left click ignores hover candidate and creates manual 1x1 selection at press point.
        s_shift = self.make_session(
            cursor=edge_cursor,
            detector=_SessionDetectorStub(),
            element_detection=2,
            capture_detection_padding=-10,
        )
        s_shift.detector.changed.emit(Detection((160, 140), 1, raw, 202, "control", "UIA"))
        shift_win = s_shift.windows[0]
        shift_press = QMouseEvent(
            QEvent.Type.MouseButtonPress,
            local_pt,
            local_pt,
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.LeftButton,
            Qt.KeyboardModifier.ShiftModifier,
        )
        shift_release = QMouseEvent(
            QEvent.Type.MouseButtonRelease,
            local_pt,
            local_pt,
            Qt.MouseButton.LeftButton,
            Qt.MouseButton.NoButton,
            Qt.KeyboardModifier.ShiftModifier,
        )
        self.app.sendEvent(shift_win, shift_press)
        self.app.sendEvent(shift_win, shift_release)
        self.assertEqual(s_shift.selection, PixelRect(102, 102, 1, 1))
