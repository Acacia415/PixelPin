"""The modern export window for screenshots and pinned images."""
from __future__ import annotations

from pathlib import Path

from PySide6.QtCore import QRect, QRectF, QSettings, QSignalBlocker, QSize, QTimer, Qt, Signal
from PySide6.QtGui import QColor, QCursor, QGuiApplication, QImage, QKeySequence, QPainter, QShortcut
from PySide6.QtWidgets import (
    QApplication, QCheckBox, QComboBox, QFormLayout, QHBoxLayout, QInputDialog, QLabel, QLineEdit,
    QMenu, QMessageBox, QPushButton, QScrollArea, QSlider, QSpinBox, QStackedWidget, QVBoxLayout, QWidget,
)
from shiboken6 import isValid

from core.image_export import TIFF_OUTPUT_DPI
from core.image_pdf import PdfOptions, render_pdf_page
from core.image_resize import ImageResizeState
from core.native_save_dialog import pick_save_directory, pick_save_path, validate_save_selection
from core.save_notifications import locate_saved_file
from core.save_paths import validate_filename
from core.save_preview import ExportOptions
from core.save_service import file_clipboard_data
from ui.glass import GlassCard, GlassDialog
from utils.settings import data_directory

FORMATS = ('webp', 'png', 'tiff', 'jpg', 'bmp', 'avif', 'pdf')
QUALITY_FORMATS = ('webp', 'jpg', 'avif')
_PREFERRED_SAVE_SIZE = QSize(1200, 800)


def _initial_save_geometry(available: QRect) -> QRect:
    size = _PREFERRED_SAVE_SIZE.boundedTo(available.size())
    return QRect(
        available.x() + (available.width() - size.width()) // 2,
        available.y() + (available.height() - size.height()) // 2,
        size.width(),
        size.height(),
    )


def _combo(items):
    control = QComboBox()
    for text, value in items:
        control.addItem(text, value)
    return control


def _button(text, callback):
    button = QPushButton(text)
    button.setAutoDefault(False)
    button.clicked.connect(callback)
    return button


def _folder(value):
    from utils.storage_policy import require_storage_path
    raw = value.strip().strip('"')
    if not raw:
        raise ValueError('请选择有效的保存目录')
    path = require_storage_path(raw, '保存目录', require_absolute=True)
    if not path.is_dir():
        raise ValueError('请选择已有的保存目录')
    return path


class _ImagePreview(QWidget):
    def __init__(self):
        super().__init__()
        self.image = QImage()
        self.setMinimumSize(170, 160)

    def set_image(self, image):
        self.image = image
        self.update()

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        painter.setPen(Qt.PenStyle.NoPen)
        painter.setBrush(QColor('#e7eef8'))
        painter.drawRoundedRect(QRectF(self.rect()), 12, 12)
        if not self.image.isNull():
            area = self.rect().adjusted(14, 14, -14, -14)
            size = self.image.size().scaled(area.size(), Qt.AspectRatioMode.KeepAspectRatio)
            target = QRectF(area.center().x()-size.width()/2, area.center().y()-size.height()/2,
                            size.width(), size.height())
            painter.fillRect(target, QColor('#ffffff'))
            painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
            painter.drawImage(target, self.image, QRectF(self.image.rect()))
        painter.end()


