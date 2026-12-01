"""Light-themed native-style windows for Table, Document, and Formula Recognition.

Grounded in `docs/research/ai-toolbox-recognition.md`:
- `PixTableRecDialog` (`0x14030ada0` / `0x14031f070`): Original image | Editable table grid + Save as XLSX / CSV / Copy
- `PixMarkdownRecDialog` (`0x140323bb0`): Copy Markdown + Export (.docx / .md / .tex / .pdf) + Markdown/Preview toggle
- `PinWindowLatex` / `PixFormulaRender` (`0x1400ebd40`): Live formula card + LaTeX editor + Copy LaTeX / MathML / Save SVG / Word
"""
from __future__ import annotations

from dataclasses import replace
from pathlib import Path
from typing import Callable

from PySide6.QtCore import QMimeData, QPoint, Qt, Signal, Slot
from PySide6.QtGui import QColor, QFont, QImage, QKeySequence, QPixmap, QShortcut, QTextCursor
from PySide6.QtWidgets import (
    QApplication,
    QButtonGroup,
    QFileDialog,
    QFrame,
    QHBoxLayout,
    QHeaderView,
    QLabel,
    QMenu,
    QPlainTextEdit,
    QProgressBar,
    QPushButton,
    QSizeGrip,
    QSplitter,
    QStackedWidget,
    QTableWidget,
    QTableWidgetItem,
    QTextBrowser,
    QVBoxLayout,
    QWidget,
)

from core.ai_toolbox import (
    AsyncAiRecognitionRunner,
    DocumentRecognitionOutcome,
    FormulaRecognitionOutcome,
    TableRecognitionOutcome,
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
    strip_latex_delimiters,
)
from core.pin_supported_types import render_latex_pin_card
from ui.glass import GLASS_STYLE, GlassDialog
from ui.ocr_image_view import OcrImageView
from ui.settings_layout import SettingsCheckBox
from utils.settings import Settings, data_directory


class _DragTitleBar(QWidget):
    def mousePressEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton and self.window().windowHandle():
            self.window().windowHandle().startSystemMove()
        super().mousePressEvent(event)

    def mouseDoubleClickEvent(self, event) -> None:
        if event.button() == Qt.MouseButton.LeftButton:
            win = self.window()
            win.showNormal() if win.isMaximized() else win.showMaximized()
            event.accept()


def _default_export_dir(settings: Settings) -> Path:
    from utils.storage_policy import is_storage_path_allowed
    manual = getattr(settings, "save_manual_dir", "").strip()
    if manual:
        cand = Path(manual)
        try:
            if is_storage_path_allowed(cand):
                cand.mkdir(parents=True, exist_ok=True)
                return cand
        except OSError:
            pass
    fallback = data_directory().parent / "work" / "exports"
    fallback.mkdir(parents=True, exist_ok=True)
    return fallback


