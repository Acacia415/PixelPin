"""Clean-room WatermarkInputDialog (`0x1401b9360`) for editing multiline & `$...$` watermark templates."""
from __future__ import annotations

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QDialog,
    QHBoxLayout,
    QLabel,
    QMenu,
    QPlainTextEdit,
    QPushButton,
    QToolButton,
    QVBoxLayout,
    QWidget,
)

from core.watermark import WATERMARK_TIME_PRESETS, format_watermark_text
from ui.selection_info import _card_dialog_stylesheet


class WatermarkInputDialog(QDialog):
    """Frameless topmost card dialog for editing watermark text & `$...$` time macros (`0x1401b9360`)."""

    def __init__(self, initial_text: str = "", parent: QWidget | None = None) -> None:
        super().__init__(
            parent,
            Qt.WindowType.Dialog | Qt.WindowType.FramelessWindowHint | Qt.WindowType.WindowStaysOnTopHint,
        )
        self.setObjectName("watermarkInputDialog")
        self.setWindowTitle("水印内容")
        self.setFixedWidth(360)
        self.setStyleSheet(_card_dialog_stylesheet("watermarkInputDialog"))

        layout = QVBoxLayout(self)
        layout.setContentsMargins(16, 12, 16, 14)
        layout.setSpacing(10)

        header = QHBoxLayout()
        header.addSpacing(24)
        header.addWidget(QLabel("水印内容"), 1, Qt.AlignmentFlag.AlignCenter)
        close_btn = QPushButton("×")
        close_btn.setObjectName("closeEditor")
        close_btn.setFixedWidth(24)
        close_btn.clicked.connect(self.reject)
        header.addWidget(close_btn)
        layout.addLayout(header)

        self.editor = QPlainTextEdit(self)
        self.editor.setObjectName("watermarkPlainEditor")
        self.editor.setPlaceholderText("输入水印文字（支持多行及 $yyyy-MM-dd hh:mm:ss$ 时间变量）")
        self.editor.setFixedHeight(84)
        self.editor.setPlainText(initial_text or "")
        cursor = self.editor.textCursor()
        cursor.movePosition(cursor.MoveOperation.End)
        self.editor.setTextCursor(cursor)
        layout.addWidget(self.editor)

        self.preview_label = QLabel(self)
        self.preview_label.setStyleSheet("color: #606266; font-size: 11px;")
        self.preview_label.setWordWrap(True)
        layout.addWidget(self.preview_label)

        footer = QHBoxLayout()
        self.variable_button = QToolButton(self)
        self.variable_button.setText("插入时间变量 ▾")
        self.variable_button.setPopupMode(QToolButton.ToolButtonPopupMode.InstantPopup)
        var_menu = QMenu(self.variable_button)
        for label, token in WATERMARK_TIME_PRESETS:
            var_menu.addAction(label, lambda checked=False, val=token: self._insert_token(val))
        self.variable_button.setMenu(var_menu)
        footer.addWidget(self.variable_button)
        footer.addStretch(1)

        self.cancel_button = QPushButton("取消", self)
        self.cancel_button.clicked.connect(self.reject)
        self.ok_button = QPushButton("确定", self)
        self.ok_button.setObjectName("applySelection")
        self.ok_button.setDefault(True)
        self.ok_button.clicked.connect(self.accept)
        footer.addWidget(self.cancel_button)
        footer.addWidget(self.ok_button)
        layout.addLayout(footer)

        self.editor.textChanged.connect(self._refresh_preview)
        self._refresh_preview()

    def _insert_token(self, token: str) -> None:
        self.editor.insertPlainText(token)
        self.editor.setFocus()

    def _refresh_preview(self) -> None:
        raw = self.watermark_text()
        if not raw.strip():
            self.preview_label.setText("预览：（留空将移除当前画布水印）")
            return
        rendered = format_watermark_text(raw).replace("\n", " ↵ ")
        if len(rendered) > 46:
            rendered = rendered[:46] + "…"
        self.preview_label.setText(f"预览：{rendered}")

    def watermark_text(self) -> str:
        return self.editor.toPlainText()