class ModernSaveDialog(GlassDialog):
    save_requested = Signal(object, object, bool)  # path, encoded bytes, overwrite approved
    quality_changed = Signal(int)

    def __init__(self, image, initial, format_name, settings, preview_service):
        super().__init__(effect=settings.glass_effect)
        self.setWindowTitle('导出图像')
        self.setStyleSheet(self.styleSheet() + """
            QPushButton#primary { min-width:62px; background:#236ac5; border-color:#236ac5; color:white; }
            QPushButton#primary:hover { background:#1d58a2; }
            QPushButton#primary:disabled { background:#e5ebf3; border-color:#e5ebf3; color:#687487; }
            QSlider::groove:horizontal:disabled { height:4px; border-radius:2px; background:#dce2eb; }
            QSlider::handle:horizontal:disabled { width:11px; margin:-4px 0; border-radius:5px; background:#b4bdcb; }
        """)
        self.source = QImage(image)
        self.preferences = QSettings(str(data_directory() / 'save-dialog.ini'), QSettings.Format.IniFormat, self)
        self.preferences.setFallbacksEnabled(False)
        try:
            directory = _folder(self.preferences.value('last_folder', str(initial.parent), type=str))
        except (ValueError, OSError):
            directory = initial.parent
        self.resize_state = ImageResizeState(image.width(), image.height(),
                                            locked=self.preferences.value('lock_aspect', False, type=bool))
        self.pixel_limit = max(image.width()*image.height(), settings.max_capture_pixels)
        self._write_exif = bool(getattr(settings, 'save_write_exif', False))
        self.preview_service = preview_service
        self.prepared = None
        self.target = None
        self.saved_path = None
        self.writing = False
        self._system_picker_open = False
        self._ticket = None
        self._obsolete = None
        self._previous_format = format_name
        self._options = None
        self._timer = QTimer(self, interval=90, singleShot=True)
        self._timer.timeout.connect(self._prepare)
        self._quality_timer = QTimer(self, interval=160, singleShot=True)
        self._quality_timer.timeout.connect(lambda: self.quality_changed.emit(self.quality.value()))
        self.directory = QLineEdit(str(directory))
        self.directory.setCursorPosition(0)
        self.filename = QLineEdit(initial.stem)
        self.format = _combo((name.upper(), name) for name in FORMATS)
        self.format.setCurrentIndex(self.format.findData(format_name))
        self.preview_mode = _combo((('原图', 0), ('导出预览 · F6', 1)))
        self.page = QSpinBox()
        self.page.setPrefix('第 ')
        self.page.setSuffix(' 页')
        self.page.hide()
        self.preview = _ImagePreview()
        self.preview_caption = QLabel()
        self.width_input, self.height_input = QSpinBox(), QSpinBox()
        self.units = _combo((('像素', False), ('百分比', True)))
        self.lock_aspect = QCheckBox('锁定比例')
        self.lock_aspect.setChecked(self.resize_state.locked)
        self.quality = QSlider(Qt.Orientation.Horizontal)
        self.quality.setRange(0, 100)
        self.quality.setValue(settings.save_quality)
        self.quality_value = QLabel()
        self.format_note = QLabel()
        self.format_note.setWordWrap(True)
        self.paper = _combo((('A4', 'a4'), ('A3', 'a3'), ('原始尺寸', 'original')))
        self.orientation = _combo((('纵向', 'portrait'), ('横向', 'landscape')))
        self.margins = _combo((('普通', 'normal'), ('无', 'none'), ('窄', 'narrow'),
                               ('适中', 'moderate'), ('宽', 'wide')))
        self.pagination = _combo((('单页', 'single'), ('多页', 'multiple')))
        self.path_status = QLabel()
        self.path_status.setWordWrap(True)
        self.status = QLabel()
        self.status.setWordWrap(True)
        self.save_button = _button('保存', self._confirm_and_save)
        self.save_button.setObjectName('primary')
        self.save_button.setDefault(True)
        self.system_button = _button('系统保存窗口…', self._system_save)
        self._build()
        self._connect()
        self._sync_size()
        self._refresh_path()
        self._format_changed()

    def _build(self):
        self.views = QStackedWidget()
        editor = QWidget()
        layout = QVBoxLayout(editor)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(12)
        title = QLabel('导出图像')
        title.setStyleSheet('font-size:21px;font-weight:600;')
        layout.addWidget(title)
        content = QHBoxLayout()
        content.setSpacing(14)
        preview_card = GlassCard(effect=self.effect)
        preview_area = QVBoxLayout(preview_card)
        header = QHBoxLayout()
        header.addWidget(QLabel('图像预览'))
        header.addStretch()
        header.addWidget(self.preview_mode)
        header.addWidget(self.page)
        preview_area.addLayout(header)
        preview_area.addWidget(self.preview, 1)
        preview_area.addWidget(self.preview_caption)
        content.addWidget(preview_card, 3)

        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        form_card = GlassCard(effect=self.effect)
        form = QVBoxLayout(form_card)
        form.setSpacing(10)
        form.addWidget(QLabel('保存位置'))
        path_row = QHBoxLayout()
        path_row.addWidget(self.directory, 1)
        path_row.addWidget(_button('浏览…', self._browse))
        path_row.addWidget(_button('标签', self._directory_tags))
        form.addLayout(path_row)
        form.addWidget(QLabel('文件名和格式'))
        name_row = QHBoxLayout()
        name_row.addWidget(self.filename, 1)
        name_row.addWidget(self.format)
        form.addLayout(name_row)
        form.addWidget(self.path_status)

        self.resize_controls = QWidget()
        resize_form = QFormLayout(self.resize_controls)
        resize_form.setContentsMargins(0, 0, 0, 0)
        resize_form.addRow('调整尺寸', self.units)
        dimensions = QHBoxLayout()
        self.width_input.setAccessibleName('宽度')
        self.height_input.setAccessibleName('高度')
        dimensions.addWidget(self.width_input)
        dimensions.addWidget(QLabel('×'))
        dimensions.addWidget(self.height_input)
        resize_form.addRow(dimensions)
        resize_actions = QHBoxLayout()
        resize_actions.addWidget(self.lock_aspect)
        resize_actions.addWidget(_button('恢复原尺寸', self._restore_size))
        resize_form.addRow(resize_actions)
        form.addWidget(self.resize_controls)

        self.quality_controls = QWidget()
        quality_row = QHBoxLayout(self.quality_controls)
        quality_row.setContentsMargins(0, 0, 0, 0)
        quality_row.addWidget(QLabel('质量'))
        quality_row.addWidget(self.quality, 1)
        quality_row.addWidget(self.quality_value)
        form.addWidget(self.quality_controls)
        form.addWidget(self.format_note)

        self.pdf_controls = QWidget()
        self.pdf_form = QFormLayout(self.pdf_controls)
        self.pdf_form.setContentsMargins(0, 0, 0, 0)
        for label, control in (('纸张', self.paper), ('方向', self.orientation),
                               ('页边距', self.margins), ('分页', self.pagination)):
            self.pdf_form.addRow(label, control)
        form.addWidget(self.pdf_controls)
        form.addStretch()
        scroll.setWidget(form_card)
        scroll.setMinimumWidth(330)
        content.addWidget(scroll, 2)
        layout.addLayout(content, 1)

        footer = QHBoxLayout()
        footer.addWidget(self.status, 1)
        footer.addWidget(self.system_button)
        footer.addWidget(self.save_button)
        layout.addLayout(footer)
        self.views.addWidget(editor)
        self.editor = editor

        done = GlassCard(effect=self.effect)
        done_layout = QVBoxLayout(done)
        done_layout.setContentsMargins(28, 24, 28, 24)
        done_layout.addStretch()
        done_title = QLabel('文件已保存')
        done_title.setStyleSheet('font-size:21px;font-weight:600;')
        done_layout.addWidget(done_title)
        self.saved_location = QLabel()
        self.saved_location.setWordWrap(True)
        self.saved_location.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        done_layout.addWidget(self.saved_location)
        actions = QHBoxLayout()
        actions.addWidget(_button('查看文件', self._reveal))
        actions.addWidget(_button('复制文件', lambda: self._copy(1)))
        actions.addWidget(_button('复制路径', lambda: self._copy(2)))
        actions.addStretch()
        done_layout.addLayout(actions)
        show_page = QCheckBox('保存后显示此页')
        show_page.setChecked(self.preferences.value('show_saved', True, type=bool))
        show_page.toggled.connect(lambda value: self._remember('show_saved', value))
        done_layout.addWidget(show_page)
        self.done_status = QLabel()
        done_layout.addWidget(self.done_status)
        self.done_button = _button('完成', self.accept)
        done_layout.addWidget(self.done_button, alignment=Qt.AlignmentFlag.AlignRight)
        done_layout.addStretch()
        self.views.addWidget(done)
        root = QVBoxLayout(self)
        root.setContentsMargins(20, 16, 20, 16)
        root.addWidget(self.views)
        self.setMinimumHeight(330)

    def _connect(self):
        self.directory.textChanged.connect(self._refresh_path)
        self.filename.textChanged.connect(self._refresh_path)
        self.format.currentIndexChanged.connect(self._format_changed)
        self.preview_mode.currentIndexChanged.connect(self._show_preview)
        self.page.valueChanged.connect(self._show_preview)
        self.width_input.valueChanged.connect(lambda value: self._edit_size(self.resize_state.set_width, value))
        self.height_input.valueChanged.connect(lambda value: self._edit_size(self.resize_state.set_height, value))
        self.units.currentIndexChanged.connect(
            lambda: self._edit_size(self.resize_state.set_percent, self.units.currentData()))
        self.lock_aspect.toggled.connect(self._lock_changed)
        self.quality.valueChanged.connect(self._quality_changed)
        self.paper.currentIndexChanged.connect(self._pdf_changed)
        for control in (self.orientation, self.margins, self.pagination):
            control.currentIndexChanged.connect(self._configure_export)
        self.preview_service.ready.connect(self._preview_ready)
        QShortcut(QKeySequence('F6'), self).activated.connect(self._toggle_preview)
        QShortcut(QKeySequence('Ctrl+W'), self).activated.connect(self.reject)

    def show_on_cursor_screen(self):
        screen = QGuiApplication.screenAt(QCursor.pos()) or QGuiApplication.primaryScreen()
        if screen is not None:
            self.setScreen(screen)
            frame = _initial_save_geometry(screen.availableGeometry())
            self.winId()
            self.resize(frame.marginsRemoved(self.windowHandle().frameMargins()).size())
            self.move(frame.topLeft())
        self.show()

    def _remember(self, key, value):
        self.preferences.setValue(key, value)

    def _refresh_path(self):
        self.target = None
        self.directory.setToolTip(self.directory.text())
        try:
            from utils.storage_policy import require_storage_path
            folder = _folder(self.directory.text())
            name = validate_filename(self.filename.text().strip())
            target = require_storage_path(folder / f'{name}.{self.format.currentData()}', '保存路径')
            if target.is_dir():
                raise ValueError('请选择有效的文件名')
            self.target = target
            self.path_status.setText('已有同名文件' if target.exists() else '')
        except (ValueError, OSError, RuntimeError) as exc:
            self.path_status.setText(str(exc))
        self.path_status.setVisible(bool(self.path_status.text()))
        self._refresh_actions()

    def _browse(self):
        try:
            try:
                directory = _folder(self.directory.text())
            except (ValueError, OSError):
                directory = data_directory()
            path = pick_save_directory(directory, owner=int(self.winId()))
            if path:
                self.directory.setText(str(path))
        except (ValueError, OSError, RuntimeError) as exc:
            self.path_status.setText(str(exc))
            self.path_status.show()

    def _directory_tags(self):
        tags = self.preferences.value('directory_tags', {}) or {}
        if not isinstance(tags, dict):
            tags = {}
        menu = QMenu(self)
        choose = {}
        for path, title in tags.items():
            action = menu.addAction(str(title))
            action.setToolTip(path)
            choose[action] = path
        if tags:
            menu.addSeparator()
        rename = menu.addAction('为当前目录添加或改名…')
        remove = menu.addAction('移除当前目录的标签')
        try:
            directory = str(_folder(self.directory.text()))
        except (ValueError, OSError, RuntimeError):
            directory = ''
        key = next((path for path in tags if path.casefold() == directory.casefold()), directory)
        rename.setEnabled(bool(directory))
        remove.setEnabled(key in tags)
        action = menu.exec(QCursor.pos())
        if action in choose:
            self.directory.setText(choose[action])
        elif action == rename:
            title, ok = QInputDialog.getText(self, '目录标签', '名称', text=tags.get(key, ''))
            if ok and title.strip():
                tags[key] = title.strip()
                self._remember('directory_tags', tags)
        elif action == remove:
            tags.pop(key, None)
            self._remember('directory_tags', tags)

    def _sync_size(self):
        for control, value in ((self.width_input, self.resize_state.width),
                               (self.height_input, self.resize_state.height)):
            with QSignalBlocker(control):
                control.setRange(1, self.resize_state.maximum)
                control.setSuffix('%' if self.resize_state.percent else '')
                control.setValue(value)

    def _edit_size(self, operation, value):
        operation(value)
        self._sync_size()
        self._configure_export()

    def _restore_size(self):
        self.resize_state.restore_original()
        self._sync_size()
        self._configure_export()

    def _lock_changed(self, locked):
        self.resize_state.set_locked(locked)
        self._remember('lock_aspect', locked)

    def _quality_changed(self, value):
        self._quality_timer.start()
        self._configure_export()

    def _format_changed(self):
        fmt = self.format.currentData()
        is_pdf = fmt == 'pdf'
        if is_pdf != (self._previous_format == 'pdf'):
            self.resize_state.restore_original()
            self._sync_size()
            with QSignalBlocker(self.pagination):
                self.pagination.setCurrentIndex(0)
        self._previous_format = fmt
        self.resize_controls.setVisible(not is_pdf)
        self.quality_controls.setVisible(not is_pdf)
        self.quality.setEnabled(fmt in QUALITY_FORMATS)
        self.pdf_controls.setVisible(is_pdf)
        self.preview_mode.setVisible(not is_pdf)
        self.page.hide()
        self._refresh_path()
        self._pdf_changed()

    def _pdf_changed(self):
        original = self.paper.currentData() == 'original'
        if original:
            for control, value in ((self.orientation, 'portrait'), (self.margins, 'none'),
                                   (self.pagination, 'single')):
                with QSignalBlocker(control):
                    control.setCurrentIndex(control.findData(value))
        self.orientation.setEnabled(not original)
        self.margins.setEnabled(not original)
        self.pdf_form.setRowVisible(self.pagination, False)
        self._configure_export()

    def _configure_export(self):
        fmt = self.format.currentData()
        self.quality_value.setText(str(self.quality.value()) if fmt in QUALITY_FORMATS else '—')
        width, height = self.resize_state.pixel_size()
        pdf = None
        if fmt == 'pdf':
            width, height = self.source.width(), self.source.height()
            pdf = PdfOptions(self.paper.currentData(), self.orientation.currentData(),
                             self.margins.currentData(), self.pagination.currentData())
        options = ExportOptions(
            fmt,
            width,
            height,
            self.quality.value() if fmt in QUALITY_FORMATS else 100,
            pdf,
            write_exif=self._write_exif,
        )
        if options == self._options:
            return
        self._options = options
        self.prepared = None
        self.page.hide()
        if self._obsolete:
            self._obsolete.set()
        self._timer.stop()
        if width*height > self.pixel_limit:
            self.status.setText(f'像素总数超过上限 {self.pixel_limit:,}')
        else:
            self._timer.start()
            self.status.setText('正在准备导出…')
        self._show_preview()
        self._refresh_actions()

    def _prepare(self):
        if self._ticket is None:
            self._ticket = object()
            self._obsolete = self.preview_service.submit(self._ticket, self.source, self._options)

    def _preview_ready(self, ticket, prepared, error):
        if ticket is not self._ticket:
            return
        obsolete = self._obsolete.is_set()
        self._ticket = self._obsolete = None
        if obsolete:
            if self._options.width*self._options.height <= self.pixel_limit:
                self._timer.start()
            return
        self.prepared = prepared
        if prepared is None:
            self.status.setText(f'无法准备导出：{error}')
        else:
            self.status.setText(f'{len(prepared.payload):,} 字节')
        plan = prepared.pdf_plan if prepared else None
        self.pdf_form.setRowVisible(self.pagination, bool(plan and plan.can_paginate))
        page_count = len(plan.slices) if plan else 0
        with QSignalBlocker(self.page):
            self.page.setRange(1, max(1, page_count))
            self.page.setValue(1)
        self.page.setVisible(page_count > 1)
        self._show_preview()
        self._refresh_actions()

    def _toggle_preview(self):
        if not self.writing and self.saved_path is None and self.format.currentData() != 'pdf':
            self.preview_mode.setCurrentIndex(1-self.preview_mode.currentIndex())

    def _show_preview(self):
        fmt = self.format.currentData()
        prepared = self.prepared
        plan = prepared.pdf_plan if prepared else None
        if fmt == 'pdf':
            image = prepared.preview if plan else QImage()
            if plan and self.page.value() > 1:
                try:
                    image = render_pdf_page(self.source, plan, self.page.value()-1)
                except (ValueError, MemoryError) as exc:
                    image = QImage()
                    self.status.setText(f'无法显示此页：{exc}')
            caption = f'PDF · {len(plan.slices)} 页' if plan else 'PDF 页面预览'
        elif self.preview_mode.currentData() == 1:
            image = prepared.preview if prepared else QImage()
            width, height = self.resize_state.pixel_size()
            caption = f'导出 · {width} × {height}' if not image.isNull() else '暂无导出预览'
        else:
            image = self.source
            caption = f'原图 · {image.width()} × {image.height()}'
        self.preview.set_image(image)
        self.preview_caption.setText(caption)
        notes = []
        if fmt != 'pdf' and fmt not in QUALITY_FORMATS:
            notes.append(f'{fmt.upper()} 不支持质量调整')
        if fmt == "tiff":
            notes.append(f"分辨率 {TIFF_OUTPUT_DPI} DPI")
        if prepared and prepared.flattens_alpha:
            notes.append(f'{fmt.upper()} 不支持透明背景')
        self.format_note.setText('。'.join(notes))
        self.format_note.setVisible(bool(self.format_note.text()))

    def _refresh_actions(self):
        ready = (
            self.target is not None and self.prepared is not None
            and self.saved_path is None and not self.writing and not self._system_picker_open
        )
        self.save_button.setEnabled(ready)
        self.system_button.setEnabled(ready)

    def _confirm_and_save(self):
        if not self.save_button.isEnabled():
            return
        path = self.target
        existing = path.exists()
        if existing and not self.preferences.value('skip_overwrite', False, type=bool):
            box = QMessageBox(self)
            box.setWindowTitle('文件已存在')
            box.setText(f'要替换「{path.name}」吗？')
            box.setTextFormat(Qt.TextFormat.PlainText)
            cancel = box.addButton('取消', QMessageBox.ButtonRole.RejectRole)
            replace_file = box.addButton('替换', QMessageBox.ButtonRole.AcceptRole)
            box.setDefaultButton(cancel)
            skip = QCheckBox('以后直接替换')
            box.setCheckBox(skip)
            box.exec()
            if box.clickedButton() != replace_file:
                return
            if skip.isChecked():
                self._remember('skip_overwrite', True)
        self._begin_save(path, existing)

    def _system_save(self):
        if not self.system_button.isEnabled():
            return
        fmt = self.format.currentData()
        prepared = self.prepared
        self._system_picker_open = True
        self._refresh_actions()
        try:
            path, _ = pick_save_path(self.target, fmt, owner=int(self.winId()), formats=(fmt,))
            if not isValid(self) or not self._system_picker_open or not path:
                return
            if self.prepared is not prepared:
                self.status.setText("导出内容已更新，请重新选择保存位置。")
                return
            selected = validate_save_selection(path, (fmt,))
            self._begin_save(selected, selected.exists())
        except (ValueError, OSError, RuntimeError) as exc:
            if isValid(self) and self._system_picker_open:
                self.status.setText(f'无法使用系统保存窗口：{exc}')
        finally:
            if isValid(self):
                self._system_picker_open = False
                self._refresh_actions()

    def _begin_save(self, path, overwrite):
        self.writing = True
        self.editor.setEnabled(False)
        self.status.setText('正在保存…')
        self._refresh_actions()
        self.save_requested.emit(path, self.prepared.payload, overwrite)

    def save_failed(self, message):
        self.writing = False
        self.editor.setEnabled(True)
        self.status.setText(f'保存失败：{message}')
        self._refresh_path()

    def save_finished(self, path, *, exiting=False):
        self.writing = False
        self.saved_path = path
        self._remember('last_folder', str(path.parent))
        if exiting or not self.preferences.value('show_saved', True, type=bool):
            self.accept()
            return
        self.saved_location.setText(str(path))
        self.views.setCurrentIndex(1)
        self.done_button.setDefault(True)
        self.done_button.setFocus()

    def _reveal(self):
        try:
            locate_saved_file(self.saved_path)
        except (OSError, ValueError) as exc:
            self.done_status.setText(str(exc))

    def _copy(self, action):
        QApplication.clipboard().setMimeData(file_clipboard_data(self.saved_path, action))
        self.done_status.setText('已复制')

    def done(self, result):
        if self.writing:
            return
        self._system_picker_open = False
        self._timer.stop()
        if self._obsolete:
            self._obsolete.set()
        self._ticket = None
        if self._quality_timer.isActive():
            self._quality_timer.stop()
            self.quality_changed.emit(self.quality.value())
        self.preferences.sync()
        super().done(result)

    def closeEvent(self, event):
        if self.writing:
            event.ignore()
        else:
            super().closeEvent(event)

    def close_for_shutdown(self, *, force=False):
        if force:
            self.writing = False
        self.close()