class _BaseRecognitionWindow(GlassDialog):
    """Shared light-themed shell matching `OcrWindow` & `PixMarkdownRecDialog` / `PixTableRecDialog`."""

    closed = Signal(object)
    copied = Signal(str)
    exported = Signal(Path)
    failed = Signal(str)

    MODE_NAME = "document"
    WINDOW_TITLE = "PixPin 识别"

    def __init__(
        self,
        image: QImage,
        settings: Settings,
        *,
        clipboard=None,
        runner_factory: Callable[..., AsyncAiRecognitionRunner] | None = None,
        ocr_fn=None,
        file_dialog_fn: Callable[[QWidget, str, str, str], tuple[str, str]] | None = None,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent, settings.glass_effect)
        self.settings = replace(settings)
        if image is None or image.isNull():
            placeholder = QImage(2, 2, QImage.Format.Format_ARGB32)
            placeholder.fill(QColor("#ffffff"))
            self.image = placeholder
        else:
            self.image = image.copy()

        self.clipboard = clipboard if clipboard is not None else QApplication.instance().clipboard()
        self._file_dialog_fn = file_dialog_fn or QFileDialog.getSaveFileName
        self._ocr_fn = ocr_fn
        self._runner_factory = runner_factory or AsyncAiRecognitionRunner
        self._runner: AsyncAiRecognitionRunner | None = None
        self._request_id = 0
        self._closed = False
        self._topmost = True

        self.setStyleSheet(GLASS_STYLE)
        self.setWindowTitle(self.WINDOW_TITLE)
        self.setWindowFlags(
            Qt.WindowType.Window
            | Qt.WindowType.FramelessWindowHint
            | Qt.WindowType.WindowStaysOnTopHint
        )
        self.setMinimumSize(640, 380)
        self.resize(940, 560)

        self._close_shortcut = QShortcut(QKeySequence("Ctrl+W"), self)
        self._close_shortcut.activated.connect(self.close)

        self._root_layout = QVBoxLayout(self)
        self._root_layout.setContentsMargins(1, 1, 1, 1)
        self._root_layout.setSpacing(0)

        # Title bar
        titlebar = _DragTitleBar(self)
        title_row = QHBoxLayout(titlebar)
        title_row.setContentsMargins(14, 8, 8, 8)
        title_row.setSpacing(8)
        title_lbl = QLabel(self.WINDOW_TITLE)
        title_lbl.setStyleSheet("font-size:14px;font-weight:600;color:#1f2329;")
        title_row.addWidget(title_lbl)
        title_row.addStretch()

        self.toolbar_slot = QHBoxLayout()
        self.toolbar_slot.setSpacing(6)
        title_row.addLayout(self.toolbar_slot)

        self.show_original_check = SettingsCheckBox("显示原图")
        self.show_original_check.setChecked(True)
        self.show_original_check.toggled.connect(self._toggle_original_pane)
        title_row.addWidget(self.show_original_check)

        self.topmost_button = QPushButton("置顶")
        self.topmost_button.setCheckable(True)
        self.topmost_button.setChecked(True)
        self.topmost_button.toggled.connect(self.set_topmost)
        title_row.addWidget(self.topmost_button)

        for sym, tip, cb in (
            ("−", "最小化", self.showMinimized),
            ("□", "最大化/还原", self.toggle_maximized),
            ("×", "关闭 (Ctrl+W)", self.close),
        ):
            btn = QPushButton(sym)
            btn.setToolTip(tip)
            btn.setFixedWidth(30)
            btn.clicked.connect(cb)
            title_row.addWidget(btn)
        self._root_layout.addWidget(titlebar)

        top_div = QFrame()
        top_div.setFixedHeight(1)
        top_div.setStyleSheet("background:#e5e6eb;")
        self._root_layout.addWidget(top_div)

        # Horizontal splitter: Original Image | Recognition Result
        self.splitter = QSplitter(Qt.Orientation.Horizontal)
        self.splitter.setChildrenCollapsible(False)

        self.source_pane = QWidget()
        src_layout = QVBoxLayout(self.source_pane)
        src_layout.setContentsMargins(12, 10, 6, 10)
        src_hdr = QLabel("原始图像")
        src_hdr.setStyleSheet("font-weight:600;color:#4e5969;")
        src_layout.addWidget(src_hdr)
        self.original_view = OcrImageView(self.image)
        src_layout.addWidget(self.original_view, 1)
        self.splitter.addWidget(self.source_pane)

        self.right_pane = QWidget()
        self.results_layout = QVBoxLayout(self.right_pane)
        self.results_layout.setContentsMargins(8, 10, 12, 10)

        hdr_row = QHBoxLayout()
        res_hdr = QLabel("识别结果")
        res_hdr.setStyleSheet("font-weight:600;color:#4e5969;")
        hdr_row.addWidget(res_hdr)
        self.header_extra_slot = QHBoxLayout()
        self.header_extra_slot.setSpacing(6)
        hdr_row.addLayout(self.header_extra_slot)
        hdr_row.addStretch()
        self.status_label = QLabel("准备就绪")
        self.status_label.setStyleSheet("font-size:12px;color:#86909c;")
        hdr_row.addWidget(self.status_label)
        self.results_layout.addLayout(hdr_row)

        self.stack = QStackedWidget()
        self.editor_container = QWidget()
        self.stack.addWidget(self.editor_container)

        # Loading / error status page
        self.status_page = QWidget()
        st_layout = QVBoxLayout(self.status_page)
        st_layout.addStretch()
        self.status_title = QLabel("正在识别...")
        self.status_title.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.status_title.setStyleSheet("font-size:17px;font-weight:600;color:#1f2329;")
        st_layout.addWidget(self.status_title)
        self.status_detail = QLabel("正在本地分析版面与文字结构，请稍候。")
        self.status_detail.setWordWrap(True)
        self.status_detail.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.status_detail.setStyleSheet("color:#646a73;font-size:13px;")
        st_layout.addWidget(self.status_detail)
        self.progress = QProgressBar()
        self.progress.setRange(0, 0)
        self.progress.setTextVisible(False)
        self.progress.setFixedHeight(3)
        st_layout.addWidget(self.progress)
        self.stream_preview = QPlainTextEdit()
        self.stream_preview.setReadOnly(True)
        self.stream_preview.setUndoRedoEnabled(False)
        self.stream_preview.setAccessibleName("正在接收的识别内容")
        self.stream_preview.hide()
        st_layout.addWidget(self.stream_preview, 4)
        self.cancel_button = QPushButton("取消识别")
        self.cancel_button.clicked.connect(self.cancel_recognition)
        self.cancel_button.hide()
        st_layout.addWidget(self.cancel_button, 0, Qt.AlignmentFlag.AlignCenter)
        self.retry_button = QPushButton("重新识别")
        self.retry_button.clicked.connect(self.start_recognition)
        st_layout.addWidget(self.retry_button, 0, Qt.AlignmentFlag.AlignCenter)
        st_layout.addStretch()
        self.stack.addWidget(self.status_page)

        self.results_layout.addWidget(self.stack, 1)

        self.footer_row = QHBoxLayout()
        self.footer_row.setContentsMargins(0, 6, 0, 0)
        self.footer_row.setSpacing(8)
        self.results_layout.addLayout(self.footer_row)

        self.splitter.addWidget(self.right_pane)
        self.splitter.setStretchFactor(0, 0)
        self.splitter.setStretchFactor(1, 1)
        self.splitter.setSizes([360, 560])
        self._root_layout.addWidget(self.splitter, 1)

        grip_bar = QHBoxLayout()
        grip_bar.setContentsMargins(12, 2, 4, 4)
        self.engine_badge = QLabel("")
        self.engine_badge.setStyleSheet("font-size:11px;color:#86909c;")
        grip_bar.addWidget(self.engine_badge)
        grip_bar.addStretch()
        grip_bar.addWidget(QSizeGrip(self))
        self._root_layout.addLayout(grip_bar)

    def _toggle_original_pane(self, checked: bool) -> None:
        self.source_pane.setVisible(bool(checked))

    def toggle_maximized(self) -> None:
        if self.isMaximized():
            self.showNormal()
        else:
            self.showMaximized()

    def set_topmost(self, topmost: bool) -> None:
        self._topmost = bool(topmost)
        was_visible = self.isVisible()
        flags = Qt.WindowType.Window | Qt.WindowType.FramelessWindowHint
        if self._topmost:
            flags |= Qt.WindowType.WindowStaysOnTopHint
        self.setWindowFlags(flags)
        if was_visible:
            self.show()

    def _choose_save_path(self, caption: str, default_filename: str, name_filter: str) -> Path | None:
        initial = str(_default_export_dir(self.settings) / default_filename)
        chosen, _ = self._file_dialog_fn(self, caption, initial, name_filter)
        if not chosen:
            return None
        return Path(chosen)

    def _ensure_runner(self) -> AsyncAiRecognitionRunner:
        if self._runner is None:
            self._runner = self._runner_factory(self, ocr_fn=self._ocr_fn)
            self._runner.finished.connect(self._on_runner_finished)
            self._runner.failed.connect(self._on_runner_failed)
            if hasattr(self._runner, "progressed"):
                self._runner.progressed.connect(self._on_runner_progressed)
        return self._runner

    def _set_output_enabled(self, enabled):
        for layout in (self.toolbar_slot, self.header_extra_slot, self.footer_row):
            for index in range(layout.count()):
                widget = layout.itemAt(index).widget()
                if widget is not None:
                    widget.setEnabled(enabled)

    def start_recognition(self) -> None:
        if self._closed:
            return
        self.stack.setCurrentWidget(self.status_page)
        self._set_output_enabled(False)
        self.engine_badge.clear()
        self.progress.show()
        self.cancel_button.show()
        self.retry_button.hide()
        self.stream_preview.clear()
        self.stream_preview.hide()
        self.status_title.setText("正在识别...")
        vision = self.settings.ai_use_vision and self.settings.translate_provider in ("ai", "local")
        self.status_detail.setText("正在准备视觉识别…" if vision else "正在本地提取结构与内容…")
        self.status_label.setText("识别中...")
        runner = self._ensure_runner()
        self._request_id = runner.start(self.MODE_NAME, self.image, self.settings)

    @Slot(int, str, str, int, int)
    def _on_runner_progressed(self, request_id, mode, preview, characters, lines):
        if request_id != self._request_id or mode != self.MODE_NAME or self._closed:
            return
        self.stream_preview.setVisible(bool(preview))
        self.stream_preview.setPlainText(preview)
        if preview:
            self.stream_preview.moveCursor(QTextCursor.MoveOperation.End)
            self.status_detail.setText("正在接收识别内容…")
            self.status_label.setText(f"已接收 {characters} 字 · 预览 {lines} 行")
        else:
            self.status_detail.setText("正在本地提取结构与内容…")
            self.status_label.setText("识别中...")

    @Slot()
    def cancel_recognition(self):
        if not self._request_id or self._closed:
            return
        self._request_id = 0
        cancel = getattr(self._runner, "cancel", None)
        if callable(cancel):
            cancel()
        self._stop_progress()
        self.retry_button.show()
        self.status_title.setText("已取消识别")
        self.status_detail.clear()
        self.status_label.setText("已取消")

    def _stop_progress(self):
        self.progress.hide()
        self.cancel_button.hide()
        self.stream_preview.hide()
        self.stream_preview.clear()

    @Slot(int, str, object)
    def _on_runner_finished(self, request_id: int, mode: str, outcome: object) -> None:
        if request_id != self._request_id or mode != self.MODE_NAME or self._closed:
            return
        self._request_id = 0
        self._stop_progress()
        self.apply_outcome(outcome)
        self._set_output_enabled(True)

    @Slot(int, str, str)
    def _on_runner_failed(self, request_id: int, mode: str, message: str) -> None:
        if request_id != self._request_id or mode != self.MODE_NAME or self._closed:
            return
        self._request_id = 0
        self._stop_progress()
        self.retry_button.show()
        self.status_title.setText("识别未完成")
        self.status_detail.setText(message)
        self.status_label.setText("识别失败")
        self.stack.setCurrentWidget(self.status_page)
        self.failed.emit(message)

    def apply_outcome(self, outcome: object) -> None:
        raise NotImplementedError

    def close_for_shutdown(self) -> None:
        self.close()

    def closeEvent(self, event) -> None:
        if not self._closed:
            self._closed = True
            if self._runner is not None:
                self._runner.shutdown()
                self._runner = None
            self.closed.emit(self)
        super().closeEvent(event)


