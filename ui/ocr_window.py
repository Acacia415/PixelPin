"""Local OCR confirmation with the surveyed image/editor structure and lifecycle.

See docs/research/ocr-copy-settings.md for evidence and remaining parity gaps.
"""
from __future__ import annotations

from dataclasses import replace

from PySide6.QtCore import QEvent, QObject, QPoint, QRunnable, Qt, Signal, QSignalBlocker, QThreadPool, QTimer
from PySide6.QtGui import QColor, QCursor, QDesktopServices, QImage, QKeySequence, QShortcut, QTextCursor, QTextDocument
from PySide6.QtWidgets import (QApplication, QComboBox, QFrame, QHBoxLayout, QLabel, QLineEdit,
    QPlainTextEdit, QProgressBar, QPushButton, QSizeGrip, QSplitter, QStackedWidget,
    QTextEdit, QVBoxLayout, QWidget)

from core.ocr_preferences import OcrConfirmFlag, OcrWindowPreferences
from core.ocr_runner import AsyncOcrRunner
from core.ocr_text import OcrTextAlignment, format_ocr_with_sources, selected_editor_text
from core.qrcode_detector import (
    QRCodeDetectMode, browser_url, detect_qrcodes_in_image, initial_qrcode_layer_enabled,
)
from core.ocr_languages import FOLLOW_SOFTWARE, resolve_ocr_language, resolve_ocr_language_for_settings
from ui.capture_toolbar import capture_icon_button
from ui.glass import GlassCard, GlassDialog, GLASS_STYLE
from ui.selection_info import Switch
from ui.settings_layout import SettingsCheckBox
from ui.ocr_image_view import OcrImageView


class _TitleBar(QWidget):
    def mousePressEvent(self, event):
        if event.button() == Qt.MouseButton.LeftButton and self.window().windowHandle():
            self.window().windowHandle().startSystemMove()
        super().mousePressEvent(event)

    def mouseDoubleClickEvent(self, event):
        if event.button() == Qt.MouseButton.LeftButton:
            window = self.window()
            window.showNormal() if window.isMaximized() else window.showMaximized()
            event.accept()


class _OptionsPopup(GlassCard):
    def __init__(self, owner, title, hint):
        super().__init__(owner,owner.effect)
        self.setWindowFlags(Qt.WindowType.Popup | Qt.WindowType.FramelessWindowHint)
        self.setStyleSheet(GLASS_STYLE)
        self.body = QVBoxLayout(self)
        self.body.setContentsMargins(16,14,16,14)
        self.body.setSpacing(12)
        heading = QLabel(title)
        heading.setStyleSheet('font-size:16px;font-weight:600;')
        self.body.addWidget(heading)
        description = QLabel(hint)
        description.setWordWrap(True)
        description.setMaximumWidth(320)
        description.setStyleSheet('color:#737373;font-size:12px;')
        self.body.addWidget(description)

    def add_choice(self, label, choices, value, callback):
        row = QHBoxLayout()
        row.addWidget(QLabel(label))
        row.addStretch()
        combo = QComboBox()
        for caption, data in choices:
            combo.addItem(caption,data)
        combo.setCurrentIndex(combo.findData(value))
        combo.currentIndexChanged.connect(lambda *_:callback(combo.currentData()))
        row.addWidget(combo)
        self.body.addLayout(row)
        return combo

    def add_check(self, label, checked, callback):
        check = SettingsCheckBox(label)
        check.setChecked(checked)
        check.toggled.connect(callback)
        self.body.addWidget(check)
        return check

    def open_at(self, anchor):
        self.adjustSize()
        point = anchor.mapToGlobal(QPoint(0,anchor.height()+4))
        screen = anchor.screen()
        if screen is not None:
            area = screen.availableGeometry()
            point.setX(max(area.left(),min(point.x(),area.right()-self.width()+1)))
            if point.y()+self.height()>area.bottom()+1:
                point.setY(max(area.top(),anchor.mapToGlobal(QPoint()).y()-self.height()-4))
        self.move(point)
        self.show()


class _QrScanSignals(QObject):
    completed = Signal(int, object, str)


class _QrScan(QRunnable):
    def __init__(self, request_id, image, detector):
        super().__init__()
        self.request_id = request_id
        self.image = QImage(image)
        self.detector = detector
        self.signals = _QrScanSignals()

    def run(self):
        try:
            result = tuple(self.detector(self.image))
        except Exception as exc:
            self.signals.completed.emit(self.request_id, (), str(exc))
        else:
            self.signals.completed.emit(self.request_id, result, "")


