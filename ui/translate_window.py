"""Floating screenshot translation, with isolated asynchronous request lifetime."""
from __future__ import annotations

from dataclasses import replace

from PySide6.QtCore import Qt, QTimer, Signal, QSignalBlocker, Slot
from PySide6.QtGui import QPixmap
from PySide6.QtWidgets import (QApplication, QComboBox, QHBoxLayout, QLabel, QProgressBar,
                               QPushButton, QScrollArea, QStackedWidget, QTextBrowser, QVBoxLayout)

from core.translator import AsyncTranslateRunner, TARGET_LANGUAGES, LANGUAGE_NAMES
from ui.capture_toolbar import capture_icon_button
from ui.glass import GlassDialog
from ui.translation_rendering import bilingual_html, render_translation_image


class TranslateWindow(GlassDialog):
    pin_requested = Signal(object)
    settings_requested = Signal()
    closed = Signal(object)

    def __init__(self, image, settings, parent=None, *, auto_start=True):
        super().__init__(parent, settings.glass_effect)
        self.image = image.copy()
        self.settings = replace(settings)
        self.outcome = None
        self.cached_ocr = None
        self._request_id = None
        self._closing = False
        self._busy = False
        self._runner = None
        self._partial = None
        self._preview_timer = QTimer(self)
        self._preview_timer.setSingleShot(True)
        self._preview_timer.setInterval(32)
        self._preview_timer.timeout.connect(self.render_result)
        self.setWindowTitle("PixelPin · 截图翻译")
        self.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        self.setWindowFlag(Qt.WindowType.WindowStaysOnTopHint, settings.translate_topmost)
        self.resize(850, 620)
        self.setMinimumSize(680, 420)
        root = QVBoxLayout(self)
        root.setContentsMargins(20, 18, 20, 18)
        heading = QLabel("截图翻译")
        heading.setStyleSheet("font-size:22px; font-weight:600;")
        root.addWidget(heading)
        controls = QHBoxLayout()
        self.engine = QComboBox()
        for label, value in (
            ("本地 Ollama", "local"), ("有道图片翻译", "youdao"),
            ("百度图片翻译", "baidu"), ("自有 AI 接口", "ai"),
        ):
            self.engine.addItem(label, value)
        self.engine.setCurrentIndex(self.engine.findData(settings.translate_provider))
        self.engine.setAccessibleName("翻译引擎")
        self.target = QComboBox()
        for value, label in TARGET_LANGUAGES:
            self.target.addItem(label, value)
        self.target.setCurrentIndex(self.target.findData(settings.translate_target_lang))
        self.target.setAccessibleName("目标语言")
        self.mode = QComboBox()
        self.mode.addItem("原图覆盖", "overlay")
        self.mode.addItem("双语对照", "bilingual")
        self.mode.setCurrentIndex(self.mode.findData(settings.translate_display_mode))
        self.mode.setAccessibleName("译文显示方式")
        for widget in (self.engine, self.target, self.mode):
            controls.addWidget(widget)
        self.retry_button = capture_icon_button("refresh", "重新翻译")
        self.retry_button.clicked.connect(self.start_translation)
        controls.addWidget(self.retry_button)
        root.addLayout(controls)
        self.status = QLabel("准备翻译")
        self.status.setTextFormat(Qt.TextFormat.PlainText)
        self.status.setWordWrap(True)
        root.addWidget(self.status)
        self.progress = QProgressBar()
        self.progress.setRange(0, 0)
        self.progress.setFixedHeight(3)
        self.progress.hide()
        root.addWidget(self.progress)
        self.views = QStackedWidget()
        self.preview = QLabel()
        self.preview.setAlignment(Qt.AlignmentFlag.AlignTop | Qt.AlignmentFlag.AlignHCenter)
        self.preview.setPixmap(QPixmap.fromImage(self.image).scaledToWidth(
            min(760, self.image.width()), Qt.TransformationMode.SmoothTransformation))
        scroll = QScrollArea()
        scroll.setWidget(self.preview)
        scroll.setWidgetResizable(True)
        self.views.addWidget(scroll)
        self.bilingual = QTextBrowser()
        self.bilingual.setOpenExternalLinks(False)
        self.views.addWidget(self.bilingual)
        root.addWidget(self.views, 1)
        footer = QHBoxLayout()
        config = QPushButton("翻译设置")
        config.clicked.connect(self.settings_requested)
        footer.addWidget(config)
        footer.addStretch()
        self.copy_button = capture_icon_button("copy", "复制译文")
        self.copy_button.clicked.connect(self.copy_translation)
        self.pin_button = capture_icon_button("pin", "转为桌面贴图")
        self.pin_button.clicked.connect(self.pin_translation)
        footer.addWidget(self.copy_button)
        footer.addWidget(self.pin_button)
        self.copy_button.setEnabled(False)
        self.pin_button.setEnabled(False)
        root.addLayout(footer)
        self.engine.currentIndexChanged.connect(self.start_translation)
        self.target.currentIndexChanged.connect(self.start_translation)
        self.mode.currentIndexChanged.connect(self.render_result)
        if auto_start:
            QTimer.singleShot(0, self.start_translation)

    def set_busy(self, busy):
        self._busy = busy
        for control in (self.engine, self.target, self.retry_button):
            control.setEnabled(not busy)
        self.progress.setVisible(busy)
        self.copy_button.setEnabled(not busy and self.outcome is not None)
        self.pin_button.setEnabled(not busy and self.outcome is not None)

    @property
    def is_translating(self):
        return self._busy and not self._closing

    def start_translation(self, *args):
        if self._closing:
            return
        if self._runner is None:
            # The runner owns its lifetime until its thread stops, independently
            # of this deletable window.
            self._runner = AsyncTranslateRunner()
            self._runner.completed.connect(self.translation_completed)
            self._runner.failed.connect(self.translation_failed)
            if hasattr(self._runner, "progressed"):
                self._runner.progressed.connect(self.translation_progressed)
        self.settings = replace(self.settings, translate_provider=self.engine.currentData(),
                                translate_target_lang=self.target.currentData())
        self.outcome = None
        self._clear_progress()
        self._show_source_image()
        self.set_busy(True)
        self.status.setText("正在识别并翻译…")
        self._request_id = self._runner.start(self.image, self.settings, self.cached_ocr)

    @Slot(int, object, object)
    def translation_progressed(self, request_id, outcome, ocr_result):
        if self._closing or not self._busy or request_id != self._request_id:
            return
        self.cached_ocr = ocr_result
        self._partial = outcome
        if not self._preview_timer.isActive():
            self._preview_timer.start()

    def _clear_progress(self):
        self._preview_timer.stop()
        self._partial = None

    def translation_completed(self, request_id, outcome, ocr_result):
        if self._closing or request_id != self._request_id:
            return
        self._clear_progress()
        self.outcome = outcome
        if outcome.provider in ("ai", "local"):
            self.cached_ocr = ocr_result
        self.set_busy(False)
        self.status.setText(f"{outcome.engine_label} · {LANGUAGE_NAMES.get(outcome.target_lang, outcome.target_lang)}")
        self.render_result()

    def translation_failed(self, request_id, message):
        if self._closing or request_id != self._request_id:
            return
        self._clear_progress()
        self._show_source_image()
        self.set_busy(False)
        self.status.setText(message)

    def render_result(self, *args):
        outcome = self.outcome if self.outcome is not None else self._partial
        if outcome is None:
            return
        overlay = self.mode.currentData() == "overlay" and (outcome.has_boxes or outcome.rendered_image is not None)
        if overlay:
            image = render_translation_image(self.image, outcome, "overlay")
            self.preview.setPixmap(QPixmap.fromImage(image).scaledToWidth(
                min(760, image.width()), Qt.TransformationMode.SmoothTransformation))
            self.views.setCurrentIndex(0)
        else:
            self.bilingual.setHtml(bilingual_html(outcome))
            self.views.setCurrentIndex(1)
            if not self._busy and self.mode.currentData() == "overlay":
                self.status.setText("当前结果没有文字坐标，已显示双语对照。")

    def copy_translation(self):
        if self.outcome is not None:
            QApplication.clipboard().setText(self.outcome.translated_text)

    def pin_translation(self):
        if self.outcome is not None:
            self.pin_requested.emit(render_translation_image(self.image, self.outcome, self.mode.currentData()))

    def update_settings(self, settings):
        if self.settings.translate_source_lang != settings.translate_source_lang:
            self.cached_ocr = None
        self.settings = replace(settings)
        blockers = [QSignalBlocker(control) for control in (self.engine, self.target, self.mode)]
        self.engine.setCurrentIndex(self.engine.findData(settings.translate_provider))
        self.target.setCurrentIndex(self.target.findData(settings.translate_target_lang))
        self.mode.setCurrentIndex(self.mode.findData(settings.translate_display_mode))
        del blockers
        self.effect = settings.glass_effect
        visible = self.isVisible()
        self.setWindowFlag(Qt.WindowType.WindowStaysOnTopHint, settings.translate_topmost)
        if visible:
            self.show()
        self._request_id = None
        self.outcome = None
        self._clear_progress()
        if self._runner is not None and hasattr(self._runner, "cancel"):
            self._runner.cancel()
        self.set_busy(False)
        self._show_source_image()
        self.status.setText("设置已更新，请点击重新翻译。")
        self.update()

    def _show_source_image(self):
        self.preview.setPixmap(QPixmap.fromImage(self.image).scaledToWidth(
            min(760, self.image.width()), Qt.TransformationMode.SmoothTransformation))
        self.views.setCurrentIndex(0)

    def reject(self):
        self.close()

    def closeEvent(self, event):
        if not self._closing:
            self._closing = True
            self._request_id = None
            self._clear_progress()
            if self._runner is not None:
                self._runner.shutdown(wait=False)
            self.closed.emit(self)
        event.accept()