class TableRecognitionWindow(_BaseRecognitionWindow):
    """Editable spreadsheet dialog aligned with `PixTableRecDialog` (`0x14030ada0`)."""

    MODE_NAME = "table"
    WINDOW_TITLE = "PixPin 表格识别"

    def __init__(
        self,
        image: QImage,
        settings: Settings,
        *,
        initial_outcome: TableRecognitionOutcome | None = None,
        **kwargs,
    ) -> None:
        super().__init__(image, settings, **kwargs)

        ed_layout = QVBoxLayout(self.editor_container)
        ed_layout.setContentsMargins(0, 0, 0, 0)
        self.table = QTableWidget(1, 1, self.editor_container)
        self.table.setStyleSheet(
            "QTableWidget { background:#ffffff; border:1px solid #e5e6eb; border-radius:6px; gridline-color:#e5e6eb; }"
            "QHeaderView::section { background:#f7f8fa; color:#4e5969; border:none; border-right:1px solid #e5e6eb; border-bottom:1px solid #e5e6eb; padding:4px; }"
        )
        self.table.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeMode.Interactive)
        self.table.horizontalHeader().setStretchLastSection(True)
        ed_layout.addWidget(self.table)

        self.add_row_btn = QPushButton("+ 行")
        self.add_row_btn.clicked.connect(lambda: self.table.insertRow(self.table.rowCount()))
        self.add_col_btn = QPushButton("+ 列")
        self.add_col_btn.clicked.connect(lambda: self.table.insertColumn(self.table.columnCount()))
        self.footer_row.addWidget(self.add_row_btn)
        self.footer_row.addWidget(self.add_col_btn)
        self.footer_row.addStretch()

        self.copy_md_button = QPushButton("复制 Markdown")
        self.copy_md_button.clicked.connect(self.copy_markdown)
        self.footer_row.addWidget(self.copy_md_button)

        self.export_csv_button = QPushButton("导出 CSV")
        self.export_csv_button.setToolTip("CSV 不保留单元格样式，完整保留请使用「另存为 XLSX」")
        self.export_csv_button.clicked.connect(self.save_as_csv)
        self.footer_row.addWidget(self.export_csv_button)

        self.copy_table_button = QPushButton("复制表格")
        self.copy_table_button.clicked.connect(self.copy_table)
        self.footer_row.addWidget(self.copy_table_button)

        self.save_xlsx_button = QPushButton("另存为 XLSX")
        self.save_xlsx_button.setObjectName("primary")
        self.save_xlsx_button.clicked.connect(self.save_as_xlsx)
        self.footer_row.addWidget(self.save_xlsx_button)

        if initial_outcome is not None:
            self.apply_outcome(initial_outcome)

    def set_rows(self, rows: tuple[tuple[str, ...], ...] | list[list[str]]) -> None:
        r_count = max(1, len(rows))
        c_count = max(1, max((len(r) for r in rows), default=1))
        self.table.clear()
        self.table.setRowCount(r_count)
        self.table.setColumnCount(c_count)
        bold_font = QFont("Microsoft YaHei UI", 10)
        bold_font.setBold(True)
        for r_idx in range(r_count):
            row_data = rows[r_idx] if r_idx < len(rows) else ()
            for c_idx in range(c_count):
                val = row_data[c_idx] if c_idx < len(row_data) else ""
                item = QTableWidgetItem(val)
                if r_idx == 0 and r_count > 1:
                    item.setFont(bold_font)
                    item.setBackground(QColor("#f3f4f6"))
                self.table.setItem(r_idx, c_idx, item)
        self.table.resizeColumnsToContents()

    def current_rows(self) -> list[list[str]]:
        out: list[list[str]] = []
        for r in range(self.table.rowCount()):
            row_vals: list[str] = []
            for c in range(self.table.columnCount()):
                item = self.table.item(r, c)
                row_vals.append(item.text() if item is not None else "")
            out.append(row_vals)
        return out

    def apply_outcome(self, outcome: TableRecognitionOutcome) -> None:
        self.set_rows(outcome.rows)
        self.stack.setCurrentWidget(self.editor_container)
        self.status_label.setText(f"{outcome.row_count} 行 × {outcome.column_count} 列")
        self.engine_badge.setText(f"{outcome.engine_label} · {outcome.elapsed_ms:.0f} ms")

    def copy_table(self) -> str:
        rows = self.current_rows()
        tsv = format_table_tsv(rows)
        html_tbl = format_table_html(rows)
        mime = QMimeData()
        mime.setText(tsv)
        mime.setHtml(html_tbl)
        self.clipboard.setMimeData(mime)
        self.copied.emit(tsv)
        return tsv

    def copy_markdown(self) -> str:
        md = format_table_markdown(self.current_rows())
        self.clipboard.setText(md)
        self.copied.emit(md)
        return md

    def save_as_xlsx(self, target_path: str | Path | None = None) -> Path | None:
        dest = (
            Path(target_path)
            if target_path is not None
            else self._choose_save_path("另存为 Excel 工作簿", "PixPinTable.xlsx", "XLSX (*.xlsx)")
        )
        if dest is None:
            return None
        try:
            saved = export_table_to_xlsx(self.current_rows(), dest)
            self.exported.emit(saved)
            return saved
        except Exception as exc:
            self.failed.emit(f"导出 XLSX 失败：{exc}")
            return None

    def save_as_csv(self, target_path: str | Path | None = None) -> Path | None:
        from core.ai_toolbox import ensure_d_drive_path

        dest = (
            Path(target_path)
            if target_path is not None
            else self._choose_save_path("导出 CSV 表格", "PixPinTable.csv", "CSV (*.csv)")
        )
        if dest is None:
            return None
        try:
            valid_dest = ensure_d_drive_path(dest)
            valid_dest.write_text(format_table_csv(self.current_rows()), encoding="utf-8-sig")
            self.exported.emit(valid_dest)
            return valid_dest
        except Exception as exc:
            self.failed.emit(f"导出 CSV 失败：{exc}")
            return None


