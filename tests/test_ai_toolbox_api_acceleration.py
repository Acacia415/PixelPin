"""Loopback request replay and offscreen recognition lifecycle checks."""
from __future__ import annotations

import base64
from contextlib import contextmanager
from dataclasses import replace
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from threading import Event, Thread
import time
import unittest

from PySide6.QtCore import QEvent
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication
from shiboken6 import isValid

from core.ai_toolbox import (
    AsyncAiRecognitionRunner, recognize_document, recognize_formula, recognize_table,
)
from core.geometry import PixelRect
from core.ocr import OcrLine, OcrResult
from core.translator import AiLlmTranslator
from ui.ai_recognition_window import TableRecognitionWindow
from utils.settings import Settings


def _completion(text):
    return json.dumps({"choices": [{"message": {"content": text}}]}).encode()


def _event(content, **extras):
    payload = {"choices": [{"delta": {"content": content, **extras}}]}
    return b"data: " + json.dumps(payload, ensure_ascii=False).encode() + b"\n\n"


def _reply(handler, body, *, status=200):
    handler.send_response(status)
    handler.send_header("Content-Type", "application/json")
    handler.send_header("Content-Length", str(len(body)))
    handler.end_headers()
    handler.wfile.write(body)
    handler.wfile.flush()


@contextmanager
def _loopback(receive):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, *_):
            pass

        def do_POST(self):
            raw = self.rfile.read(int(self.headers["Content-Length"]))
            try:
                receive(self, json.loads(raw))
            except (BrokenPipeError, ConnectionResetError):
                pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = Thread(target=server.serve_forever, kwargs={"poll_interval": 0.02})
        thread.start()
        try:
            yield f"http://127.0.0.1:{server.server_port}/v1"
        finally:
            server.shutdown()
            thread.join(2)


class AiToolboxAccelerationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.image = QImage(800, 1600, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#2468aa"))
        self.widgets = []
        self.runners = []

    def tearDown(self):
        for widget in self.widgets:
            if isValid(widget):
                widget.close()
                widget.deleteLater()
        for runner in self.runners:
            if isValid(runner):
                runner.shutdown(wait=True)
        self.app.processEvents()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)

    def settings(self, url):
        return Settings(
            translate_provider="ai", ai_use_vision=True, ai_api_base_url=url,
            ai_model="gpt-6.2-sol",
        )

    def wait_for(self, condition):
        limit = time.monotonic() + 3
        while not condition() and time.monotonic() < limit:
            self.app.processEvents()
            time.sleep(0.005)
        self.assertTrue(condition())

    def test_three_modes_reuse_the_translation_socket_and_send_small_jpeg(self):
        requests = []
        answers = ('["翻译"]', '[["项目","值"],["A","2"]]', '# 标题\n\n正文', r'\frac{1}{2}')

        def receive(handler, payload):
            requests.append((handler.client_address[1], payload))
            _reply(handler, _completion(answers[len(requests) - 1]))

        with _loopback(receive) as endpoint:
            ai = AiLlmTranslator(base_url=endpoint, api_key="", model="gpt-6.2-sol")
            self.assertEqual(ai.translate_lines(["source"]), ["翻译"])
            settings = self.settings(endpoint)
            self.assertEqual(recognize_table(self.image, settings).rows[1], ("A", "2"))
            self.assertIn("正文", recognize_document(self.image, settings).markdown)
            self.assertEqual(recognize_formula(self.image, settings).latex, r"\frac{1}{2}")
        self.assertEqual(len({port for port, _ in requests}), 1)
        for _, payload in requests[1:]:
            self.assertTrue(payload["stream"])
            self.assertEqual(payload["reasoning_effort"], "low")
            part = payload["messages"][1]["content"][1]["image_url"]
            self.assertEqual(part["detail"], "low")
            header, b64 = part["url"].split(",", 1)
            self.assertEqual(header, "data:image/jpeg;base64")
            raw = base64.b64decode(b64)
            self.assertTrue(raw.startswith(b"\xff\xd8"))
            image = QImage.fromData(raw)
            self.assertEqual(image.size().toTuple(), (640, 1280))

    def test_proxy_and_parameter_fallback_use_the_same_connection(self):
        requests = []

        def receive(handler, payload):
            requests.append((handler.client_address[1], handler.path, payload))
            if "thinking" in payload:
                data = {"error": {"param": "thinking", "message": "unknown parameter"}}
            elif payload.get("stream"):
                data = {"error": {"param": "stream", "message": "streaming not supported"}}
            else:
                _reply(handler, _completion("x+1"))
                return
            _reply(handler, json.dumps(data).encode(), status=400)

        with _loopback(receive) as proxy:
            port = int(proxy.rsplit(":", 1)[1].split("/")[0])
            settings = replace(
                self.settings("http://user-endpoint.invalid/v1"),
                ai_model="deepseek-v4-pro", ai_api_key="fixture-only",
                network_proxy=json.dumps({"type": 3, "host": "127.0.0.1", "port": port}),
            )
            self.assertEqual(recognize_formula(self.image, settings).latex, "x+1")
        self.assertEqual(len(requests), 3)
        self.assertEqual(len({port for port, _, _ in requests}), 1)
        self.assertTrue(all(path.startswith("http://user-endpoint.invalid/") for _, path, _ in requests))
        self.assertEqual(requests[0][2]["thinking"], {"type": "disabled"})
        self.assertNotIn("stream", requests[-1][2])

    def test_table_preview_cancels_and_retry_ignores_stale_stream_output(self):
        release = Event()
        first_sent = Event()
        calls = []
        initial_row = _event("", reasoning_content="private thinking fixture") + _event('[["项目","值"],')
        rest = _event('["A","20"]]') + b"data: [DONE]\n\n"

        def receive(handler, _payload):
            calls.append(handler.path)
            if len(calls) > 1:
                _reply(handler, _completion('[["新","结果"],["B","30"]]'))
                return
            handler.send_response(200)
            handler.send_header("Content-Type", "text/event-stream")
            handler.send_header("Content-Length", str(len(initial_row) + len(rest)))
            handler.end_headers()
            handler.wfile.write(initial_row)
            handler.wfile.flush()
            first_sent.set()
            release.wait(2)
            handler.wfile.write(rest)
            handler.wfile.flush()

        with _loopback(receive) as endpoint:
            window = TableRecognitionWindow(self.image, self.settings(endpoint))
            self.widgets.append(window)
            try:
                window.start_recognition()
                runner = window._runner
                self.runners.append(runner)
                self.wait_for(lambda: "项目" in window.stream_preview.toPlainText())
                self.assertTrue(first_sent.is_set())
                self.assertNotIn("thinking", window.stream_preview.toPlainText())
                self.assertFalse(window.save_xlsx_button.isEnabled())
                old_id = window._request_id
                window.cancel_recognition()
                self.assertEqual(window.status_label.text(), "已取消")
                self.assertFalse(window.stream_preview.toPlainText())
                release.set()
                window.start_recognition()
                window._on_runner_progressed(old_id, "table", "过期结果", 4, 1)
                self.assertNotIn("过期结果", window.stream_preview.toPlainText())
                self.wait_for(lambda: window.stack.currentWidget() is window.editor_container)
                self.assertEqual(window.current_rows(), [["新", "结果"], ["B", "30"]])
                self.assertTrue(window.save_xlsx_button.isEnabled())
            finally:
                release.set()
                window.close()
        self.assertEqual(len(calls), 2)

    def test_failed_vision_keeps_local_ocr_available(self):
        def offline(_handler, _payload):
            _reply(_handler, b'{"error":{"message":"temporarily unavailable"}}', status=503)

        fixture = OcrResult((OcrLine("可用的本地文字", PixelRect(4, 4, 100, 16)),))
        with _loopback(offline) as endpoint:
            result = recognize_document(self.image, self.settings(endpoint), ocr_fn=lambda *_: fixture)
        self.assertIn("可用的本地文字", result.markdown)
        self.assertNotIn("AI 视觉", result.engine_label)

    def test_document_and_formula_stream_content_uses_the_final_output_parsers(self):
        responses = [("# 标题\n", "\n正文"), (r"\sqrt{", "2}")]

        def receive(handler, _payload):
            first, second = responses.pop(0)
            data = (
                _event("", reasoning_content="internal")
                + _event(first) + _event(second) + b"data: [DONE]\n\n"
            )
            handler.send_response(200)
            handler.send_header("Content-Type", "text/event-stream")
            handler.send_header("Content-Length", str(len(data)))
            handler.end_headers()
            handler.wfile.write(data)
            handler.wfile.flush()

        with _loopback(receive) as endpoint:
            settings = self.settings(endpoint)
            document_chunks = []
            document = recognize_document(self.image, settings, on_delta=document_chunks.append)
            formula_chunks = []
            formula = recognize_formula(self.image, settings, on_delta=formula_chunks.append)
        self.assertEqual(document_chunks, ["# 标题\n", "\n正文"])
        self.assertEqual(document.markdown, "# 标题\n\n正文")
        self.assertEqual(formula_chunks, [r"\sqrt{", "2}"])
        self.assertEqual(formula.latex, r"\sqrt{2}")
        self.assertIn("<msqrt>", formula.mathml)

    def test_close_during_an_open_stream_does_not_wait_on_the_window_thread(self):
        release = Event()
        first = _event('[["阶段一"],')
        tail = _event('["阶段二"]]') + b"data: [DONE]\n\n"

        def receive(handler, _payload):
            handler.send_response(200)
            handler.send_header("Content-Type", "text/event-stream")
            handler.send_header("Content-Length", str(len(first) + len(tail)))
            handler.end_headers()
            handler.wfile.write(first)
            handler.wfile.flush()
            release.wait(2)
            handler.wfile.write(tail)
            handler.wfile.flush()

        with _loopback(receive) as endpoint:
            window = TableRecognitionWindow(self.image, self.settings(endpoint))
            self.widgets.append(window)
            window.start_recognition()
            runner = window._runner
            self.runners.append(runner)
            try:
                self.wait_for(lambda: bool(window.stream_preview.toPlainText()))
                started = time.monotonic()
                window.close()
                self.assertLess(time.monotonic() - started, 0.5)
                window.deleteLater()
                self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
                self.assertFalse(isValid(window))
            finally:
                release.set()
            self.wait_for(lambda: not isValid(runner))