class OcrWindow(GlassDialog):
    closed = Signal(object)
    copied = Signal(str)
    failed = Signal(str)
    remove_spaces_changed = Signal(bool)
    result_updated = Signal(object)
    close_source_requested = Signal()

    def __init__(
        self,
        image,
        settings,
        *,
        clipboard=None,
        runner_factory=None,
        parent=None,
        confirm_flag=int(OcrConfirmFlag.SCREENSHOT),
        initial_text=None,
        cached_result=None,
        allow_close_source_pin=False,
        qrcode_detector=None,
        url_opener=None,
    ):
        super().__init__(parent, settings.glass_effect, dark=False)
        self.settings = replace(settings)
        self.preferences = OcrWindowPreferences.load(settings)
        self.confirm_flag = int(confirm_flag)
        self._initial_text = initial_text
        self._cached_result = cached_result
        self._allow_close_source_pin = bool(allow_close_source_pin)
        self._text_only_mode = initial_text is not None and (image is None or image.isNull())
        if image is None or image.isNull():
            placeholder = QImage(1, 1, QImage.Format.Format_ARGB32)
            placeholder.fill(0x00000000)
            self.image = placeholder
        else:
            self.image = image.copy()
        self.clipboard = clipboard if clipboard is not None else QApplication.instance().clipboard()
        self.direct_copy = not bool(settings.ocr_confirmation & self.confirm_flag)
        self.remove_spaces = settings.ocr_remove_spaces
        self.result = None
        self.state = 'idle'
        self._closing = False
        self._shutdown = False
        self._skip_close_copy = False
        self._direct_current = True
        self._publishing = False
        self._request_id = None
        self._starting_recognition = False
        self._runner_factory = runner_factory or AsyncOcrRunner
        self._runner = None
        self._alignment = OcrTextAlignment()
        self._known_alignments = {}
        self._link_update = False
        self._source_linked = False
        self._show_caret = False
        self._qrcode_detector = qrcode_detector or detect_qrcodes_in_image
        self._url_opener = url_opener or QDesktopServices.openUrl
        self._qr_job = None
        self._qr_request_id = 0
        self._qr_done = False
        self._reference = None
        self._has_source_image = image is not None and not image.isNull()
        self.clipboard.dataChanged.connect(self.clipboard_changed)
        self.setWindowTitle('PixelPin 文字识别')
        self.setWindowFlags(Qt.WindowType.Window | Qt.WindowType.FramelessWindowHint |
                            (Qt.WindowType.WindowStaysOnTopHint if self.preferences.topmost else Qt.WindowType.Widget))
        self.setMinimumSize(560,320)
        self.resize(900,520)
        root = QVBoxLayout(self)
        root.setContentsMargins(1,1,1,1)
        root.setSpacing(0)
        titlebar = _TitleBar(self)
        title = QHBoxLayout(titlebar)
        title.setContentsMargins(12,7,7,7)
        title.setSpacing(8)
        title.addWidget(QLabel('PixelPin 文字识别'))
        title.addStretch()
        self.layout_button = capture_icon_button("image_edit", '布局')
        self.options_button = capture_icon_button("more", '设置')
        self.show_original = SettingsCheckBox('显示原图')
        self.show_original.setChecked(self.preferences.show_original)
        for widget in (self.layout_button,self.options_button,self.show_original):
            title.addWidget(widget)
        self.topmost_button = capture_icon_button("pin", '置顶')
        self.topmost_button.setCheckable(True)
        self.topmost_button.setChecked(self.preferences.topmost)
        self.topmost_button.toggled.connect(self.set_topmost)
        title.addWidget(self.topmost_button)
        for text,tip,callback in (('−','最小化',self.showMinimized),('□','最大化/还原',self.toggle_maximized),('×','关闭',self.close)):
            button = QPushButton(text)
            button.setToolTip(tip)
            button.setFixedWidth(30)
            button.clicked.connect(callback)
            title.addWidget(button)
        root.addWidget(titlebar)
        self.splitter = QSplitter(Qt.Orientation.Horizontal)
        self.splitter.setChildrenCollapsible(False)
        self.source_pane = QWidget()
        source = QVBoxLayout(self.source_pane)
        source.setContentsMargins(12,10,6,10)
        source_heading = QHBoxLayout()
        source_heading.addWidget(QLabel('原始图像'))
        source_heading.addStretch()
        self.qr_button = capture_icon_button("qrcode", '识别二维码')
        self.qr_button.setVisible(self._has_source_image and settings.capture_qrcode_detect == QRCodeDetectMode.MANUAL)
        self.qr_button.clicked.connect(self._start_qr_scan)
        source_heading.addWidget(self.qr_button)
        source.addLayout(source_heading)
        self.original_image = OcrImageView(self.image)
        self.original_image.selection_changed.connect(self._image_selection_changed)
        self.original_image.position_clicked.connect(lambda index: self._link_image_indices((index,)))
        self.original_image.reference_requested.connect(self._show_reference)
        self.original_image.copy_requested.connect(self.copy_text)
        source.addWidget(self.original_image,1)
        source.addWidget(self._build_reference_card())
        self.splitter.addWidget(self.source_pane)
        right = QWidget()
        results = QVBoxLayout(right)
        results.setContentsMargins(8,10,12,10)
        heading = QHBoxLayout()
        heading.addWidget(QLabel('识别结果'))
        self.status_label = QLabel('正在识别文字')
        self.status_label.setStyleSheet('font-size:12px;color:#777;')
        heading.addStretch()
        heading.addWidget(self.status_label)
        self.find_button = capture_icon_button("find", '查找')
        self.find_button.clicked.connect(self.open_find)
        heading.addWidget(self.find_button)
        results.addLayout(heading)
        results.addWidget(self._build_find_bar())
        self.content = QStackedWidget()
        self.editor = QPlainTextEdit()
        self.editor.setFrameShape(QFrame.Shape.NoFrame)
        self.editor.setTabChangesFocus(True)
        self.editor.document().setDocumentMargin(0)
        self.editor.setAccessibleName('可编辑的识别结果')
        for surface in (self.editor,self.editor.viewport(),self.original_image):
            surface.installEventFilter(self)
        self.editor.textChanged.connect(self.refresh_copy)
        self.editor.selectionChanged.connect(self.refresh_copy)
        self.editor.document().contentsChange.connect(self._editor_offsets_changed)
        self.editor.textChanged.connect(self._editor_text_changed)
        self.editor.cursorPositionChanged.connect(self._editor_cursor_changed)
        self.editor.selectionChanged.connect(self._editor_cursor_changed)
        QShortcut(QKeySequence(QKeySequence.StandardKey.Find), self, activated=self.open_find)
        self.editor_box = QWidget()
        self.editor_box.setStyleSheet('background:white;border-radius:5px;')
        editor_layout = QVBoxLayout(self.editor_box)
        editor_layout.setContentsMargins(24,20,28,24)
        editor_layout.addWidget(self.editor)
        self.content.addWidget(self.editor_box)
        status_page = QWidget()
        status_body = QVBoxLayout(status_page)
        status_body.addStretch()
        self.status_title = QLabel('正在识别文字')
        self.status_title.setAlignment(Qt.AlignmentFlag.AlignCenter)
        self.status_title.setStyleSheet('font-size:18px;')
        status_body.addWidget(self.status_title)
        self.status_detail = QLabel('结果将自动显示，等待时可以查看原图。')
        self.status_detail.setWordWrap(True)
        self.status_detail.setAlignment(Qt.AlignmentFlag.AlignCenter)
        status_body.addWidget(self.status_detail)
        self.progress = QProgressBar()
        self.progress.setRange(0,0)
        self.progress.setTextVisible(False)
        self.progress.setFixedHeight(3)
        status_body.addWidget(self.progress)
        self.retry = capture_icon_button("refresh", '重新识别')
        self.retry.clicked.connect(self.start_recognition)
        status_body.addWidget(self.retry,0,Qt.AlignmentFlag.AlignCenter)
        status_body.addStretch()
        self.content.addWidget(status_page)
        results.addWidget(self.content,1)
        copy_row = QHBoxLayout()
        copy_row.addWidget(QLabel('可编辑'))
        copy_row.addStretch()
        self.copy_button = capture_icon_button("copy", '复制文本')
        self.copy_button.setObjectName('primary')
        self.copy_button.clicked.connect(self.copy_text)
        copy_row.addWidget(self.copy_button)
        results.addLayout(copy_row)
        self.splitter.addWidget(right)
        self.splitter.setStretchFactor(0,0)
        self.splitter.setStretchFactor(1,1)
        self.splitter.setSizes([360,520])
        root.addWidget(self.splitter,1)
        divider = QFrame()
        divider.setFixedHeight(1)
        divider.setStyleSheet('background:#e7e7e7;')
        root.addWidget(divider)
        footer = QHBoxLayout()
        footer.setContentsMargins(12,10,8,10)
        self.dont_ask = Switch('下次直接复制')
        footer.addWidget(self.dont_ask)
        footer.addWidget(QLabel('下次直接复制'))
        footer.addStretch()
        self._language_label = QLabel('识别语言')
        footer.addWidget(self._language_label)
        self.language = QComboBox()
        self.language.addItem('跟随软件','auto')
        if settings.ocr_language != FOLLOW_SOFTWARE:
            self.language.addItem(settings.ocr_language,settings.ocr_language)
            self.language.setCurrentIndex(1)
        self.language.currentIndexChanged.connect(self.start_recognition)
        footer.addWidget(self.language)
        footer.addWidget(QSizeGrip(self))
        root.addLayout(footer)
        self.layout_popup = _OptionsPopup(self,'文本布局','更改布局会从原始识别结果重新生成文本。')
        self.layout_choice = self.layout_popup.add_choice('段落',(('智能分段',0),('合并换行',1),('保留换行',2)),
            self.preferences.layout,lambda value:self.change_preference('layout',value,regenerate=True))
        self.space_check = self.layout_popup.add_check('移除空格',self.remove_spaces,self.change_remove_spaces)
        self.punctuation_choice = self.layout_popup.add_choice('标点',(('保持原样',0),('英文符号',1),('中文和日文符号',2)),
            self.preferences.punctuation,lambda value:self.change_preference('punctuation',value,regenerate=True))
        self.vertical_choice = self.layout_popup.add_choice('竖排方向',(('从右到左',0),('从左到右',1)),
            self.preferences.vertical_order,lambda value:self.change_preference('vertical_order',value,regenerate=True))
        self.font_choice = self.layout_popup.add_choice('文字大小',(('小',-1),('中',0),('大',1)),
            self.preferences.font_size,lambda value:self.change_preference('font_size',value))
        self.highlight_check = self.layout_popup.add_check('高亮选定文字',self.preferences.highlight_selection,
            lambda value:self.change_preference('highlight_selection',value))
        self.options_popup = _OptionsPopup(self,'复制与窗口','下次直接复制将跳过文字识别确认窗口。')
        for key,label in (('close_after_all','复制全部文本后关闭'),('close_after_selection','复制选定文本后关闭'),
                          ('copy_on_close','关闭窗口时复制文本')):
            self.options_popup.add_check(label,getattr(self.preferences,key),lambda value,key=key:self.change_preference(key,value))
        self.close_source_check = None
        if self._allow_close_source_pin:
            self.close_source_check = self.options_popup.add_check(
                '复制后关闭来源贴图',
                self.preferences.close_source_pin,
                lambda value: self.change_preference('close_source_pin', value),
            )
        self.layout_button.clicked.connect(lambda:self.layout_popup.open_at(self.layout_button))
        self.options_button.clicked.connect(lambda:self.options_popup.open_at(self.options_button))
        self.show_original.toggled.connect(self.toggle_original)
        if self._text_only_mode:
            self.source_pane.setVisible(False)
            self.show_original.hide()
            self._language_label.hide()
            self.language.hide()
            self.layout_button.hide()
        else:
            self.source_pane.setVisible(self.preferences.show_original)
        self.apply_font()
        if self._initial_text is not None:
            self.editor.setPlainText(self._initial_text)
            self.progress.hide()
            self.retry.hide()
            if self._initial_text.strip():
                self.state = 'ready'
                self.status_label.setText('识别完成')
                self.content.setCurrentIndex(0)
            else:
                self.state = 'empty'
                self.status_label.setText('未检测到文字')
                self.content.setCurrentIndex(1)
        elif self._cached_result is not None:
            self._apply_result(self._cached_result, emit_update=False)
        self.refresh_copy()
        self._position_on_current_screen()

    def _build_find_bar(self):
        self.find_bar = QWidget(self)
        row = QHBoxLayout(self.find_bar)
        row.setContentsMargins(0, 2, 0, 4)
        self.find_field = QLineEdit()
        self.find_field.setPlaceholderText('查找识别文本')
        self.find_field.setAccessibleName('查找识别文本')
        self.find_field.textChanged.connect(lambda: self.find_text(restart=True))
        self.find_field.returnPressed.connect(self.find_text)
        self.find_field.installEventFilter(self)
        previous = QPushButton('上一个')
        following = QPushButton('下一个')
        close = QPushButton('关闭查找')
        previous.clicked.connect(lambda: self.find_text(backward=True))
        following.clicked.connect(lambda: self.find_text())
        close.clicked.connect(self.close_find)
        row.addWidget(self.find_field, 1)
        for widget in (previous, following, close):
            row.addWidget(widget)
        self.find_feedback = QLabel()
        row.addWidget(self.find_feedback)
        self.find_bar.hide()
        return self.find_bar

    def open_find(self):
        if self.state != 'ready':
            return
        self.find_bar.show()
        self.find_field.setFocus(Qt.FocusReason.ShortcutFocusReason)
        self.find_field.selectAll()

    def close_find(self):
        self.find_bar.hide()
        self.editor.setFocus(Qt.FocusReason.ShortcutFocusReason)

    def find_text(self, *, backward=False, restart=False):
        query = self.find_field.text()
        self.find_feedback.clear()
        if not query or self.state != 'ready':
            return False
        document = self.editor.document()
        flags = QTextDocument.FindFlag.FindBackward if backward else QTextDocument.FindFlag(0)
        boundary = QTextCursor.MoveOperation.End if backward else QTextCursor.MoveOperation.Start
        cursor = self.editor.textCursor()
        if restart:
            cursor.movePosition(boundary)
        match = document.find(query, cursor, flags)
        if match.isNull():
            cursor.movePosition(boundary)
            match = document.find(query, cursor, flags)
        if match.isNull():
            self.find_feedback.setText('未找到')
            return False
        self.editor.setTextCursor(match)
        self.editor.ensureCursorVisible()
        self._editor_cursor_changed()
        return True

    def _build_reference_card(self):
        self.reference_card = GlassCard(self, self.effect, dark=False)
        rows = QVBoxLayout(self.reference_card)
        rows.setContentsMargins(9, 5, 9, 5)
        self.reference_text = QLabel()
        self.reference_text.setTextFormat(Qt.TextFormat.PlainText)
        self.reference_text.setWordWrap(True)
        rows.addWidget(self.reference_text)
        row = QHBoxLayout()
        self.reference_copy = QPushButton('复制内容')
        self.reference_open = QPushButton('打开链接')
        close = QPushButton('关闭')
        self.reference_copy.clicked.connect(self._copy_reference)
        self.reference_open.clicked.connect(self._open_reference)
        close.clicked.connect(self._clear_reference)
        for button in (self.reference_copy, self.reference_open, close):
            row.addWidget(button)
        row.addStretch()
        rows.addLayout(row)
        self.reference_card.hide()
        return self.reference_card

    def _show_reference(self, reference):
        self._reference = reference
        preview = reference.text.strip()
        self.reference_text.setText(preview if len(preview) <= 160 else f'{preview[:157]}…')
        self.reference_open.setVisible(not browser_url(reference.text).isEmpty())
        self.reference_card.show()

    def _clear_reference(self):
        self._reference = None
        self.reference_card.hide()

    def _copy_reference(self):
        if self._reference is not None:
            self._publish_text(self._reference.text)

    def _open_reference(self):
        if self._reference is not None:
            url = browser_url(self._reference.text)
            if not url.isEmpty() and not self._url_opener(url):
                self.status_label.setText('无法打开链接')

    def showEvent(self, event):
        super().showEvent(event)
        if initial_qrcode_layer_enabled(self.settings.capture_qrcode_detect) and not self.direct_copy:
            self._start_qr_scan()

    def _start_qr_scan(self):
        if self._closing or not self._has_source_image or self._qr_job is not None or self._qr_done:
            return
        if self.settings.capture_qrcode_detect == QRCodeDetectMode.DISABLE:
            return
        self._qr_request_id += 1
        job = _QrScan(self._qr_request_id, self.image, self._qrcode_detector)
        self._qr_job = job
        self.qr_button.setEnabled(False)
        self.qr_button.setText('识别中…')
        job.signals.completed.connect(self._qr_scan_completed, Qt.ConnectionType.QueuedConnection)
        QThreadPool.globalInstance().start(job)

    def _qr_scan_completed(self, request_id, result, error):
        if self._closing or request_id != self._qr_request_id:
            return
        self._qr_job = None
        self._qr_done = not bool(error)
        self.original_image.set_qrcodes(result)
        if error:
            self.qr_button.setText('重新识别二维码')
            self.qr_button.setEnabled(True)
        elif result:
            self.qr_button.setText(f'{len(result)} 个二维码')
            if self.settings.capture_qrcode_detect == QRCodeDetectMode.DIRECT_CONTENT:
                self._show_reference(result[0])
        else:
            self.qr_button.setText('未发现二维码')

    def _position_on_current_screen(self):
        screen = QApplication.screenAt(QCursor.pos()) or self.screen()
        if screen is not None:
            area = screen.availableGeometry()
            self.resize(min(self.width(),area.width()),min(self.height(),area.height()))
            self.move(area.center()-self.rect().center())

    def _ensure_runner(self):
        if self._runner is None:
            self._runner = self._runner_factory()
            self._runner.completed.connect(self.recognized)
            self._runner.failed.connect(self.recognition_failed)
        return self._runner

    def start_recognition(self, *_):
        if self._closing or self.state == 'loading':
            return
        self.state = 'loading'
        self.find_bar.hide()
        self._alignment = OcrTextAlignment()
        self._known_alignments.clear()
        self.original_image.set_result(None)
        self.content.setCurrentIndex(1)
        self.status_title.setText('正在识别文字')
        self.status_detail.setText('结果将自动显示，等待时可以查看原图。')
        self.status_label.setText('正在识别文字')
        self.progress.show()
        self.retry.hide()
        self.language.setEnabled(False)
        self.layout_button.setEnabled(False)
        self.refresh_copy()
        language=self.language.currentData()
        runner = self._ensure_runner()
        self._starting_recognition = True
        try:
            self._request_id = runner.start(
                self.image,
                resolve_ocr_language_for_settings(self.settings, FOLLOW_SOFTWARE)
                if language == 'auto'
                else language,
            )
        finally:
            self._starting_recognition = False

    def _apply_result(self, result, *, emit_update=True):
        self.result = result
        avail = getattr(result, 'available_languages', ())
        eng_lang = getattr(result, 'engine_language', '')
        eng_name = getattr(result, 'engine_name', '')
        with QSignalBlocker(self.language):
            for tag, name in avail:
                existing = next(
                    (
                        index
                        for index in range(self.language.count())
                        if self.language.itemData(index).casefold() == tag.casefold()
                    ),
                    -1,
                )
                if existing < 0:
                    self.language.addItem(name, tag)
                else:
                    self.language.setItemText(existing, name)
        if eng_lang or eng_name:
            self.language.setToolTip(f'当前识别语言：{eng_lang} · {eng_name}')
        self.language.setEnabled(True)
        self.regenerate(preserve_edit_undo=False)
        if emit_update:
            self.result_updated.emit(result)

    def recognized(self, request_id, result):
        if self._closing or (not self._starting_recognition and request_id != self._request_id):
            return
        self._request_id = request_id
        self._apply_result(result, emit_update=True)
        if self.direct_copy:
            if self.state == 'ready' and self._direct_current:
                self.copy_text()
            elif self.state != 'ready':
                self.failed.emit('未识别到文字。请检查图像是否清晰。')
            self._skip_close_copy = True
            self.close()

    def regenerate(self, *, preserve_edit_undo=True):
        if self.result is None or self._closing:
            return
        self._link_update = True
        try:
            self.original_image.set_result(self.result)
            formatted = format_ocr_with_sources(
                self.result, self.preferences.layout, self.preferences.punctuation,
                self.remove_spaces, vertical_order=self.preferences.vertical_order,
            )
            text = formatted.text
            if preserve_edit_undo and self.state == 'ready':
                previous = self.editor.toPlainText()
                self._remember_alignment(previous)
                if previous != text:
                    cursor = QTextCursor(self.editor.document())
                    cursor.beginEditBlock()
                    cursor.select(QTextCursor.SelectionType.Document)
                    cursor.insertText(text)
                    cursor.endEditBlock()
            else:
                self.editor.setPlainText(text)
            self._alignment = OcrTextAlignment.from_formatted(formatted, self.original_image.data)
            self._remember_alignment(self.editor.toPlainText())
            self._source_linked = self._show_caret = False
            self.editor.setTextCursor(QTextCursor(self.editor.document()))
            self.editor.setExtraSelections([])
        finally:
            self._link_update = False
        self.progress.hide()
        self.layout_button.setEnabled(True)
        if text.strip():
            self.state = 'ready'
            self.status_label.setText('识别完成')
            self.content.setCurrentIndex(0)
        else:
            self.state = 'empty'
            self.status_label.setText('未检测到文字')
            self.status_title.setText('未检测到文字')
            self.status_detail.setText('请检查图像是否清晰，或更改识别语言后重试。')
            self.content.setCurrentIndex(1)
            self.retry.show()
        self.refresh_copy()

    def recognition_failed(self, request_id, message):
        if self._closing or (not self._starting_recognition and request_id != self._request_id):
            return
        self._request_id = request_id
        self.state = 'failed'
        self.status_label.setText('识别失败')
        self.status_title.setText('文字识别未完成')
        self.status_detail.setText(message)
        self.progress.hide()
        self.retry.show()
        self.language.setEnabled(True)
        self.refresh_copy()
        if self.direct_copy:
            self.failed.emit(message)
            self._skip_close_copy = True
            self.close()

    def refresh_copy(self):
        self.find_button.setEnabled(self.state == 'ready')
        text,selected = self.selected_copy_text()
        self.copy_button.setText('复制选定文本' if selected else '复制文本')
        self.copy_button.setEnabled(self.state == 'ready' and bool(text))

    def copy_text(self, *_):
        if self.state != 'ready':
            return False
        text,selected = self.selected_copy_text()
        if not text:
            return False
        if not self._publish_text(text):
            return False
        if self._allow_close_source_pin and self.preferences.close_source_pin:
            self.close_source_requested.emit()
        close_after = self.preferences.close_after_selection if selected else self.preferences.close_after_all
        if close_after and not self._closing:
            self._skip_close_copy = True
            self.close()
        return True

    def _publish_text(self, text):
        try:
            self._publishing = True
            self.clipboard.setText(text)
            success = self.clipboard.text() == text
        except Exception:
            success = False
        finally:
            self._publishing = False
        if not success:
            self.status_label.setText('复制失败，请重试')
            self.failed.emit('未能复制文本，请重试。')
            return False
        self.status_label.setText('已复制')
        self.copied.emit(text)
        return True

    def selected_copy_text(self):
        if not self._text_only_mode and self.show_original.isChecked():
            text=self.original_image.selected_text()
            if text:
                return text,True
        return selected_editor_text(self.editor)

    def _remember_alignment(self, text):
        self._known_alignments.pop(text, None)
        self._known_alignments[text] = tuple(self._alignment.positions)
        if len(self._known_alignments) > 6:
            self._known_alignments.pop(next(iter(self._known_alignments)))

    def _editor_offsets_changed(self, position, removed, added):
        if not self._link_update:
            self._alignment.replace(position, removed, added)

    def _editor_text_changed(self):
        if self._link_update:
            return
        mapped = self._known_alignments.get(self.editor.toPlainText())
        if mapped is not None:
            self._alignment = OcrTextAlignment(mapped)
        self.sync_highlight()

    def _editor_cursor_changed(self):
        if self._link_update:
            return
        self._show_caret = True
        self._source_linked = False
        if self.original_image.selected_indices():
            self.original_image.clear_selection(notify=False)
        self.editor.setExtraSelections([])
        self.sync_highlight()
        self.refresh_copy()

    def _image_selection_changed(self):
        if self._link_update:
            return
        indices = self.original_image.selected_indices()
        if indices:
            self._link_image_indices(indices)
        elif self._source_linked:
            self._link_update = True
            try:
                cursor = self.editor.textCursor()
                cursor.clearSelection()
                self.editor.setTextCursor(cursor)
                self.editor.setExtraSelections([])
            finally:
                self._link_update = False
            self._source_linked = self._show_caret = False
            self.sync_highlight()
        self.refresh_copy()

    def _link_image_indices(self, indices):
        if self.state != 'ready':
            return
        ranges = self._alignment.editor_ranges(indices)
        if not ranges:
            return
        self._link_update = True
        try:
            first, last = ranges[0]
            cursor = self.editor.textCursor()
            cursor.setPosition(first)
            cursor.setPosition(last, QTextCursor.MoveMode.KeepAnchor)
            self.editor.setTextCursor(cursor)
            self.editor.ensureCursorVisible()
            highlights = []
            for first, last in ranges[1:]:
                extra = QTextEdit.ExtraSelection()
                extra.cursor = QTextCursor(self.editor.document())
                extra.cursor.setPosition(first)
                extra.cursor.setPosition(last, QTextCursor.MoveMode.KeepAnchor)
                extra.format.setBackground(QColor("#dbeaff"))
                highlights.append(extra)
            self.editor.setExtraSelections(highlights)
            self._source_linked = self._show_caret = True
        finally:
            self._link_update = False
        self.sync_highlight()
        self.refresh_copy()

    def sync_highlight(self):
        cursor = self.editor.textCursor()
        indices = ()
        if self.preferences.highlight_selection:
            indices = self._alignment.units_at(
                cursor.selectionStart(), cursor.selectionEnd(), caret=self._show_caret
            )
        self.original_image.set_highlight_indices(indices)

    def clipboard_changed(self):
        if not self._publishing:
            self._direct_current = False

    def invalidate_direct_copy(self):
        self._direct_current = False

    def change_preference(self,key,value,regenerate=False):
        setattr(self.preferences,key,value)
        self.save_preferences(key)
        if key == 'font_size':
            self.apply_font()
        if key == 'highlight_selection':
            self.sync_highlight()
        if regenerate:
            self.regenerate()

    def change_remove_spaces(self,value):
        self.remove_spaces = value
        self.remove_spaces_changed.emit(value)
        self.regenerate()

    def save_preferences(self,key):
        try:
            self.preferences.save((key,))
        except (OSError,ValueError) as exc:
            self.status_label.setText(f'偏好未保存：{exc}')

    def apply_font(self):
        font = self.editor.font()
        font.setFamily(self.settings.theme_font)
        font.setPixelSize(16+self.preferences.font_size*4)
        self.editor.setFont(font)
        self.editor.setStyleSheet('QPlainTextEdit {background:white;color:#202020;border:0;padding:0;'
                                 f'font-family:"{self.settings.theme_font}";font-size:{16+self.preferences.font_size*4}px;}}')

    def toggle_original(self,visible):
        self.source_pane.setVisible(visible)
        self.change_preference('show_original',visible)
        self.refresh_copy()

    def set_topmost(self,enabled):
        self.change_preference('topmost',enabled)
        visible = self.isVisible()
        self.setWindowFlag(Qt.WindowType.WindowStaysOnTopHint,enabled)
        if visible:
            self.show()

    def toggle_maximized(self):
        self.showNormal() if self.isMaximized() else self.showMaximized()

    def eventFilter(self,watched,event):
        if watched is self.find_field and event.type() == QEvent.Type.KeyPress and event.key() == Qt.Key.Key_Escape:
            self.close_find()
            return True
        if (event.type() == QEvent.Type.MouseButtonPress and hasattr(self, 'editor')
                and watched is self.editor.viewport()):
            self._editor_cursor_changed()
        if (event.type()==QEvent.Type.KeyPress and
            watched in (self.editor,self.editor.viewport(),self.original_image) and
            event.matches(QKeySequence.StandardKey.Copy)):
            self.copy_text()
            event.accept()
            return True
        return super().eventFilter(watched,event)

    def keyPressEvent(self,event):
        if event.matches(QKeySequence.StandardKey.Find):
            self.open_find()
            event.accept()
        elif event.key() == Qt.Key.Key_Escape and not self.find_bar.isHidden():
            self.close_find()
            event.accept()
        elif event.matches(QKeySequence.StandardKey.Copy):
            self.copy_text()
            event.accept()
        elif (event.key()==Qt.Key.Key_Escape or event.matches(QKeySequence.StandardKey.Close) or
              (event.key()==Qt.Key.Key_W and event.modifiers()==Qt.KeyboardModifier.ControlModifier)):
            self.close()
            event.accept()
        else:
            super().keyPressEvent(event)

    def reject(self):
        if self._closing:
            super().reject()
        else:
            self.close()

    def close_for_shutdown(self):
        self._shutdown = True
        self._skip_close_copy = True
        self.close()

    def closeEvent(self,event):
        if self._closing:
            super().closeEvent(event)
            return
        self._closing = True
        self._qr_request_id += 1
        if not self._skip_close_copy and self.preferences.copy_on_close:
            self.copy_text()
        self._request_id = None
        if self._runner is not None:
            self._runner.shutdown()
        self.clipboard.dataChanged.disconnect(self.clipboard_changed)
        self.layout_popup.close()
        self.options_popup.close()
        super().closeEvent(event)
        self.closed.emit(self)