class DocumentRecognitionWindow(_BaseRecognitionWindow):
    """Structured Markdown & Word export dialog aligned with `PixMarkdownRecDialog` (`0x140323bb0`)."""

    MODE_NAME = "document"
    WINDOW_TITLE = "PixPin 文档识别"

    def __init__(
        self,
        image: QImage,
        settings: Settings,
        *,
        initial_outcome: DocumentRecognitionOutcome | None = None,
        **kwargs,
    ) -> None:
        super().__init__(image, settings, **kwargs)

        # Top toolbar actions (`Copy Markdown` + `Export` menu)
        self.copy_md_top_btn = QPushButton("复制 Markdown")
        self.copy_md_top_btn.clicked.connect(self.copy_markdown)
        self.toolbar_slot.addWidget(self.copy_md_top_btn)

        self.export_menu = QMenu(self)
        self.act_export_docx = self.export_menu.addAction(
            "导出 Word (.docx) — 保留排版并继续编辑", lambda: self.export_document("docx")
        )
        self.act_export_md = self.export_menu.addAction(
            "导出 Markdown (.md) — 保留 Markdown 源码", lambda: self.export_document("md")
        )
        self.act_export_tex = self.export_menu.addAction(
            "导出 LaTeX (.tex) — 用于公式与学术排版", lambda: self.export_document("tex")
        )
        self.act_export_pdf = self.export_menu.addAction(
            "导出 PDF (.pdf) — 便于阅读与分享", lambda: self.export_document("pdf")
        )

        self.export_btn = QPushButton("导出 ▾")
        self.export_btn.setMenu(self.export_menu)
        self.toolbar_slot.addWidget(self.export_btn)

        # Markdown / Preview mode toggle (`SingleSelect` in `0x140323bb0`)
        self.mode_md_btn = QPushButton("Markdown")
        self.mode_md_btn.setCheckable(True)
        self.mode_md_btn.setChecked(True)
        self.mode_preview_btn = QPushButton("预览")
        self.mode_preview_btn.setCheckable(True)
        self.view_group = QButtonGroup(self)
        self.view_group.setExclusive(True)
        self.view_group.addButton(self.mode_md_btn, 0)
        self.view_group.addButton(self.mode_preview_btn, 1)
        self.header_extra_slot.addSpacing(8)
        self.header_extra_slot.addWidget(self.mode_md_btn)
        self.header_extra_slot.addWidget(self.mode_preview_btn)

        ed_layout = QVBoxLayout(self.editor_container)
        ed_layout.setContentsMargins(0, 0, 0, 0)
        self.doc_views = QStackedWidget(self.editor_container)

        self.markdown_editor = QPlainTextEdit()
        self.markdown_editor.setStyleSheet(
            "QPlainTextEdit { background:#ffffff; border:1px solid #e5e6eb; border-radius:6px; padding:12px; font-family:'Microsoft YaHei UI',Consolas,sans-serif; font-size:13px; }"
        )
        self.doc_views.addWidget(self.markdown_editor)

        self.preview_browser = QTextBrowser()
        self.preview_browser.setOpenExternalLinks(False)
        self.preview_browser.setStyleSheet(
            "QTextBrowser { background:#ffffff; border:1px solid #e5e6eb; border-radius:6px; padding:14px; font-size:14px; }"
        )
        self.doc_views.addWidget(self.preview_browser)
        ed_layout.addWidget(self.doc_views)

        self.markdown_editor.textChanged.connect(self._sync_preview_if_visible)
        self.view_group.idClicked.connect(self.set_view_mode)

        self.footer_row.addStretch()
        self.export_docx_primary_btn = QPushButton("导出为 Word (.docx)")
        self.export_docx_primary_btn.setObjectName("primary")
        self.export_docx_primary_btn.clicked.connect(lambda: self.export_document("docx"))
        self.footer_row.addWidget(self.export_docx_primary_btn)

        if initial_outcome is not None:
            self.apply_outcome(initial_outcome)

    def markdown_text(self) -> str:
        return self.markdown_editor.toPlainText()

    def set_markdown_text(self, text: str) -> None:
        self.markdown_editor.setPlainText(text or "")
        self.preview_browser.setMarkdown(text or "")

    def set_view_mode(self, index: int) -> None:
        if index == 1:
            self.mode_preview_btn.setChecked(True)
            self.preview_browser.setMarkdown(self.markdown_text())
            self.doc_views.setCurrentWidget(self.preview_browser)
        else:
            self.mode_md_btn.setChecked(True)
            self.doc_views.setCurrentWidget(self.markdown_editor)

    def _sync_preview_if_visible(self) -> None:
        if self.doc_views.currentWidget() is self.preview_browser:
            self.preview_browser.setMarkdown(self.markdown_text())

    def apply_outcome(self, outcome: DocumentRecognitionOutcome) -> None:
        self.set_markdown_text(outcome.markdown)
        self.stack.setCurrentWidget(self.editor_container)
        self.status_label.setText(f"共 {len(outcome.blocks)} 个版面区块")
        self.engine_badge.setText(f"{outcome.engine_label} · {outcome.elapsed_ms:.0f} ms")

    def copy_markdown(self) -> str:
        md = self.markdown_text()
        self.clipboard.setText(md)
        self.copied.emit(md)
        return md

    def export_document(self, fmt: str, target_path: str | Path | None = None) -> Path | None:
        fmt_key = fmt.lower().lstrip(".")
        specs = {
            "docx": ("导出 Word 文档", "PixPinDocument.docx", "Word 文档 (*.docx)", export_document_to_docx),
            "md": ("导出 Markdown 源码", "PixPinDocument.md", "Markdown (*.md)", export_document_to_markdown),
            "tex": ("导出 LaTeX 源码", "PixPinDocument.tex", "LaTeX (*.tex)", export_document_to_latex),
            "pdf": ("导出 PDF 文档", "PixPinDocument.pdf", "PDF (*.pdf)", export_document_to_pdf),
        }
        if fmt_key not in specs:
            raise ValueError(f"不支持的文档导出格式：{fmt}")
        caption, default_name, flt, exporter = specs[fmt_key]
        dest = (
            Path(target_path)
            if target_path is not None
            else self._choose_save_path(caption, default_name, flt)
        )
        if dest is None:
            return None
        try:
            saved = exporter(self.markdown_text(), dest)
            self.exported.emit(saved)
            return saved
        except Exception as exc:
            self.failed.emit(f"导出 {fmt_key.upper()} 失败：{exc}")
            return None


