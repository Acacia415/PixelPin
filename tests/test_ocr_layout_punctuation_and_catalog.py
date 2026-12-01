"""Tests for OCR smart paragraphs, multi-column/vertical order, complex punctuation, and language catalog."""
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

os.environ.setdefault('QT_QPA_PLATFORM', 'offscreen')
from PySide6.QtCore import QEvent, Qt
from PySide6.QtGui import QColor, QImage
from PySide6.QtWidgets import QApplication
from shiboken6 import isValid

from core.geometry import PixelRect
from core.ocr import OcrLine, OcrResult
from core.ocr_backend import available_local_languages, language_component_catalog
from core.ocr_languages import (
    FOLLOW_SOFTWARE,
    OCR_LANGUAGE_CATALOG,
    OcrLanguageStatus,
    build_language_catalog_status,
    canonical_language_name,
    discover_custom_ocr_models,
)
from core.ocr_preferences import OcrWindowPreferences
from core.ocr_runner import shutdown_ocr_workers
from core.ocr_text import format_ocr_result, process_punctuation
from ui.ocr_window import OcrWindow
from ui.pin import PinWindow
from ui.settings_panel import SettingsDialog
from ui.theme import apply_theme
from utils.settings import Settings, data_directory
from test_ocr_capture import ManualRunner, MemoryClipboard


class OcrLayoutPunctuationCatalogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        root = data_directory().parent / 'work'
        self.temp = tempfile.TemporaryDirectory(dir=root, prefix='ocr-layout-catalog-')
        self.assertTrue(Path(self.temp.name).resolve().is_relative_to(root.resolve()))
        self.env = patch.dict(os.environ, {'PIXELPIN_DATA_DIR': self.temp.name})
        self.env.start()
        self.widgets = []

    def tearDown(self):
        for widget in self.widgets:
            if not isValid(widget):
                continue
            if isinstance(widget, OcrWindow):
                widget.close_for_shutdown()
            widget.close()
        shutdown_ocr_workers(wait=True)
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env.stop()
        self.temp.cleanup()

    def test_smart_paragraph_merges_wrapped_cjk_and_latin_while_preserving_stops_and_indents(self):
        result = OcrResult(
            (
                OcrLine('第一段这是一句很长的中文内容尚未结', PixelRect(20, 20, 360, 24)),
                OcrLine('束紧接着折到第二行。', PixelRect(20, 48, 220, 24)),
                OcrLine('    第二段首行缩进并且没有句号但到行尾', PixelRect(56, 80, 324, 24)),
                OcrLine('回到栏左边界继续完成本段。', PixelRect(20, 108, 260, 24)),
                OcrLine('Internationalization and local-', PixelRect(20, 150, 355, 24)),
                OcrLine('ization work offline smoothly.', PixelRect(20, 178, 280, 24)),
            )
        )
        smart = format_ocr_result(result, layout=0)
        self.assertEqual(
            smart,
            (
                '第一段这是一句很长的中文内容尚未结束紧接着折到第二行。\n'
                '第二段首行缩进并且没有句号但到行尾回到栏左边界继续完成本段。\n'
                'Internationalization and localization work offline smoothly.'
            ),
        )
        kept = format_ocr_result(result, layout=2)
        self.assertEqual(len(kept.splitlines()), 6)

    def test_two_column_layout_with_spanning_header_reads_left_column_before_right_column(self):
        # Simulate interleaved Y-order lines from a two-column page with a full-width title.
        result = OcrResult(
            (
                OcrLine('第一章 双栏排版测试标题', PixelRect(20, 10, 460, 28)),
                OcrLine('左栏第一行未完继续', PixelRect(20, 60, 190, 22)),
                OcrLine('右栏第一行独立句。', PixelRect(280, 60, 190, 22)),
                OcrLine('左栏第二行收尾。', PixelRect(20, 86, 150, 22)),
                OcrLine('右栏第二行独立句。', PixelRect(280, 92, 190, 22)),
            )
        )
        formatted = format_ocr_result(result, layout=0)
        self.assertEqual(
            formatted,
            (
                '第一章 双栏排版测试标题\n'
                '左栏第一行未完继续左栏第二行收尾。\n'
                '右栏第一行独立句。\n'
                '右栏第二行独立句。'
            ),
        )
        single_kv = OcrResult(
            (
                OcrLine('项目名称', PixelRect(20, 20, 80, 24)),
                OcrLine('PixelPin', PixelRect(220, 20, 90, 24)),
            )
        )
        self.assertEqual(format_ocr_result(single_kv, layout=0), '项目名称 PixelPin')

    def test_vertical_columns_respect_rtl_and_ltr_order_and_mixed_direction(self):
        vertical = OcrResult(
            (
                OcrLine('左列山高水长。', PixelRect(40, 20, 24, 160)),
                OcrLine('中列清风明月。', PixelRect(110, 20, 24, 160)),
                OcrLine('右列春暖花开。', PixelRect(180, 20, 24, 160)),
            )
        )
        self.assertEqual(
            format_ocr_result(vertical, layout=0, vertical_order=0),
            '右列春暖花开。\n中列清风明月。\n左列山高水长。',
        )
        self.assertEqual(
            format_ocr_result(vertical, layout=0, vertical_order=1),
            '左列山高水长。\n中列清风明月。\n右列春暖花开。',
        )
        mixed = OcrResult(
            (
                OcrLine('横排页眉说明', PixelRect(20, 10, 200, 24)),
                OcrLine('左列内容。', PixelRect(40, 50, 24, 140)),
                OcrLine('右列内容。', PixelRect(120, 50, 24, 140)),
            )
        )
        self.assertEqual(
            format_ocr_result(mixed, layout=0, vertical_order=0),
            '横排页眉说明\n右列内容。\n左列内容。',
        )
        with self.assertRaises(ValueError):
            format_ocr_result(vertical, layout=0, vertical_order=2)

    def test_ocr_window_vertical_choice_persists_regenerates_and_syncs_pin_all_text(self):
        image = QImage(300, 240, QImage.Format.Format_RGB32)
        image.fill(QColor('white'))
        vertical = OcrResult(
            (
                OcrLine('左列文字。', PixelRect(30, 20, 22, 130)),
                OcrLine('右列文字。', PixelRect(110, 20, 22, 130)),
            ),
            'zh-Hans-CN',
            (('zh-Hans-CN', '简体中文'),),
        )
        window = OcrWindow(
            image, Settings(), clipboard=MemoryClipboard(), runner_factory=ManualRunner
        )
        self.widgets.append(window)
        window.start_recognition()
        window._runner.completed.emit(window._request_id, vertical)
        self.assertEqual(window.editor.toPlainText(), '右列文字。\n左列文字。')

        window.vertical_choice.setCurrentIndex(window.vertical_choice.findData(1))
        self.assertEqual(window.editor.toPlainText(), '左列文字。\n右列文字。')
        self.assertEqual(OcrWindowPreferences.load(Settings()).vertical_order, 1)

        pin = PinWindow(image.copy(), preferences=Settings())
        self.widgets.append(pin)
        pin.ocr_result = vertical
        self.assertEqual(pin.all_ocr_text(), '左列文字。\n右列文字。')

    def test_complex_quotes_corner_brackets_versions_ipv4_and_mixed_boundaries(self):
        nested = '他说:"请阅读\'第一章\'的说明!"'
        self.assertEqual(process_punctuation(nested, 2), '他说：“请阅读‘第一章’的说明！”')

        corner = '「引用『内部』文本」，don’t worry，v1.2.3 与 192.168.1.1:8080 正常。'
        self.assertEqual(
            process_punctuation(corner, 1),
            '"引用\'内部\'文本", don\'t worry, v1.2.3 与 192.168.1.1:8080 正常.',
        )
        wide_corner = process_punctuation(
            '「保持直角」 ("括号内引号") don\'t v2.0.1 10.0.0.1:443', 2
        )
        self.assertIn('「保持直角」', wide_corner)
        self.assertIn('（“括号内引号”）', wide_corner)
        self.assertIn("don't", wide_corner)
        self.assertIn('v2.0.1', wide_corner)
        self.assertIn('10.0.0.1:443', wide_corner)

    def test_language_catalog_d_drive_custom_models_and_management_dialog(self):
        self.assertGreaterEqual(len(OCR_LANGUAGE_CATALOG), 16)
        self.assertEqual(canonical_language_name('ja-JP'), '日本語')
        self.assertEqual(canonical_language_name('zh-tw'), '繁体中文')

        models_dir = Path(self.temp.name) / 'ocr_models'
        ja_dir = models_dir / 'ja-JP'
        ja_dir.mkdir(parents=True)
        (ja_dir / 'rec.onnx').write_bytes(b'onnx-weights')
        (ja_dir / 'manifest.json').write_text(
            json.dumps({'tag': 'ja-JP', 'name': '日本語（离线模型）'}), encoding='utf-8'
        )
        ko_file = models_dir / 'ko-KR.onnx'
        ko_file.write_bytes(b'onnx-ko')

        discovered = discover_custom_ocr_models()
        self.assertEqual(
            [(tag, name) for tag, name, _ in discovered],
            [('ja-JP', '日本語（离线模型）'), ('ko-KR', '한국어')],
        )
        with patch('core.ocr_languages.custom_ocr_models_dir', return_value=Path(r'C:\bad_models')):
            self.assertEqual(discover_custom_ocr_models(), ())

        with patch('core.ocr_backend.local_available', return_value=True), patch(
            'core.ocr_backend.available_ocr_languages', return_value=(('fr-FR', 'Français'),)
        ):
            langs = dict(available_local_languages())
            self.assertIn('zh-Hans-CN', langs)
            self.assertIn('ja-JP', langs)
            self.assertIn('ko-KR', langs)
            self.assertIn('fr-FR', langs)
            catalog = language_component_catalog()

        by_tag = {item.tag: item for item in catalog}
        self.assertEqual(by_tag['zh-Hans-CN'].source, 'local_onnx')
        self.assertEqual(by_tag['ja-JP'].source, 'custom_onnx')
        self.assertEqual(by_tag['fr-FR'].source, 'winrt')
        self.assertFalse(by_tag['de-DE'].installed)

        fake_catalog = (
            OcrLanguageStatus('zh-Hans-CN', '简体中文', True, 'local_onnx', '内置模型'),
            OcrLanguageStatus('ja-JP', '日本語', True, 'custom_onnx', 'D 盘离线包'),
            OcrLanguageStatus('de-DE', 'Deutsch', False, 'uninstalled', '未安装'),
        )
        settings_dlg = SettingsDialog(Settings(desktop_toolbar_mode=0))
        self.widgets.append(settings_dlg)
        settings_dlg.ocr_language._catalog_loader = lambda: fake_catalog
        mgr = settings_dlg.ocr_language.open_catalog_dialog()
        self.widgets.append(mgr)
        self.assertEqual(mgr.table.rowCount(), 3)
        mgr.table.selectRow(1)
        self.assertTrue(mgr.apply_selected_button.isEnabled())
        mgr.apply_selected_button.click()
        self.assertEqual(settings_dlg.ocr_language.value(), 'ja-JP')
        self.assertEqual(settings_dlg.candidate().ocr_language, 'ja-JP')
        mgr.table.selectRow(2)
        self.assertFalse(mgr.apply_selected_button.isEnabled())
        mgr.use_default_button.click()
        self.assertEqual(settings_dlg.ocr_language.value(), FOLLOW_SOFTWARE)


if __name__ == '__main__':
    unittest.main()
