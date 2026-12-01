"""Regression tests for wrapped OCR text in an in-place translation."""
from __future__ import annotations

import json
import unittest
from unittest.mock import patch

from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication

from core.geometry import PixelRect
from core.ocr import OcrLine, OcrResult
from core.ocr_text import located_ocr_paragraphs
from core.translator import AiLlmTranslator, translate_screenshot
from ui.translation_rendering import render_inplace_translation
from utils.settings import Settings


class TranslationParagraphTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        # Seven visual rows from the sample's layout, with two in one paragraph.
        self.ocr = OcrResult((
            OcrLine("First heading", PixelRect(25, 19, 277, 25)),
            OcrLine("First paragraph.", PixelRect(25, 53, 710, 22)),
            OcrLine("Second heading", PixelRect(24, 107, 190, 28)),
            OcrLine("Copy the link into a message or email. Claiming is free with", PixelRect(24, 142, 842, 25)),
            OcrLine("an ether.fi account, or they can claim to their own wallet.", PixelRect(24, 173, 472, 22)),
            OcrLine("Third heading", PixelRect(24, 227, 340, 26)),
            OcrLine("Last paragraph.", PixelRect(24, 262, 615, 24)),
        ))
        self.image = QImage(889, 302, QImage.Format.Format_ARGB32)
        self.source_color = QColor("#faf9f6")
        self.image.fill(self.source_color)
        self.translations = ["标题一", "第一段", "标题二", "可将链接发到聊天或邮件中。\n对方可免费领取。", "标题三", "最后一段"]
        self.wrap_rect = PixelRect(24, 142, 842, 53)
        self.wrap_text = self.ocr.lines[3].text + " " + self.ocr.lines[4].text

    def test_text_request_translates_six_paragraphs_and_covers_both_rows_at_high_dpi(self):
        requests = []

        def reply(request, _timeout):
            payload = json.loads(request.data)
            requests.append(json.loads(payload["messages"][1]["content"]))
            return json.dumps({"choices": [{"message": {"content": json.dumps(self.translations)}}]}).encode()

        self.image.setDevicePixelRatio(1.5)
        outcome, cached = translate_screenshot(
            self.image, Settings(), cached_ocr=self.ocr, http_open=reply,
        )
        self.assertIs(cached, self.ocr)
        self.assertEqual(len(requests), 1)
        self.assertEqual(len(requests[0]), 6)
        self.assertEqual(requests[0][3], self.wrap_text)
        self.assertEqual(outcome.blocks[3].rect, self.wrap_rect)
        self.assertEqual(outcome.blocks[3].source, self.wrap_text)
        self.assertEqual(outcome.blocks[3].translation, self.translations[3])
        self.assertEqual(outcome.blocks[4].rect, self.ocr.lines[5].rect)

        rendered = render_inplace_translation(self.image, outcome)
        self.assertEqual(rendered.size(), self.image.size())
        self.assertEqual(rendered.devicePixelRatio(), 1.5)
        for x, y in ((800, 150), (400, 190)):
            self.assertNotEqual(rendered.pixelColor(x, y), self.source_color)
            self.assertEqual(self.image.pixelColor(x, y), self.source_color)
        for x, y in ((800, 141), (800, 195), (867, 150)):
            self.assertEqual(rendered.pixelColor(x, y), self.source_color)

    def test_vision_streaming_preview_and_final_use_the_same_paragraph_rect(self):
        progress = []
        payloads = []

        def complete(_client, messages, *, on_delta, cancelled):
            payloads.append(messages[0]["content"])
            first = json.dumps(self.translations[:4], ensure_ascii=False)
            last = json.dumps(self.translations[4:], ensure_ascii=False)
            on_delta(first[:-1] + ",")
            self.assertEqual(len(progress[-1].blocks), 4)
            on_delta(last[1:])
            return first[:-1] + "," + last[1:]

        with patch.object(AiLlmTranslator, "_chat_completion", complete):
            outcome, _ = translate_screenshot(
                self.image, Settings(ai_use_vision=True), cached_ocr=self.ocr,
                on_progress=lambda part, _ocr: progress.append(part),
            )

        self.assertEqual(len(payloads), 1)
        prompt = payloads[0][0]["text"]
        self.assertEqual(json.loads(prompt.split("\n", 1)[1])[3], self.wrap_text)
        self.assertEqual(len(progress), 6)
        self.assertEqual(progress[3].blocks[-1], outcome.blocks[3])
        self.assertEqual(progress[-1].blocks, outcome.blocks)

    def test_independent_labels_on_the_same_row_keep_separate_regions(self):
        left = PixelRect(10, 10, 60, 16)
        right = PixelRect(400, 10, 60, 16)
        ocr = OcrResult((OcrLine("Left", left), OcrLine("Right", right)))
        paragraphs = located_ocr_paragraphs(ocr)
        self.assertEqual([(item.text, item.rect) for item in paragraphs], [
            ("Left", left),
            ("Right", right),
        ])
