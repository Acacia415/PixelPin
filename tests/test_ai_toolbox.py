"""Offline tests for Phase 6 AI recognition toolbox: Table (.xlsx), Document (.docx), Formula (LaTeX/MathML/SVG)."""
from __future__ import annotations

import os

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET

from shiboken6 import isValid
from PySide6.QtCore import QEvent, QPoint, Qt
from PySide6.QtGui import QColor, QImage, QPainter, QPen
from PySide6.QtWidgets import QApplication

from core.ai_toolbox import (
    DocumentBlock,
    DocumentRecognitionOutcome,
    FormulaRecognitionOutcome,
    TableRecognitionOutcome,
    column_index_to_letter,
    detect_table_grid_lines,
    export_document_to_docx,
    export_document_to_latex,
    export_document_to_markdown,
    export_document_to_pdf,
    export_formula_to_docx,
    export_formula_to_svg,
    export_table_to_xlsx,
    format_table_csv,
    format_table_html,
    format_table_markdown,
    format_table_tsv,
    latex_to_mathml,
    read_docx_structure,
    read_xlsx_rows,
    recognize_document,
    recognize_formula,
    recognize_table,
)
from core.capture import ScreenFrame
from core.desktop_tools import DESKTOP_ACTIONS
from core.geometry import PixelRect, ScreenMapping
from core.ocr import OcrLine, OcrResult, OcrWord
from main import Controller
from ui.ai_recognition_window import (
    DocumentRecognitionWindow,
    FormulaRecognitionWindow,
    TableRecognitionWindow,
)
from ui.theme import apply_theme
from utils.settings import Settings


def _box_poly(rect: PixelRect) -> tuple[tuple[float, float], ...]:
    return (
        (float(rect.x), float(rect.y)),
        (float(rect.right), float(rect.y)),
        (float(rect.right), float(rect.bottom)),
        (float(rect.x), float(rect.bottom)),
    )


def _make_word(text: str, x: int, y: int, w: int, h: int) -> OcrWord:
    r = PixelRect(x, y, w, h)
    return OcrWord(text=text, rect=r, polygon=_box_poly(r))


def _make_line(text: str, x: int, y: int, w: int, h: int, words: tuple[OcrWord, ...] = ()) -> OcrLine:
    r = PixelRect(x, y, w, h)
    if not words:
        words = (_make_word(text, x, y, w, h),)
    return OcrLine(text=text, rect=r, words=words, polygon=_box_poly(r))


class AiToolboxTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)
        apply_theme(cls.app)

    def setUp(self):
        root = Path(__file__).resolve().parents[1] / "work"
        self.temp = tempfile.TemporaryDirectory(dir=root, prefix="ai-toolbox-test-")
        self.env_patch = patch.dict(os.environ, {"PIXELPIN_DATA_DIR": self.temp.name})
        self.env_patch.start()
        self.widgets: list = []
        self.controllers: list[Controller] = []

    def tearDown(self):
        for ctrl in self.controllers:
            ctrl.shutdown()
        for w in self.widgets:
            if isValid(w):
                w.close()
                w.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.env_patch.stop()
        self.temp.cleanup()

    def test_table_grid_line_detection_and_ocr_reconstruction(self):
        # 1) Draw a 3x3 bordered table image
        img = QImage(360, 180, QImage.Format.Format_ARGB32)
        img.fill(QColor("#ffffff"))
        painter = QPainter(img)
        painter.setPen(QPen(QColor("#111827"), 2))
        xs = [20, 130, 240, 340]
        ys = [20, 70, 120, 165]
        for y in ys:
            painter.drawLine(xs[0], y, xs[-1], y)
        for x in xs:
            painter.drawLine(x, ys[0], x, ys[-1])
        painter.end()

        det_x, det_y = detect_table_grid_lines(img)
        self.assertEqual(len(det_x), 4)
        self.assertEqual(len(det_y), 4)

        fake_ocr = OcrResult(
            lines=(
                _make_line("项目", 35, 32, 60, 22),
                _make_line("单价", 148, 32, 60, 22),
                _make_line("数量", 258, 32, 60, 22),
                _make_line("显示器", 35, 82, 72, 22),
                _make_line("1299.50", 148, 82, 76, 22),
                _make_line("2", 258, 82, 24, 22),
                _make_line("编号007", 35, 132, 78, 22),
                _make_line("89.00", 148, 132, 64, 22),
                _make_line("0012", 258, 132, 48, 22),
            ),
            engine_name="SyntheticOCR",
        )
        outcome = recognize_table(img, Settings(), ocr_fn=lambda _im, _lg: fake_ocr)
        self.assertTrue(outcome.used_grid_lines)
        self.assertEqual(
            outcome.rows,
            (
                ("项目", "单价", "数量"),
                ("显示器", "1299.50", "2"),
                ("编号007", "89.00", "0012"),
            ),
        )

        # 2) Borderless table reconstructed purely from 2D token coordinates
        blank = QImage(360, 160, QImage.Format.Format_ARGB32)
        blank.fill(QColor("#ffffff"))
        outcome_coord = recognize_table(blank, Settings(), ocr_fn=lambda _im, _lg: fake_ocr)
        self.assertFalse(outcome_coord.used_grid_lines)
        self.assertEqual(outcome_coord.rows, outcome.rows)

    def test_xlsx_openxml_export_roundtrip_formats_and_d_drive_guard(self):
        self.assertEqual(column_index_to_letter(0), "A")
        self.assertEqual(column_index_to_letter(25), "Z")
        self.assertEqual(column_index_to_letter(26), "AA")
        self.assertEqual(column_index_to_letter(27), "AB")

        rows = [
            ["工单号", "负责人", "金额", "备注"],
            ["0042", "张三", "1580.25", "含 A|B 管道符"],
            ["0043", "李四", "-20", "正常"],
        ]
        xlsx_path = Path(self.temp.name) / "table_out.xlsx"
        saved = export_table_to_xlsx(rows, xlsx_path, sheet_name="财务明细")
        self.assertEqual(saved, xlsx_path.resolve())
        self.assertTrue(saved.exists())

        # Read back via OpenXML XML parser & verify leading zeros ("0042") and numbers survive intact
        restored = read_xlsx_rows(saved)
        self.assertEqual(restored, rows)

        # Check TSV, CSV, Markdown, HTML outputs
        self.assertIn("0042\t张三\t1580.25", format_table_tsv(rows))
        self.assertIn("0042,张三,1580.25", format_table_csv(rows))
        md = format_table_markdown(rows)
        self.assertIn(r"含 A\|B 管道符", md)
        self.assertIn("| --- | --- | --- | --- |", md)
        html_str = format_table_html(rows)
        self.assertIn("<table", html_str)
        self.assertIn("<th", html_str)

        with self.assertRaises(ValueError):
            export_table_to_xlsx(rows, r"C:\temp\forbidden.xlsx")

    def test_document_layout_recovery_and_docx_md_tex_pdf_exports(self):
        img = QImage(600, 420, QImage.Format.Format_ARGB32)
        img.fill(QColor("#ffffff"))
        doc_ocr = OcrResult(
            lines=(
                _make_line("系统架构设计说明", 140, 24, 300, 38),
                _make_line("1. 核心目标", 40, 84, 150, 26),
                _make_line("本模块完全在本地离线运行，无需依赖付费接口即可提取版面结构，", 40, 122, 510, 20),
                _make_line("并支持一键导出为标准可编辑的办公文档格式。", 40, 148, 410, 20),
                _make_line("• 支持多级标题字号识别", 40, 188, 240, 20),
                _make_line("• 支持自然段落跨行自动拼接", 40, 214, 260, 20),
            ),
            engine_name="SyntheticOCR",
        )
        outcome = recognize_document(img, Settings(), ocr_fn=lambda _im, _lg: doc_ocr)
        kinds = [b.kind for b in outcome.blocks]
        self.assertEqual(kinds, ["heading", "heading", "paragraph", "list_item", "list_item"])
        self.assertIn("无需依赖付费接口即可提取版面结构，并支持一键导出", outcome.blocks[2].text)

        # Append a Markdown table & bold formatting, then export to .docx / .md / .tex / .pdf
        rich_md = outcome.markdown + "\n\n| 模块 | 状态 |\n| --- | --- |\n| **表格** | 已完成 |\n"
        docx_path = Path(self.temp.name) / "doc_out.docx"
        export_document_to_docx(rich_md, docx_path)
        parsed_docx = read_docx_structure(docx_path)
        styles = [st for st, _ in parsed_docx["paragraphs"]]
        self.assertIn("Heading1", styles)
        self.assertIn("Heading2", styles)
        self.assertEqual(parsed_docx["tables"], [[["模块", "状态"], ["表格", "已完成"]]])

        md_path = export_document_to_markdown(rich_md, Path(self.temp.name) / "doc_out.md")
        tex_path = export_document_to_latex(rich_md, Path(self.temp.name) / "doc_out.tex")
        pdf_path = export_document_to_pdf(rich_md, Path(self.temp.name) / "doc_out.pdf")
        self.assertIn("系统架构设计说明", md_path.read_text(encoding="utf-8"))
        tex_content = tex_path.read_text(encoding="utf-8")
        self.assertIn(r"\section{系统架构设计说明}", tex_content)
        self.assertIn(r"\begin{tabular}", tex_content)
        self.assertTrue(pdf_path.exists() and pdf_path.stat().st_size > 200)

        with self.assertRaises(ValueError):
            export_document_to_docx(rich_md, r"C:\temp\forbidden.docx")

    def test_formula_fraction_scripts_mathml_svg_and_docx_export(self):
        # Draw horizontal fraction bar between numerator "a + b" and denominator "2"
        img = QImage(220, 120, QImage.Format.Format_ARGB32)
        img.fill(QColor("#ffffff"))
        painter = QPainter(img)
        painter.setPen(QPen(QColor("#000000"), 3))
        painter.drawLine(70, 58, 175, 58)
        painter.end()

        w_lhs = _make_word("y=", 20, 44, 36, 26)
        w_num = _make_word("x", 98, 20, 18, 24)
        w_sup = _make_word("2", 118, 14, 12, 14)
        w_den = _make_word("α", 112, 68, 22, 24)
        formula_ocr = OcrResult(
            lines=(
                _make_line("y=", 20, 44, 36, 26, (w_lhs,)),
                _make_line("x2", 98, 14, 32, 30, (w_num, w_sup)),
                _make_line("α", 112, 68, 22, 24, (w_den,)),
            ),
            engine_name="SyntheticOCR",
        )
        outcome = recognize_formula(img, Settings(), ocr_fn=lambda _im, _lg: formula_ocr)
        self.assertIn(r"\frac{x^2}{\alpha}", outcome.latex)

        # Verify Presentation MathML XML validity & structural tags
        mml = latex_to_mathml(r"\frac{\sqrt{x^2 + 1}}{\alpha_i}")
        root_xml = ET.fromstring(mml)
        xml_str = ET.tostring(root_xml, encoding="unicode")
        self.assertIn("mfrac", xml_str)
        self.assertIn("msqrt", xml_str)
        self.assertIn("msup", xml_str)
        self.assertIn("msub", xml_str)

        svg_path = export_formula_to_svg(outcome.latex, Path(self.temp.name) / "formula.svg")
        f_docx_path = export_formula_to_docx(outcome.latex, Path(self.temp.name) / "formula.docx")
        self.assertIn("<svg", svg_path.read_text(encoding="utf-8"))
        self.assertTrue(f_docx_path.exists())

    def test_windows_ui_editing_copy_preview_and_controller_end_to_end(self):
        # 1) All 10 desktop actions are now available=True
        self.assertEqual(len(DESKTOP_ACTIONS), 10)
        self.assertTrue(all(act.available for act in DESKTOP_ACTIONS))

        sample_img = QImage(240, 120, QImage.Format.Format_ARGB32)
        sample_img.fill(QColor("#ffffff"))

        # 2) TableRecognitionWindow edit + copy HTML/TSV + save XLSX
        tbl_win = TableRecognitionWindow(
            sample_img,
            Settings(),
            initial_outcome=TableRecognitionOutcome((("列A", "列B"), ("10", "20")), "测试引擎", True, 5.0),
        )
        self.widgets.append(tbl_win)
        tbl_win.table.item(1, 1).setText("99")
        copied_tsv = tbl_win.copy_table()
        self.assertEqual(copied_tsv, "列A\t列B\n10\t99")
        self.assertIn("<table", self.app.clipboard().mimeData().html())
        out_xlsx = tbl_win.save_as_xlsx(Path(self.temp.name) / "ui_table.xlsx")
        self.assertEqual(read_xlsx_rows(out_xlsx), [["列A", "列B"], ["10", "99"]])

        # 3) DocumentRecognitionWindow Markdown <-> Preview toggle + export .docx
        doc_win = DocumentRecognitionWindow(
            sample_img,
            Settings(),
            initial_outcome=DocumentRecognitionOutcome(
                (DocumentBlock("heading", "测试标题", level=1),),
                "# 测试标题\n\n正文内容",
                "测试引擎",
                4.0,
            ),
        )
        self.widgets.append(doc_win)
        doc_win.set_view_mode(1)
        self.assertIs(doc_win.doc_views.currentWidget(), doc_win.preview_browser)
        doc_win.set_view_mode(0)
        self.assertEqual(doc_win.copy_markdown(), "# 测试标题\n\n正文内容")
        out_docx = doc_win.export_document("docx", Path(self.temp.name) / "ui_doc.docx")
        self.assertTrue(out_docx is not None and out_docx.exists())

        # 4) FormulaRecognitionWindow live preview + MathML copy + pin formula to screen via Controller
        ctrl = Controller(self.app, Settings(desktop_toolbar_mode=2), archive_root=Path(self.temp.name))
        self.controllers.append(ctrl)

        geo = self.app.primaryScreen().geometry()
        mapping = ScreenMapping(
            self.app.primaryScreen().name(),
            PixelRect(0, 0, geo.width(), geo.height()),
            PixelRect(geo.x(), geo.y(), geo.width(), geo.height()),
            1.0,
        )
        frame = ScreenFrame(mapping, sample_img.scaled(geo.size()), "synthetic")

        with (
            patch("ui.ai_recognition_window._BaseRecognitionWindow.start_recognition"),
            patch.object(ctrl.service, "capture", side_effect=lambda _b: ctrl.captured([frame], {})),
            patch("ui.overlay.cursor_position", return_value=(100, 100)),
        ):
            ctrl.desktop_action("formulaRecognition")
            self.app.processEvents()
            self.assertIsNotNone(ctrl.session)
            ctrl.session.selection = PixelRect(20, 20, 160, 80)
            ctrl.session.commit("latex_ocr")
            self.app.processEvents()

            self.assertEqual(len(ctrl.ai_recognition_windows), 1)
            f_win = ctrl.ai_recognition_windows[0]
            self.assertIsInstance(f_win, FormulaRecognitionWindow)
            f_win.set_latex_code(r"\sum_{i=1}^{n} i = \frac{n(n+1)}{2}")
            self.assertIsNotNone(f_win.formula_preview.pixmap())
            mml_copied = f_win.copy_mathml()
            self.assertIn("<mfrac>", mml_copied)

            # Click "贴到屏幕" -> creates a real LaTeX formula PinWindow!
            f_win.pin_button.click()
            self.app.processEvents()
            self.assertEqual(len(ctrl.pins), 1)

            # Trigger Table Recognition directly from PinWindow's "高级识别" handler
            t_win = ctrl.show_pin_ai_recognition(ctrl.pins[0], "table")
            self.assertIsInstance(t_win, TableRecognitionWindow)
            self.assertEqual(len(ctrl.ai_recognition_windows), 2)


if __name__ == "__main__":
    unittest.main()
