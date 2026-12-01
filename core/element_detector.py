"""Asynchronous HWND-first detection with disposable accessibility processes."""
from dataclasses import dataclass
import json
import logging
import os
from pathlib import Path
import queue
import subprocess
import sys
import threading
import time

from PySide6.QtCore import QObject, QTimer, Signal

from core.capture_detection import UIDetectionMode
from core.geometry import PixelRect
from core.window_inventory import WindowCandidate, candidate_at

log = logging.getLogger(__name__)


@dataclass(frozen=True)
class Detection:
    point: tuple
    generation: int
    rect: PixelRect
    hwnd: int
    kind: str = "window"
    backend: str = "HWND"


def _read_results(stream, messages):
    try:
        while True:
            line = stream.readline(512 * 1024)
            if not line:
                break
            if not line.endswith("\n"):
                raise ValueError("Oversized detector response")
            messages.put(json.loads(line))
    except Exception as exc:
        messages.put({"type": "error", "error": str(exc)[:300]})
    finally:
        messages.put({"type": "error", "error": "Detection helper exited"})


def _reap(process):
    try:
        process.wait(timeout=2)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=2)
    finally:
        for stream in (process.stdin, process.stdout):
            if stream:
                stream.close()


class ProbeClient(QObject):
    message = Signal(object)
    failed = Signal(str)

    def __init__(self, parent=None):
        super().__init__(parent)
        self.process = None
        self.messages = queue.SimpleQueue()
        self.timer = QTimer(self)
        self.timer.setInterval(12)
        self.timer.timeout.connect(self.poll)

    def start(self, exclude):
        from utils.settings import data_directory
        from utils.storage_policy import is_frozen_app
        work = data_directory().parent / "work"
        work.mkdir(parents=True, exist_ok=True)
        environment = os.environ.copy()
        environment.update(PYTHONUTF8="1", TEMP=str(work), TMP=str(work))
        if is_frozen_app():
            cmd = [str(Path(sys.executable).resolve()), "--internal-detector-worker"]
        else:
            # Windows venv's python.exe is a redirector which starts another process.
            # Launch the real interpreter with our venv packages explicitly, so kill()
            # terminates the actual COM caller even when it never returns.
            root = Path(__file__).resolve().parents[1]
            packages = Path(sys.prefix) / "Lib" / "site-packages"
            environment["PYTHONPATH"] = os.pathsep.join((str(root), str(packages)))
            python = Path(getattr(sys, "_base_executable", sys.executable)).with_name("python.exe")
            cmd = [str(python), "-u", "-m", "core.detector_worker"]
        try:
            self.process = subprocess.Popen(cmd,
                cwd=work, env=environment, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL, text=True, encoding="utf-8", bufsize=1,
                creationflags=subprocess.CREATE_NO_WINDOW)
            threading.Thread(target=_read_results, args=(self.process.stdout, self.messages), daemon=True).start()
            self.timer.start()
            self.send({"command": "snapshot", "exclude": list(exclude)})
        except Exception as exc:
            self.failed.emit(str(exc))

    def send(self, message):
        try:
            if self.process is None or self.process.poll() is not None:
                raise OSError("Detection helper is not running")
            self.process.stdin.write(json.dumps(message) + "\n")
            self.process.stdin.flush()
        except (OSError, ValueError) as exc:
            self.failed.emit(str(exc))

    def poll(self):
        while not self.messages.empty():
            message = self.messages.get()
            if message.get("type") == "error":
                self.failed.emit(str(message.get("error")))
                return
            self.message.emit(message)

    def stop(self):
        self.timer.stop()
        process, self.process = self.process, None
        if process:
            if process.poll() is None:
                process.kill()
            threading.Thread(target=_reap, args=(process,), daemon=True).start()


