"""Service scheduling tests: no real providers, desktop windows or input."""
import os
import unittest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PySide6.QtCore import QEvent, QObject, Signal
from PySide6.QtWidgets import QApplication

from core.element_detector import ElementDetector
from core.geometry import PixelRect
from core.window_inventory import WindowCandidate, candidate_at


class FakeProbe(QObject):
    message = Signal(object)
    failed = Signal(str)

    def __init__(self, parent, windows):
        super().__init__(parent)
        self.windows, self.sent, self.stopped = windows, [], False

    def start(self, excluded):
        self.excluded = excluded
        self.message.emit({"type": "snapshot", "windows": [w.to_dict() for w in self.windows]})

    def send(self, request):
        self.sent.append(request)

    def reply(self, rect, request=None):
        request = request or self.sent[-1]
        self.message.emit({"type": "probe", "id": request["id"], "rect": rect, "backend": "fixture"})

    def stop(self):
        self.stopped = True


class DetectorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.now = 0.0
        self.clients = []
        self.window = WindowCandidate(123, PixelRect(-100, 0, 500, 400))

        def factory(parent):
            client = FakeProbe(parent, [self.window])
            self.clients.append(client)
            return client

        self.detector = ElementDetector(probe_factory=factory, clock=lambda: self.now)
        self.results = []
        self.detector.changed.connect(self.results.append)
        self.detector.begin_session(exclude=[900])

    def tearDown(self):
        self.detector.shutdown()
        self.detector.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def test_window_order_and_half_open_edges(self):
        front = WindowCandidate(9, PixelRect(0, 0, 30, 30))
        self.assertEqual(candidate_at([front, self.window], (10, 10)), front)
        self.assertEqual(candidate_at([front, self.window], (30, 10)), self.window)
        self.assertIsNone(candidate_at([front, self.window], (500, 500)))

    def test_fallback_is_immediate_and_later_requests_still_run(self):
        self.detector.request((10, 20))
        self.assertEqual(self.results[-1].rect, self.window.rect)
        self.assertEqual(self.results[-1].kind, "window")
        self.detector.pump()
        self.clients[0].reply([0, 0, 90, 90])
        self.assertEqual(self.results[-1].kind, "control")
        self.now = 1.0
        self.detector.request((150, 150))
        self.detector.pump()
        self.assertEqual(len(self.clients[0].sent), 2)
        self.assertEqual(self.detector.deadline.interval(), 350)

    def test_latest_request_replaces_pending_and_stale_result_is_not_shown(self):
        self.detector.request((10, 20))
        self.detector.pump()
        self.detector.request((20, 30))
        self.detector.request((200, 200))
        count = len(self.results)
        self.clients[0].reply([0, 0, 90, 90])
        self.assertEqual(len(self.results), count)
        self.detector.pump()
        self.assertEqual(self.clients[0].sent[-1]["point"], (200, 200))
        self.clients[0].reply([180, 180, 100, 100])
        self.assertEqual(self.results[-1].rect, PixelRect(180, 180, 100, 100))
        self.assertEqual(self.detector.statistics["queries"], 2)

    def test_cache_expires_and_clears_obsolete_pending_request(self):
        self.detector.request((10, 20))
        self.detector.pump()
        self.clients[0].reply([0, 0, 90, 90])
        self.detector.request((200, 200))
        self.detector.request((30, 40))
        self.detector.pump()
        self.assertEqual(len(self.clients[0].sent), 1)
        self.assertEqual(self.detector.statistics["cache_hits"], 1)
        self.now = 0.2
        self.detector.request((30, 40))
        self.detector.pump()
        self.assertEqual(len(self.clients[0].sent), 2)

    def test_timeout_kills_only_owned_helper_and_restarts_after_cooldown(self):
        self.detector.request((10, 20))
        self.detector.pump()
        old = self.clients[0]
        self.detector.timed_out()
        self.assertTrue(old.stopped)
        self.assertEqual(self.results[-1].kind, "window")
        count = len(self.results)
        old.reply([0, 0, 90, 90])
        self.assertEqual(len(self.results), count)
        self.detector.request((10, 20))
        self.detector.pump()
        self.assertEqual(len(self.clients), 1)
        self.now = 1.3
        self.detector.request((10, 20))
        self.detector.pump()
        self.detector.pump()
        self.assertEqual(len(self.clients), 2)
        self.assertEqual(len(self.clients[1].sent), 1)
        self.assertEqual(self.detector.statistics["timeouts"], 1)

    def test_invalid_control_rect_retains_hwnd_fallback(self):
        self.detector.request((10, 20))
        self.detector.pump()
        self.clients[0].reply([250, 250, 30, 30])
        self.assertEqual(self.results[-1].rect, self.window.rect)
        self.assertIsNone(self.detector.cache)

    def test_clipping_controls_keeps_negative_physical_coordinates(self):
        self.detector.request((-90, 20))
        self.detector.pump()
        self.clients[0].reply([-120, 10, 80, 50])
        self.assertEqual(self.results[-1].rect, PixelRect(-100, 10, 60, 50))

    def test_pause_and_cancel_discard_inflight_results(self):
        self.detector.request((10, 20))
        self.detector.pump()
        self.detector.pause()
        count = len(self.results)
        self.clients[0].reply([0, 0, 90, 90])
        self.assertEqual(len(self.results), count)
        self.detector.end_session()
        self.assertTrue(self.clients[0].stopped)
        self.assertFalse(self.detector.active)
        self.assertFalse(self.detector.deadline.isActive())


if __name__ == "__main__":
    unittest.main()
