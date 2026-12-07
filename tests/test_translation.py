"""Synthetic OCR, mock HTTP and offscreen UI; no external requests or desktop input."""
import base64
from email import policy
from email.parser import BytesParser
import hashlib
import json
import os
from pathlib import Path
import tempfile
import threading
import time
import unittest
from unittest.mock import patch
from urllib.parse import parse_qs, urlsplit

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PySide6.QtCore import QEvent, QObject, Signal, Qt
from PySide6.QtGui import QColor, QImage, QKeyEvent
from PySide6.QtWidgets import QApplication, QDialog, QLineEdit, QMessageBox

from core.annotations import AnnotationStack, MosaicAnnotation, render_annotations_on_image
from core.geometry import PixelRect
from core.ocr import OcrLine, OcrResult, encode_qimage_png_bytes
from core.translator import (AsyncTranslateRunner, TranslatedBlock, TranslationOutcome,
    build_baidu_picture_query, build_youdao_v3_payload, redact_translation_error,
    translate_screenshot, verify_translation_service, _TranslateJobWorker)
from ui.settings_panel import SettingsDialog
from ui.translate_window import TranslateWindow
from ui.translation_rendering import render_translation_image, render_inplace_translation
from ui.inplace_translation import PinTranslation
from ui.pin import PinWindow
from ui.theme import apply_theme
from utils.settings import Settings


def sample_outcome(boxes=True):
    return TranslationOutcome("local", "本地模型", "en", "zh-CHS",
        (TranslatedBlock("Hello <world>", "你好，世界", PixelRect(8, 8, 100, 30) if boxes else None),), 10)


class FakeRunner(QObject):
    completed = Signal(int, object, object)
    ocr_ready = Signal(int, object)
    failed = Signal(int, str)
    verified = Signal(int, str, float)

    def __init__(self, *args):
        super().__init__()
        self.calls, self.sequence, self.closed = [], 0, False

    def start(self, image, settings, cached=None):
        self.sequence += 1
        self.calls.append((image.copy(), settings, cached))
        return self.sequence

    def verify(self, settings):
        self.sequence += 1
        self.calls.append(settings)
        return self.sequence

    def shutdown(self, wait=False):
        self.closed = True


class TranslationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        self.image = QImage(160, 100, QImage.Format.Format_RGB32)
        self.image.fill(QColor("#123456"))
        self.widgets = []

    def tearDown(self):
        for widget in self.widgets:
            widget.close()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def test_youdao_signing_and_missing_credentials_never_use_web_endpoint(self):
        query = "abcdefghijklmnopqrstuvwxyz"
        payload = build_youdao_v3_payload(query, "en", "zh-CHS", "test-app", "test-secret", salt="salt", curtime="123")
        expected = hashlib.sha256(b"test-appabcdefghij26qrstuvwxyzsalt123test-secret").hexdigest()
        self.assertEqual(payload["sign"], expected)
        calls = []
        with self.assertRaises(ValueError):
            translate_screenshot(self.image, Settings(translate_provider="youdao"),
                                 http_open=lambda *args: calls.append(args))
        self.assertEqual(calls, [])

    def test_youdao_posts_one_picture_and_reuses_service_ocr_for_pin(self):
        settings = Settings(translate_provider="youdao", youdao_app_key="app", youdao_app_secret="secret")
        results = []

        def fake_http(request, _timeout):
            self.assertEqual(request.full_url, "https://openapi.youdao.com/ocrtransapi/v2")
            form = {name: values[0] for name, values in parse_qs(request.data.decode()).items()}
            self.assertEqual((form["type"], form["render"]), ("1", "1"))
            jpeg = base64.b64decode(form["q"])
            self.assertTrue(jpeg.startswith(b"\xff\xd8"))
            self.assertEqual(QImage.fromData(jpeg).size(), self.image.size())
            signed = build_youdao_v3_payload(form["q"], "auto", "zh-CHS", "app", "secret",
                                             salt=form["salt"], curtime=form["curtime"])
            self.assertEqual(form["sign"], signed["sign"])
            return json.dumps({
                "errorCode": "0", "lanFrom": "en", "resRegions": [
                    {"context": "A menu", "tranContent": "菜单", "boundingBox": "5,8,70,20"},
                ],
            }).encode()

        outcome, ocr = translate_screenshot(
            self.image, settings, http_open=fake_http,
            ocr_fn=lambda *_: self.fail("cloud picture must not perform local OCR"),
            on_ocr_ready=results.append,
        )
        self.assertEqual(results, [ocr])
        self.assertEqual(ocr.lines[0].text, "A menu")
        self.assertEqual(ocr.lines[0].rect, PixelRect(5, 8, 70, 20))
        self.assertEqual(outcome.blocks[0].rect, ocr.lines[0].rect)
        self.assertNotEqual(render_inplace_translation(self.image, outcome), self.image)

    def test_baidu_md5_signing_language_mapping_errors_and_secret_stripping(self):
        from core.settings_transfer import export_settings

        payload = build_baidu_picture_query(b"picture", "en", "ja", "20260001", "my-bd-sec", salt="778899")
        digest = hashlib.md5(b"picture").hexdigest()
        expected_md5 = hashlib.md5(f"20260001{digest}778899APICUIDmacmy-bd-sec".encode()).hexdigest()
        self.assertEqual(payload["sign"], expected_md5)
        self.assertEqual((payload["from"], payload["to"]), ("en", "jp"))

        # Missing credentials rejected before network
        with self.assertRaises(ValueError):
            translate_screenshot(self.image, Settings(translate_provider="baidu"),
                                 http_open=lambda *_a: self.fail("must not call HTTP"))

        rendered = QImage(self.image.size(), QImage.Format.Format_RGB32)
        rendered.fill(QColor("#abcdef"))
        render_base64 = base64.b64encode(encode_qimage_png_bytes(rendered)).decode()
        queries = []

        def fake_baidu_http(req, timeout):
            url = urlsplit(req.full_url)
            self.assertEqual(url.path, "/api/trans/sdk/picture")
            query = {name: values[0] for name, values in parse_qs(url.query).items()}
            queries.append(query)
            self.assertEqual((query["appid"], query["paste"], query["version"]), ("bd-id-123", "1", "3"))
            envelope = b"Content-Type: " + req.get_header("Content-type").encode() + b"\r\n\r\n"
            message = BytesParser(policy=policy.default).parsebytes(envelope + req.data)
            jpeg = next(message.iter_parts()).get_payload(decode=True)
            self.assertTrue(jpeg.startswith(b"\xff\xd8"))
            self.assertEqual(query["sign"], build_baidu_picture_query(
                jpeg, query["from"], query["to"], "bd-id-123", "bd-secret-xyz", salt=query["salt"],
            )["sign"])
            if QImage.fromData(jpeg).width() == 240:
                return json.dumps({"data": {"from": "en", "content": [
                    {"src": "Hello, PixelPin!", "dst": "你好，PixelPin！", "rect": "5,5,180,30"},
                ]}}).encode()
            return json.dumps({
                "error_code": "0",
                "data": {"from": "en", "pasteImg": render_base64, "content": [
                    {"src": "First line", "dst": "第一行", "rect": "4,4,60,18"},
                    {"src": "Second line", "dst": "第二行", "rect": "4,90,70,18"},
                ]},
            }).encode()

        bd_settings = Settings(
            translate_provider="baidu",
            baidu_app_id="bd-id-123",
            baidu_app_secret="bd-secret-xyz",
            translate_target_lang="zh-CHS",
        )
        outcome, ocr = translate_screenshot(self.image, bd_settings, http_open=fake_baidu_http,
                                            ocr_fn=lambda *_: self.fail("cloud picture must skip local OCR"))
        self.assertEqual(outcome.provider, "baidu")
        self.assertEqual([b.translation for b in outcome.blocks], ["第一行", "第二行"])
        self.assertEqual(ocr.lines[1].rect, PixelRect(4, 90, 70, 10))
        self.assertEqual(render_inplace_translation(self.image, outcome).pixelColor(0, 0), QColor("#abcdef"))
        sample, _ = verify_translation_service(bd_settings, http_open=fake_baidu_http)
        self.assertEqual(sample, "你好，PixelPin！")
        self.assertEqual(len(queries), 2)

        # Error 58000 surfaces clear IP-whitelist guidance and redacts secrets
        err_http = lambda *_a: json.dumps({"error_code": "58000", "error_msg": "INVALID_CLIENT_IP bd-secret-xyz"}).encode("utf-8")
        with self.assertRaisesRegex(RuntimeError, "IP 白名单"):
            translate_screenshot(self.image, bd_settings, http_open=err_http)
        redacted = redact_translation_error("err bd-id-123 bd-secret-xyz", bd_settings)
        self.assertNotIn("bd-id-123", redacted)
        self.assertNotIn("bd-secret-xyz", redacted)

        # SettingsDialog switches Youdao / Baidu / AI (gpt-4.1-nano) cleanly & profile export strips Baidu keys
        root = Path(__file__).resolve().parents[1] / "work"
        with tempfile.TemporaryDirectory(dir=root, prefix="baidu-ui-") as tmp:
            with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": tmp}):
                dlg = SettingsDialog(bd_settings)
                self.widgets.append(dlg)
                dlg.show()
                self.assertEqual(dlg.provider.currentData(), "baidu")
                self.assertFalse(dlg.baidu_section.isHidden())
                self.assertTrue(dlg.youdao_section.isHidden())
                self.assertFalse(dlg.vision.isEnabled())

                dlg.provider.setCurrentIndex(dlg.provider.findData("ai"))
                dlg.ai_preset.setCurrentIndex(dlg.ai_preset.findData("openai_nano"))
                self.assertEqual(dlg.ai_model.text(), "gpt-4.1-nano")
                self.assertTrue(dlg.vision.isEnabled())

                exported_file = Path(tmp) / "exported.json"
                export_settings(bd_settings, exported_file)
                exported_raw = exported_file.read_text(encoding="utf-8")
                self.assertNotIn("bd-id-123", exported_raw)
                self.assertNotIn("bd-secret-xyz", exported_raw)

    def test_local_ocr_alignment_fallback_and_memory_png(self):
        ocr = OcrResult((OcrLine("你好", PixelRect(8, 8, 50, 20)),))
        requests = []
        recognition = []
        def http(request, timeout):
            self.assertEqual(recognition, [ocr])
            requests.append(request)
            return json.dumps({"choices": [{"message": {"content": '{"translations":["Hello"]}'}}]}).encode()
        outcome, cached = translate_screenshot(
            self.image, Settings(), ocr_fn=lambda *args: ocr, http_open=http,
            on_ocr_ready=recognition.append,
        )
        self.assertIs(cached, ocr)
        self.assertEqual(outcome.target_lang, "en")
        self.assertEqual(outcome.blocks[0].rect, ocr.lines[0].rect)
        self.assertEqual(outcome.translated_text, "Hello")
        self.assertTrue(requests[0].full_url.startswith("http://127.0.0.1:11434/"))
        self.assertIsNone(requests[0].get_header("Authorization"))
        self.assertTrue(encode_qimage_png_bytes(self.image).startswith(b"\x89PNG"))

    def test_vision_uses_memory_image_when_ocr_unavailable(self):
        payloads = []
        def http(request, timeout):
            payloads.append(json.loads(request.data))
            return json.dumps({"choices": [{"message": {"content": '{"blocks":[{"source":"Hi","translation":"你好"}]}'}}]}).encode()
        outcome, _ = translate_screenshot(self.image, Settings(ai_use_vision=True),
            ocr_fn=lambda *args: OcrResult(()), http_open=http)
        self.assertFalse(outcome.has_boxes)
        parts = payloads[0]["messages"][0]["content"]
        self.assertTrue(parts[1]["image_url"]["url"].startswith("data:image/png;base64,"))
        self.assertEqual(outcome.translated_text, "你好")

    def test_missing_translation_lines_raise_instead_of_silently_losing_text(self):
        ocr = OcrResult((OcrLine("one", PixelRect(0, 0, 40, 10)), OcrLine("two", PixelRect(0, 20, 40, 10))))
        def http(*args):
            return json.dumps({"choices": [{"message": {"content": '{"translations":["一"]}'}}]}).encode()
        with self.assertRaisesRegex(RuntimeError, "行数"):
            translate_screenshot(self.image, Settings(), ocr_fn=lambda *args: ocr, http_open=http)

    def test_worker_redacts_errors_before_signals_and_logs(self):
        worker = _TranslateJobWorker()
        messages = []
        worker.failed.connect(lambda request_id, message: messages.append(message))
        settings = Settings(ai_api_key="test-only-secret")
        with patch("core.translator.translate_screenshot", side_effect=RuntimeError("failure test-only-secret")):
            with self.assertLogs("core.translator", level="WARNING") as logs:
                worker.run_job(1, self.image, settings, None)
        self.assertNotIn("test-only-secret", messages[0])
        self.assertNotIn("test-only-secret", " ".join(logs.output))

    def test_overlay_rendering_preserves_source_and_outside_pixels(self):
        outcome = sample_outcome()
        result = render_translation_image(self.image, outcome, "overlay")
        self.assertEqual(self.image.pixelColor(10, 10), QColor("#123456"))
        self.assertNotEqual(result.pixelColor(9, 9), self.image.pixelColor(9, 9))
        self.assertEqual(result.pixelColor(150, 90), self.image.pixelColor(150, 90))
        self.assertEqual(result.size(), self.image.size())
        self.assertFalse(render_translation_image(self.image, sample_outcome(False), "overlay").isNull())

    def translation_pin(self):
        pin = PinWindow(self.image.copy())
        self.widgets.append(pin)
        pin.translation = PinTranslation(pin, Settings(), runner_factory=FakeRunner)
        pin.translation.start()
        return pin

    def test_inplace_result_keeps_geometry_exports_displayed_pixels_and_restores_history(self):
        pin = self.translation_pin()
        pin.show()
        original_geometry = pin.geometry()
        pin.translation._runner.completed.emit(1, sample_outcome(), OcrResult(()))
        self.assertEqual(pin.geometry(), original_geometry)
        self.assertEqual(pin.image, self.image)
        self.assertEqual(pin.display_image.size(), self.image.size())
        self.assertNotEqual(pin.display_image, pin.image)
        event = QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_C, Qt.KeyboardModifier.ControlModifier)
        self.app.sendEvent(pin, event)
        self.assertEqual(self.app.clipboard().image(), pin.display_image)
        saved = []
        pin.save_requested.connect(saved.append)
        event = QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_S, Qt.KeyboardModifier.ControlModifier)
        self.app.sendEvent(pin, event)
        self.assertEqual(saved, [pin.display_image])
        restored = PinWindow.from_snapshot(pin.snapshot())
        self.widgets.append(restored)
        self.assertEqual(restored.display_image, pin.display_image)
        self.assertEqual(restored.image, self.image)

    def test_inplace_busy_duplicate_stale_failure_and_retry_keep_same_pin(self):
        pin = self.translation_pin()
        job = pin.translation
        failed = []
        job.failed.connect(failed.append)
        job.start()
        self.assertEqual(len(job._runner.calls), 1)
        job._runner.completed.emit(0, sample_outcome(), OcrResult(()))
        self.assertTrue(job.is_translating)
        self.assertEqual(pin.display_image, pin.image)
        job._runner.failed.emit(1, "服务暂不可用")
        self.assertEqual(pin.display_image, pin.image)
        self.assertEqual(failed, ["服务暂不可用"])
        self.assertFalse(job.is_translating)
        job.start()
        job._runner.completed.emit(1, sample_outcome(), OcrResult(()))
        self.assertEqual(pin.display_image, pin.image)
        job._runner.completed.emit(2, sample_outcome(), OcrResult(()))
        self.assertNotEqual(pin.display_image, pin.image)

    def test_inplace_missing_partial_or_invalid_boxes_never_switch_to_another_layout(self):
        from dataclasses import replace
        invalid = (
            sample_outcome(False),
            replace(sample_outcome(), blocks=sample_outcome().blocks + sample_outcome(False).blocks),
            replace(sample_outcome(), blocks=(TranslatedBlock("Hi", "你好", PixelRect(1000, 1000, 20, 20)),)),
        )
        pin = self.translation_pin()
        for outcome in invalid:
            with self.assertRaises(ValueError):
                render_inplace_translation(self.image, outcome)
        pin.translation._runner.completed.emit(1, invalid[0], OcrResult(()))
        self.assertEqual(pin.display_image, pin.image)
        self.assertIn("缺少文字位置", pin.translation_status)

    def test_closing_pin_during_translation_shuts_worker_and_ignores_late_callbacks(self):
        pin = self.translation_pin()
        job = pin.translation
        pin.close()
        self.assertTrue(job._runner.closed)
        job._runner.completed.emit(1, sample_outcome(), OcrResult(()))
        self.assertIsNone(job.outcome)
        self.assertFalse(job.is_translating)

    def test_mosaic_rect_and_ellipse_clip_pixels_and_support_undo(self):
        image = QImage(120, 120, QImage.Format.Format_RGB32)
        for x in range(120):
            for y in range(120):
                image.setPixelColor(x, y, QColor("white" if (x // 2) % 2 else "black"))
        selection = PixelRect(-100, -50, 120, 120)
        for shape in ("rect", "ellipse"):
            with self.subTest(shape=shape):
                stack = AnnotationStack()
                stack.add(MosaicAnnotation("pixelate", strength=16, shape=shape, rect=PixelRect(-80, -30, 80, 80)))
                result = render_annotations_on_image(image, selection, stack.items)
                self.assertTrue(60 < result.pixelColor(60, 60).red() < 195)
                self.assertEqual(result.pixelColor(110, 110), image.pixelColor(110, 110))
                if shape == "ellipse":
                    self.assertEqual(result.pixelColor(21, 21), image.pixelColor(21, 21))
                stack.undo()
                self.assertEqual(render_annotations_on_image(image, selection, stack.items), image)
                stack.redo()
                self.assertEqual(len(stack.items), 1)

    def test_window_ignores_stale_results_and_no_boxes_fall_back_to_bilingual(self):
        with patch("ui.translate_window.AsyncTranslateRunner", FakeRunner):
            window = TranslateWindow(self.image, Settings(), auto_start=False)
            self.widgets.append(window)
            window.show()
            window.start_translation()
            window.start_translation()
            window._runner.completed.emit(1, sample_outcome(), OcrResult(()))
            self.assertIsNone(window.outcome)
            window._runner.completed.emit(2, sample_outcome(False), OcrResult(()))
            self.assertEqual(window.views.currentIndex(), 1)
            self.assertIn("Hello <world>", window.bilingual.toPlainText())
            pins = []
            window.pin_requested.connect(pins.append)
            window.pin_translation()
            self.assertEqual(len(pins), 1)
            self.assertFalse(pins[0].isNull())
            window.update_settings(Settings(translate_target_lang="ja"))
            window._runner.completed.emit(2, sample_outcome(), OcrResult(()))
            self.assertIsNone(window.outcome)
            self.assertEqual(window.target.currentData(), "ja")
            window.close()
            self.assertTrue(window._runner.closed)

    def test_settings_pages_save_and_probe_detects_changed_configuration(self):
        root = Path(__file__).resolve().parents[1] / "work"
        with tempfile.TemporaryDirectory(dir=root, prefix="translation-settings-") as directory:
            self.assertTrue(Path(directory).resolve().is_relative_to(root))
            with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": directory}), patch("ui.settings_panel.AsyncTranslateRunner", FakeRunner):
                window = SettingsDialog(Settings(magnifier_color_format="BGR"))
                self.widgets.append(window)
                self.assertEqual([window.navigation.item(i).text() for i in range(window.navigation.count())],
                                 ['系统','外观','截图','标注','贴图','保存','快捷键/动作','鼠标','导出/导入'])
                self.assertEqual(window.ai_key.echoMode(), QLineEdit.EchoMode.Password)
                self.assertEqual(window.candidate().magnifier_color_format, "BGR")
                window.verify_service()
                window.local_model.setText("other-local-model")
                window._runner.verified.emit(1, "你好", 20)
                self.assertIn("配置已更改", window.status.text())
                window.translate.setText("Ctrl+Alt+T")
                window.accept()
                self.assertEqual(window.result(), QDialog.DialogCode.Accepted)
                saved = Settings.load()
                self.assertEqual(saved.local_model, "other-local-model")
                self.assertEqual(saved.translate_hotkey, "Ctrl+Alt+T")
                self.assertTrue(window._runner.closed)

    def test_settings_restore_requires_click_confirmation_and_does_not_delete_images(self):
        root = Path(__file__).resolve().parents[1] / "work"
        with tempfile.TemporaryDirectory(dir=root, prefix="settings-reset-") as directory:
            with patch.dict(os.environ, {"PIXELPIN_DATA_DIR": directory}):
                screenshot = Path(directory) / 'preserve.png'
                screenshot.write_bytes(b'synthetic user data')
                window = SettingsDialog(Settings(pin_default_topmost=False, local_model='custom'))
                self.widgets.append(window)
                with patch('ui.settings_panel.QMessageBox.question', return_value=QMessageBox.StandardButton.No):
                    window.restore_button.click()
                self.assertEqual(window.local_model.text(), 'custom')
                with patch('ui.settings_panel.QMessageBox.question', return_value=QMessageBox.StandardButton.Yes):
                    window.restore_button.click()
                self.assertEqual(window.candidate(), Settings())
                window.close()
                self.assertEqual(Settings.load(), Settings())
                self.assertEqual(screenshot.read_bytes(), b'synthetic user data')

    def test_bad_tray_values_and_font_styles_are_rejected_before_apply(self):
        from dataclasses import replace
        for value in (True, -1, 3, "4"):
            with self.assertRaises(ValueError):
                replace(Settings(), tray_single_action=value).validate()
        with self.assertRaises(ValueError):
            replace(Settings(), theme_font="font';color:red}").validate()

    def test_async_close_retains_running_worker_until_it_finishes(self):
        entered, release = threading.Event(), threading.Event()
        def translate(*args, **kwargs):
            entered.set()
            release.wait(3)
            return sample_outcome(), OcrResult(())
        runner = AsyncTranslateRunner()
        try:
            with patch("core.translator.translate_screenshot", translate):
                runner.start(self.image, Settings())
                deadline = time.monotonic() + 2
                while not entered.is_set() and time.monotonic() < deadline:
                    self.app.processEvents()
                    time.sleep(.002)
                self.assertTrue(entered.is_set())
                runner.shutdown(wait=False)
                self.assertFalse(release.is_set())
                self.assertTrue(runner._thread.isRunning())
                release.set()
                runner.shutdown(wait=True)
        finally:
            release.set()
            runner.shutdown(wait=True)