class ElementDetector(QObject):
    changed = Signal(object)

    def __init__(self, parent=None, probe_factory=ProbeClient, clock=time.monotonic,
                 mode: int = int(UIDetectionMode.ELEMENTS)):
        super().__init__(parent)
        self.probe_factory, self.clock = probe_factory, clock
        self.mode = int(mode)
        self.client = None
        self.windows = []
        self.current = None
        self.pending = None
        self.inflight = None
        self.generation = 0
        self.epoch = 0
        self.active = False
        self.cold = True
        self.client_ready = False
        self.cache = None
        self._cached_chain = None
        self._hierarchy = None
        self._hierarchy_index = 0
        self.cooldown = {}
        self.excluded = []
        self.statistics = {"queries": 0, "cache_hits": 0, "timeouts": 0, "failures": 0}
        self.deadline = QTimer(self)
        self.deadline.setSingleShot(True)
        self.deadline.timeout.connect(self.timed_out)
        self.pump_timer = QTimer(self)
        self.pump_timer.setSingleShot(True)
        self.pump_timer.timeout.connect(self.pump)

    def begin_session(self, exclude=()):
        self.end_session()
        self.active = True
        self.excluded = list(exclude)
        self.windows, self.cooldown, self.cache = [], {}, None
        self._cached_chain = None
        self._hierarchy = None
        self._hierarchy_index = 0
        if self.mode == UIDetectionMode.NONE:
            return
        self._start_client()

    def _start_client(self):
        if not self.active:
            return
        self.epoch += 1
        epoch = self.epoch
        self.cold = True
        self.client_ready = False
        self.client = self.probe_factory(self)
        self.client.message.connect(lambda message: self.received(message) if epoch == self.epoch else None)
        self.client.failed.connect(lambda error: self.helper_failed(error) if epoch == self.epoch else None)
        self.deadline.start(1800)
        self.client.start(self.excluded)

    def request(self, point):
        if not self.active:
            return
        if self.mode == UIDetectionMode.NONE:
            self._hierarchy = None
            self._hierarchy_index = 0
            self.pending = None
            self.pump_timer.stop()
            self.changed.emit(None)
            return
        point = tuple(point)
        self.generation += 1
        self.current = (self.generation, point)
        self.pending = None
        candidate = candidate_at(self.windows, point)
        if candidate is None:
            self._hierarchy = None
            self._hierarchy_index = 0
            self.changed.emit(None)
            return
        self._hierarchy = (candidate.hwnd, [candidate.rect], "HWND")
        self._hierarchy_index = 0
        self.changed.emit(Detection(point, self.generation, candidate.rect, candidate.hwnd))
        if self.mode == UIDetectionMode.WINDOW_ONLY:
            self.pump_timer.stop()
            return
        if self.cache:
            hwnd, rect, backend, expiry = self.cache
            if hwnd == candidate.hwnd and expiry > self.clock() and rect.contains(point):
                self.statistics["cache_hits"] += 1
                raw_controls = (
                    self._cached_chain[1]
                    if self._cached_chain and self._cached_chain[0] == hwnd
                    else [rect]
                )
                controls = [r for r in raw_controls if r.contains(point) and r != candidate.rect]
                if not controls or controls[-1] != rect:
                    controls.append(rect)
                levels = [candidate.rect, *controls]
                self._hierarchy = (hwnd, levels, backend)
                self._hierarchy_index = len(levels) - 1
                self.changed.emit(Detection(point, self.generation, rect, hwnd, "control", backend))
                return
        self.pending = (self.generation, point, candidate)
        if self.cooldown.get(candidate.hwnd, 0) <= self.clock():
            self.pump_timer.start(35)

    def query_rect_at(self, point) -> PixelRect | None:
        if not self.active or self.mode == UIDetectionMode.NONE:
            return None
        pt = (int(point[0]), int(point[1]))
        candidate = candidate_at(self.windows, pt)
        if candidate is None:
            return None
        if self.mode == UIDetectionMode.ELEMENTS:
            if self._cached_chain and self._cached_chain[0] == candidate.hwnd:
                controls = [r for r in self._cached_chain[1] if r.contains(pt)]
                if controls:
                    return controls[-1]
            if self._hierarchy and self._hierarchy[0] == candidate.hwnd:
                levels = [r for r in self._hierarchy[1] if r.contains(pt)]
                if levels:
                    return levels[-1]
        return candidate.rect

    def step_hierarchy(self, point, delta):
        if not self.active or delta == 0 or self.mode != UIDetectionMode.ELEMENTS:
            return None
        point = tuple(point)
        candidate = candidate_at(self.windows, point)
        if candidate is None:
            return None
        if self._hierarchy is None or self._hierarchy[0] != candidate.hwnd:
            levels = [candidate.rect]
            backend = "HWND"
            idx = 0
        else:
            _, prev_levels, backend = self._hierarchy
            levels = [candidate.rect] + [
                r for r in prev_levels[1:] if r.contains(point) and r != candidate.rect
            ]
            idx = min(self._hierarchy_index, len(levels) - 1)
        new_idx = max(0, idx - 1) if delta > 0 else min(len(levels) - 1, idx + 1)
        self.generation += 1
        self.current = (self.generation, point)
        self.pending = None
        self.pump_timer.stop()
        self._hierarchy = (candidate.hwnd, levels, backend)
        self._hierarchy_index = new_idx
        rect = levels[new_idx]
        kind = "window" if new_idx == 0 else "control"
        det_backend = "HWND" if new_idx == 0 else backend
        detection = Detection(point, self.generation, rect, candidate.hwnd, kind, det_backend)
        self.changed.emit(detection)
        return detection

    def pump(self):
        if not self.active or self.inflight or not self.pending:
            return
        generation, point, candidate = self.pending
        if self.cooldown.get(candidate.hwnd, 0) > self.clock():
            return
        if self.client is None:
            self._start_client()
            return
        if not self.client_ready:
            return
        self.pending = None
        self.inflight = (generation, point, candidate)
        self.statistics["queries"] += 1
        self.deadline.start(1000 if self.cold else 350)
        self.client.send({"command": "probe", "id": generation, "point": point,
                          "hwnd": candidate.hwnd,
                          "window": [candidate.rect.x, candidate.rect.y, candidate.rect.width, candidate.rect.height]})

    def received(self, message):
        if not self.active:
            return
        if message.get("type") == "snapshot":
            self.deadline.stop()
            self.client_ready = True
            self.windows = [WindowCandidate.from_dict(value) for value in message["windows"]]
            if self.current:
                self.request(self.current[1])
            return
        if message.get("type") != "probe" or not self.inflight:
            return
        generation, point, candidate = self.inflight
        if message.get("id") != generation:
            return
        self.deadline.stop()
        self.inflight = None
        self.cold = False
        raw_items = message.get("chain")
        if not raw_items and message.get("rect"):
            raw_items = [message["rect"]]
        controls = []
        for item in raw_items or []:
            clipped = PixelRect(*item).intersection(candidate.rect)
            if clipped and clipped.contains(point) and clipped != candidate.rect:
                if not controls or clipped != controls[-1]:
                    controls.append(clipped)
        if controls:
            leaf = controls[-1]
            backend = message.get("backend", "accessibility")
            expiry = self.clock() + 0.18
            self.cache = (candidate.hwnd, leaf, backend, expiry)
            self._cached_chain = (candidate.hwnd, controls, backend, expiry)
            if self.current == (generation, point):
                levels = [candidate.rect, *controls]
                self._hierarchy = (candidate.hwnd, levels, backend)
                self._hierarchy_index = len(levels) - 1
                self.changed.emit(Detection(point, generation, leaf, candidate.hwnd, "control", backend))
        else:
            self.cooldown[candidate.hwnd] = self.clock() + 0.4
        if self.pending:
            self.pump_timer.start(35)

    def helper_failed(self, error):
        self.statistics["failures"] += 1
        log.warning("Element detector fell back to HWND: %s", error)
        self._drop_client()

    def timed_out(self):
        self.statistics["timeouts"] += 1
        log.info("Element detector deadline reached; returning HWND bounds")
        self._drop_client()

    def _drop_client(self):
        if self.inflight:
            self.cooldown[self.inflight[2].hwnd] = self.clock() + 1.2
        self.deadline.stop()
        self.pump_timer.stop()
        self.inflight = None
        self.client_ready = False
        self.epoch += 1
        if self.client:
            self.client.stop()
            self.client.deleteLater()
            self.client = None

    def pause(self):
        self.generation += 1
        self.current = self.pending = None
        self.pump_timer.stop()

    def end_session(self):
        self.active = False
        self.pause()
        self._drop_client()
        self.windows = []
        self.cache = None
        self._cached_chain = None
        self._hierarchy = None
        self._hierarchy_index = 0

    def shutdown(self):
        self.end_session()