class FormulaRecognitionWindow(_BaseRecognitionWindow):
    """Live formula preview & LaTeX/MathML/SVG/Word dialog aligned with `PinWindowLatex` (`0x1400ebd40`)."""

    pin_latex_requested = Signal(str)

    MODE_NAME = "formula"
    WINDOW_TITLE = "PixPin 公式识别"

    def __init__(
        self,
        image: QImage,
        settings: Settings,
        *,
        initial_outcome: FormulaRecognitionOutcome | None = None,
        **kwargs,
    ) -> None:
        super().__init__(image, settings, **kwargs)

        ed_layout = QVBoxLayout(self.editor_container)
        ed_layout.setContentsMargins(0, 0, 0, 0)
        ed_layout.setSpacing(8)

        preview_lbl = QLabel("渲染预览")
        preview_lbl.setStyleSheet("font-size:12px;color:#646a73;")
        ed_layout.addWidget(preview_lbl)

        self.formula_preview = QLabel()
        self.formula_preview.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.formula_preview.setMinimumHeight(110)
        self.formula_preview.setStyleSheet(
            "QLabel { background:#ffffff; border:1px solid #dbeafe; border-radius:6px; padding:10px; }"
        )
        ed_layout.addWidget(self.formula_preview)

        code_lbl = QLabel("LaTeX 公式源码（可编辑）")
        code_lbl.setStyleSheet("font-size:12px;color:#646a73;")
        ed_layout.addWidget(code_lbl)

        self.latex_editor = QPlainTextEdit()
        self.latex_editor.setStyleSheet(
            "QPlainTextEdit { background:#ffffff; border:1px solid #e5e6eb; border-radius:6px; padding:10px; font-family:Consolas,'Microsoft YaHei UI',monospace; font-size:13px; }"
        )
        self.latex_editor.textChanged.connect(self._refresh_formula_preview)
        ed_layout.addWidget(self.latex_editor, 1)

        self.pin_button = QPushButton("贴到屏幕")
        self.pin_button.clicked.connect(self._emit_pin_formula)
        self.footer_row.addWidget(self.pin_button)

        self.save_svg_button = QPushButton("另存为 SVG")
        self.save_svg_button.clicked.connect(self.save_as_svg)
        self.footer_row.addWidget(self.save_svg_button)

        self.save_docx_button = QPushButton("导出 Word")
        self.save_docx_button.clicked.connect(self.save_as_docx)
        self.footer_row.addWidget(self.save_docx_button)

        self.footer_row.addStretch()

        self.copy_mathml_button = QPushButton("复制 MathML 公式")
        self.copy_mathml_button.setToolTip("可直接粘贴至 Microsoft Word 公式区")
        self.copy_mathml_button.clicked.connect(self.copy_mathml)
        self.footer_row.addWidget(self.copy_mathml_button)

        self.copy_block_button = QPushButton("复制 $$...$$")
        self.copy_block_button.clicked.connect(self.copy_wrapped_latex)
        self.footer_row.addWidget(self.copy_block_button)

        self.copy_latex_button = QPushButton("复制 LaTeX 代码")
        self.copy_latex_button.setObjectName("primary")
        self.copy_latex_button.clicked.connect(self.copy_latex)
        self.footer_row.addWidget(self.copy_latex_button)

        if initial_outcome is not None:
            self.apply_outcome(initial_outcome)

    def latex_code(self) -> str:
        return strip_latex_delimiters(self.latex_editor.toPlainText())

    def set_latex_code(self, code: str) -> None:
        self.latex_editor.setPlainText(strip_latex_delimiters(code or ""))
        self._refresh_formula_preview()

    def _refresh_formula_preview(self) -> None:
        code = self.latex_code()
        if not code:
            self.formula_preview.setPixmap(QPixmap())
            self.formula_preview.setText("请输入或识别 LaTeX 公式")
            return
        card_img = render_latex_pin_card(f"$${code}$$")
        self.formula_preview.setText("")
        self.formula_preview.setPixmap(QPixmap.fromImage(card_img))

    def apply_outcome(self, outcome: FormulaRecognitionOutcome) -> None:
        self.set_latex_code(outcome.latex)
        self.stack.setCurrentWidget(self.editor_container)
        self.status_label.setText("识别完成")
        self.engine_badge.setText(f"{outcome.engine_label} · {outcome.elapsed_ms:.0f} ms")

    def copy_latex(self) -> str:
        code = self.latex_code()
        self.clipboard.setText(code)
        self.copied.emit(code)
        return code

    def copy_wrapped_latex(self) -> str:
        wrapped = f"$${self.latex_code()}$$"
        self.clipboard.setText(wrapped)
        self.copied.emit(wrapped)
        return wrapped

    def copy_mathml(self) -> str:
        mml = latex_to_mathml(self.latex_code())
        mime = QMimeData()
        mime.setText(mml)
        mime.setData("application/mathml+xml", mml.encode("utf-8"))
        self.clipboard.setMimeData(mime)
        self.copied.emit(mml)
        return mml

    def _emit_pin_formula(self) -> None:
        code = self.latex_code()
        if code:
            self.pin_latex_requested.emit(f"$${code}$$")

    def save_as_svg(self, target_path: str | Path | None = None) -> Path | None:
        dest = (
            Path(target_path)
            if target_path is not None
            else self._choose_save_path("另存为 SVG 公式", "formula.svg", "SVG (*.svg)")
        )
        if dest is None:
            return None
        try:
            saved = export_formula_to_svg(self.latex_code(), dest)
            self.exported.emit(saved)
            return saved
        except Exception as exc:
            self.failed.emit(f"导出 SVG 失败：{exc}")
            return None

    def save_as_docx(self, target_path: str | Path | None = None) -> Path | None:
        dest = (
            Path(target_path)
            if target_path is not None
            else self._choose_save_path("导出 Word 公式文档", "formula.docx", "Word 文档 (*.docx)")
        )
        if dest is None:
            return None
        try:
            saved = export_formula_to_docx(self.latex_code(), dest)
            self.exported.emit(saved)
            return saved
        except Exception as exc:
            self.failed.emit(f"导出 Word 失败：{exc}")
            return None
