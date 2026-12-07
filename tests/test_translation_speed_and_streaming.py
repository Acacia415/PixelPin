"""Loopback HTTP and offscreen regression tests for screenshot translation."""
from __future__ import annotations

import base64
from contextlib import contextmanager
from dataclasses import replace
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from threading import Event, Thread
import time
import unittest
from unittest.mock import patch
import urllib.error
from io import BytesIO

from PySide6.QtCore import QEvent, QObject, Qt, Signal
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication
from shiboken6 import isValid

from core.geometry import PixelRect
from core.ocr import OcrLine, OcrResult
from core.translation_memory import TranslationMemory
from core.translator import (
    AiLlmTranslator, AsyncTranslateRunner, TranslatedBlock, TranslationOutcome,
    translate_screenshot,
)
from ui.inplace_translation import PinTranslation
from ui.pin import PinWindow
from ui.translate_window import TranslateWindow
from utils.settings import Settings


def _json_content(content):
    return json.dumps({"choices": [{"message": {"content": content}}]}).encode()


def _sse_payload(content, **other):
    event = {"choices": [{"delta": {"content": content, **other}}]}
    return b"data: " + json.dumps(event, ensure_ascii=False).encode() + b"\r\n\r\n"


@contextmanager
def _http_server(reply):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def do_POST(self):
            body = self.rfile.read(int(self.headers["Content-Length"]))
            reply(self, json.loads(body))

        def log_message(self, *args):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = Thread(target=server.serve_forever, kwargs={"poll_interval": 0.02})
        thread.start()
        try:
            yield f"http://127.0.0.1:{server.server_port}/v1"
        finally:
            server.shutdown()
            thread.join(2)


def _send(handler, data, *, status=200, content_type="application/json"):
    handler.send_response(status)
    handler.send_header("Content-Type", content_type)
    handler.send_header("Content-Length", str(len(data)))
    handler.end_headers()
    handler.wfile.write(data)
    handler.wfile.flush()


class _FakeRunner(QObject):
    progressed = Signal(int, object, object)
    completed = Signal(int, object, object)
    failed = Signal(int, str)

    def __init__(self):
        super().__init__()
        self.request_id = 0

    def start(self, *args):
        self.request_id += 1
        return self.request_id

    def shutdown(self, wait=False):
        pass


class TranslationSpeedTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.image = QImage(200, 90, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#123456"))
        self.ocr = OcrResult((
            OcrLine("one", PixelRect(4, 8, 70, 20)),
            OcrLine("two", PixelRect(4, 41, 70, 20)),
        ))
        self.windows = []
        self.runners = []

    def tearDown(self):
        for widget in self.windows:
            if isValid(widget):
                widget.close()
                widget.deleteLater()
        for runner in self.runners:
            if isValid(runner):
                runner.shutdown(wait=True)
        self.app.processEvents()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def test_cached_ocr_only_sends_compact_text_and_vision_scales_jpeg(self):
        payloads = []

        def http(request, timeout):
            payloads.append(json.loads(request.data))
            return _json_content('["一","二"]')

        def unexpected_ocr(*args):
            self.fail("Cached OCR was ignored")

        settings = Settings(
            translate_provider="ai", ai_api_base_url="https://example.invalid",
            ai_model="gpt-6.2-sol", ai_api_key="abc",
        )
        result, _ = translate_screenshot(
            self.image, settings, cached_ocr=self.ocr,
            ocr_fn=unexpected_ocr, http_open=http,
        )
        self.assertEqual(payloads[-1]["messages"][1]["content"], '["one","two"]')
        self.assertEqual(payloads[-1]["reasoning_effort"], "low")
        self.assertEqual(result.blocks[1].rect, self.ocr.lines[1].rect)

        large = QImage(1440, 2160, QImage.Format.Format_RGB32)
        large.fill(QColor("#abcdef"))
        result, _ = translate_screenshot(
            large, replace(settings, ai_use_vision=True), cached_ocr=self.ocr, http_open=http,
        )
        image_part = payloads[-1]["messages"][0]["content"][1]["image_url"]
        prefix, body = image_part["url"].split(",", 1)
        self.assertEqual(prefix, "data:image/jpeg;base64")
        self.assertEqual(image_part["detail"], "low")
        raw = base64.b64decode(body)
        self.assertTrue(raw.startswith(b"\xff\xd8"))
        compressed = QImage.fromData(raw)
        self.assertEqual((compressed.width(), compressed.height()), (640, 960))
        self.assertEqual(result.blocks[1].rect, self.ocr.lines[1].rect)

    def test_socket_reuse_and_first_row_arrives_while_response_is_open(self):
        first = Event()
        ports = []
        saw_first_before_finish = []
        calls = []
        deltas = [
            _sse_payload("", reasoning_content="hidden"),
            _sse_payload('["'),
            _sse_payload('一",'),
            _sse_payload('"二"]') + b"data: [DONE]\r\n\r\n",
        ]

        def reply(handler, payload):
            ports.append(handler.client_address[1])
            calls.append(payload)
            if len(calls) > 1:
                _send(handler, _json_content('["重用"]'))
                return
            handler.send_response(200)
            handler.send_header("Content-Type", "text/event-stream")
            handler.send_header("Content-Length", str(sum(map(len, deltas))))
            handler.end_headers()
            for fragment in deltas[:-1]:
                midpoint = len(fragment) // 2
                handler.wfile.write(fragment[:midpoint])
                handler.wfile.flush()
                handler.wfile.write(fragment[midpoint:])
            handler.wfile.flush()
            saw_first_before_finish.append(first.wait(1))
            handler.wfile.write(deltas[-1])
            handler.wfile.flush()

        rows = []

        def on_row(index, text):
            rows.append((index, text))
            first.set()

        with _http_server(reply) as url:
            for lines in (["one", "two"], ["again"]):
                translator = AiLlmTranslator(base_url=url, api_key="", model="gpt-6-luna")
                result = translator.translate_lines(lines, on_row=on_row)
                self.assertEqual(result, ["一", "二"] if len(lines) == 2 else ["重用"])
        self.assertTrue(calls[0]["stream"])
        self.assertEqual(calls[0]["reasoning_effort"], "none")
        self.assertEqual(saw_first_before_finish, [True])
        self.assertEqual(rows, [(0, "一"), (1, "二")])
        self.assertEqual(ports[0], ports[1])

    def test_text_and_ocr_memory_reuse_only_matching_capture_and_configuration(self):
        requests = []

        def reply(handler, payload):
            requests.append(payload)
            sources = json.loads(payload["messages"][1]["content"])
            _send(handler, _json_content(json.dumps([f"translated {row}" for row in sources])))

        changed = self.image.copy()
        changed.setPixelColor(0, 0, QColor("#abcdef"))
        with _http_server(reply) as endpoint, patch("core.translator.recognize_text", return_value=self.ocr) as ocr:
            options = Settings(translate_provider="ai", ai_api_base_url=endpoint, ai_model="translation-memory-test",
                               ai_api_key="account-one", translate_source_lang="fr", translate_target_lang="zh-CHS")
            first, _ = translate_screenshot(self.image, options)
            repeated, _ = translate_screenshot(self.image.copy(), options)
            self.assertEqual(first.blocks, repeated.blocks)
            self.assertEqual(len(requests), 1)
            self.assertEqual(ocr.call_count, 1)

            translate_screenshot(changed, options)
            self.assertEqual(ocr.call_count, 2)
            self.assertEqual(len(requests), 1)
            translate_screenshot(self.image, replace(options, ai_api_key="account-two"))
            translate_screenshot(self.image, replace(options, ai_model="other-model"))
            translate_screenshot(self.image, replace(options, translate_target_lang="en"))
            self.assertEqual(len(requests), 4)
            translate_screenshot(self.image, replace(options, translate_source_lang="de"))
            self.assertEqual(ocr.call_count, 3)
            self.assertEqual(len(requests), 5)

    def test_long_json_translation_renders_opening_batch_before_requesting_the_rest(self):
        lines = tuple(OcrLine(f"paragraph {row}", PixelRect(5, 5 + row * 65, 180, 20))
                      for row in range(18))
        tall = QImage(200, 1200, QImage.Format.Format_RGB32)
        tall.fill(Qt.GlobalColor.white)
        batches = []
        previews = []

        def respond(request, _timeout):
            text = json.loads(json.loads(request.data)["messages"][1]["content"])
            if batches:
                self.assertEqual(previews[-1], tuple(line.rect for line in lines[:4]))
            batches.append(text)
            return _json_content(json.dumps([f"translated {row}" for row in text]))

        def track_preview(outcome, _ocr):
            previews.append(tuple(block.rect for block in outcome.blocks))

        outcome, _ = translate_screenshot(
            tall, Settings(), cached_ocr=OcrResult(lines), http_open=respond, on_progress=track_preview,
        )
        self.assertEqual([len(batch) for batch in batches], [4, 14])
        self.assertEqual(tuple(block.rect for block in outcome.blocks), tuple(line.rect for line in lines))
        self.assertEqual(previews[-1], tuple(line.rect for line in lines))

    def test_translation_memory_evicts_least_recent_and_rejects_oversized_values(self):
        memory = TranslationMemory(max_entries=2, byte_budget=10)
        memory.store(b"a", "a", 4)
        memory.store(b"b", "b", 4)
        self.assertEqual(memory.get(b"a"), "a")
        memory.store(b"c", "c", 5)
        self.assertIsNone(memory.get(b"b"))
        memory.store(b"c", "oversized", 11)
        self.assertEqual(memory.get(b"c"), "c")

    def test_optional_parameter_fallback_does_not_replay_other_failures(self):
        payloads = []

        def http(req, timeout):
            payload = json.loads(req.data)
            payloads.append(payload)
            if "enable_thinking" in payload:
                param = "enable_thinking"
            elif payload.get("stream"):
                param = "stream"
            else:
                return _json_content('["好"]')
            raw = json.dumps({"error": {"param": param, "message": "Unsupported"}}).encode()
            raise urllib.error.HTTPError(req.full_url, 400, "", {}, BytesIO(raw))

        translator = AiLlmTranslator(
            base_url="https://example.invalid", api_key="abc", model="Qwen/Qwen3", http_open=http,
        )
        self.assertEqual(translator.translate_lines(["okay"]), ["好"])
        self.assertIs(payloads[0]["enable_thinking"], False)
        self.assertTrue(payloads[1]["stream"])
        self.assertNotIn("stream", payloads[2])

        payloads.clear()

        def rejected(req, timeout):
            payloads.append(req)
            raise urllib.error.HTTPError(
                req.full_url, 401, "", {}, BytesIO(b'{"error":{"param":"stream"}}'),
            )

        translator.http_open = rejected
        with self.assertRaisesRegex(RuntimeError, "HTTP 401"):
            translator.translate_lines(["okay"])
        self.assertEqual(len(payloads), 1)

    def test_incomplete_stream_keeps_partial_update_but_does_not_retry(self):
        calls = []
        rows = []

        def broken(request, timeout):
            calls.append(request)
            return _sse_payload('["一",')

        translator = AiLlmTranslator(
            base_url="http://127.0.0.1", api_key="", model="deepseek-v4-pro", http_open=broken,
        )
        with self.assertRaisesRegex(RuntimeError, "意外结束"):
            translator.translate_lines(["one", "two"], on_row=lambda *row: rows.append(row))
        self.assertEqual(rows, [(0, "一")])
        self.assertEqual(len(calls), 1)
        self.assertEqual(json.loads(calls[0].data)["thinking"], {"type": "disabled"})

    def test_partial_pin_preview_does_not_persist_and_stale_updates_are_ignored(self):
        pin = PinWindow(self.image.copy())
        self.windows.append(pin)
        translation = PinTranslation(pin, Settings(), runner_factory=_FakeRunner)
        pin.translation = translation
        translation.start()
        snapshots = []
        pin.snapshot_changed.connect(lambda: snapshots.append(pin.display_image))
        block = TranslatedBlock("one", "一", self.ocr.lines[0].rect)
        partial = TranslationOutcome("ai", "AI", "en", "zh-CHS", (block,), 0)

        translation._runner.progressed.emit(0, partial, self.ocr)
        self.assertFalse(translation._preview_timer.isActive())
        translation._runner.progressed.emit(1, partial, self.ocr)
        translation._render_progress()
        self.assertEqual(snapshots, [])
        self.assertIsNone(translation.outcome)
        self.assertNotEqual(pin.display_image, self.image)
        self.assertEqual(pin.display_image.pixelColor(5, 42), self.image.pixelColor(5, 42))
        translation._runner.completed.emit(1, partial, self.ocr)
        self.assertEqual(len(snapshots), 1)
        self.assertFalse(translation.is_translating)
        self.assertFalse(translation._preview_timer.isActive())
        self.assertEqual(pin.image, self.image)

    def test_window_progress_does_not_enable_copy_until_completion(self):
        with patch("ui.translate_window.AsyncTranslateRunner", _FakeRunner):
            window = TranslateWindow(self.image, Settings(), auto_start=False)
            self.windows.append(window)
            window.start_translation()
        block = TranslatedBlock("one", "一")
        partial = TranslationOutcome("ai", "AI", "en", "zh-CHS", (block,), 0)
        window._runner.progressed.emit(1, partial, self.ocr)
        window.render_result()
        self.assertIn("一", window.bilingual.toPlainText())
        self.assertFalse(window.copy_button.isEnabled())
        self.assertIsNone(window.outcome)
        window._runner.completed.emit(1, partial, self.ocr)
        self.assertTrue(window.copy_button.isEnabled())

    def test_worker_delivers_progress_before_completion_with_request_id(self):
        runner = AsyncTranslateRunner()
        self.runners.append(runner)
        delivered = []
        runner.progressed.connect(lambda request, outcome, _: delivered.append(("row", request, outcome)))
        runner.completed.connect(lambda request, outcome, _: delivered.append(("end", request, outcome)))

        def reply(handler, payload):
            data = _sse_payload('["一",') + _sse_payload('"二"]') + b"data: [DONE]\r\n\r\n"
            _send(handler, data, content_type="text/event-stream")

        with _http_server(reply) as url:
            settings = Settings(translate_provider="ai", ai_api_base_url=url, ai_model="test")
            request_id = runner.start(self.image, settings, self.ocr)
            deadline = time.monotonic() + 2
            while len(delivered) < 3 and time.monotonic() < deadline:
                self.app.processEvents()
                time.sleep(0.005)
        self.assertEqual([(kind, key) for kind, key, _ in delivered], [
            ("row", request_id), ("row", request_id), ("end", request_id),
        ])
        self.assertEqual([result.translated_text for _, _, result in delivered], ["一", "一\n二", "一\n二"])
