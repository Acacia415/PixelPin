"""System language button, cursor-positioned language menu, and local catalog dialog."""
from PySide6.QtCore import Signal, Qt
from PySide6.QtGui import QColor, QCursor
from PySide6.QtWidgets import (
    QDialog,
    QHBoxLayout,
    QHeaderView,
    QLabel,
    QMenu,
    QPushButton,
    QTableWidget,
    QTableWidgetItem,
    QVBoxLayout,
)

from core.ocr_backend import language_component_catalog
from core.ocr_languages import (
    FOLLOW_SOFTWARE,
    canonical_language_name,
    custom_ocr_models_dir,
    valid_ocr_language,
)
from core.ocr_runner import AsyncOcrRunner


class OcrLanguageCatalogDialog(QDialog):
    """Offline language package and local OCR component manager."""

    languageSelected = Signal(str)

    def __init__(self, current_value: str = FOLLOW_SOFTWARE, parent=None, *, catalog_loader=None):
        super().__init__(parent)
        self._current_value = current_value
        self._catalog_loader = catalog_loader or language_component_catalog
        self._entries = ()
        self.setWindowTitle('文字识别语言包管理')
        self.resize(620, 420)
        self.setStyleSheet(
            'QDialog { background: #F7F8FA; color: #202020; }'
            'QTableWidget { background: #FFFFFF; border: 1px solid #E2E5EC; border-radius: 6px; }'
            'QHeaderView::section { background: #F2F4F8; color: #404040; border: 0; padding: 6px; font-weight: 600; }'
        )

        layout = QVBoxLayout(self)
        layout.setContentsMargins(16, 14, 16, 14)
        layout.setSpacing(10)

        try:
            models_folder = str(custom_ocr_models_dir())
        except ValueError:
            from utils.storage_policy import default_data_directory
            models_folder = str(default_data_directory() / 'ocr_models')

        self.summary_label = QLabel()
        self.summary_label.setStyleSheet('font-size: 13px; font-weight: 600; color: #202020;')
        layout.addWidget(self.summary_label)

        self.dir_hint_label = QLabel(
            f'本地离线扩展模型目录：{models_folder}\n'
            '提示：默认内置简体中文与英文神经网络模型，并自动识别本机已安装的 Windows 语言包；'
            '亦可将离线 ONNX 语言包放入上述本地目录，全程无需联网或会员。'
        )
        self.dir_hint_label.setWordWrap(True)
        self.dir_hint_label.setStyleSheet('font-size: 12px; color: #666666;')
        layout.addWidget(self.dir_hint_label)

        self.table = QTableWidget(0, 4, self)
        self.table.setHorizontalHeaderLabels(('语言名称', '语言代码', '状态', '本地组件来源'))
        self.table.verticalHeader().setVisible(False)
        self.table.setSelectionBehavior(QTableWidget.SelectionBehavior.SelectRows)
        self.table.setSelectionMode(QTableWidget.SelectionMode.SingleSelection)
        self.table.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
        header = self.table.horizontalHeader()
        header.setSectionResizeMode(0, QHeaderView.ResizeMode.ResizeToContents)
        header.setSectionResizeMode(1, QHeaderView.ResizeMode.ResizeToContents)
        header.setSectionResizeMode(2, QHeaderView.ResizeMode.ResizeToContents)
        header.setSectionResizeMode(3, QHeaderView.ResizeMode.Stretch)
        self.table.itemSelectionChanged.connect(self._update_apply_button)
        layout.addWidget(self.table, 1)

        footer = QHBoxLayout()
        self.refresh_button = QPushButton('刷新状态')
        self.refresh_button.clicked.connect(self.refresh_catalog)
        self.use_default_button = QPushButton('跟随软件')
        self.use_default_button.clicked.connect(lambda: self._select_tag(FOLLOW_SOFTWARE))
        self.apply_selected_button = QPushButton('设为默认识别语言')
        self.apply_selected_button.setEnabled(False)
        self.apply_selected_button.clicked.connect(self._apply_current_row)
        self.close_button = QPushButton('关闭')
        self.close_button.clicked.connect(self.close)

        footer.addWidget(self.refresh_button)
        footer.addWidget(self.use_default_button)
        footer.addStretch()
        footer.addWidget(self.apply_selected_button)
        footer.addWidget(self.close_button)
        layout.addLayout(footer)

        self.refresh_catalog()

    @property
    def entries(self):
        return self._entries

    def refresh_catalog(self):
        self._entries = tuple(self._catalog_loader())
        installed_count = sum(1 for item in self._entries if item.installed)
        self.summary_label.setText(
            f'共登记 {len(self._entries)} 种标准识别语言，本地已就绪 {installed_count} 种'
        )
        self.table.setRowCount(len(self._entries))
        selected_row = -1
        for row, entry in enumerate(self._entries):
            status_text = '已就绪' if entry.installed else '未安装'
            cells = (
                QTableWidgetItem(entry.display_name),
                QTableWidgetItem(entry.tag),
                QTableWidgetItem(status_text),
                QTableWidgetItem(entry.detail),
            )
            cells[0].setData(Qt.ItemDataRole.UserRole, entry.tag)
            cells[2].setForeground(
                QColor('#1D7A46') if entry.installed else QColor('#999999')
            )
            for col, cell in enumerate(cells):
                self.table.setItem(row, col, cell)
            if entry.tag.casefold() == self._current_value.casefold():
                selected_row = row
        if selected_row >= 0:
            self.table.selectRow(selected_row)
        self._update_apply_button()

    def _update_apply_button(self):
        row = self.table.currentRow()
        if 0 <= row < len(self._entries):
            entry = self._entries[row]
            self.apply_selected_button.setEnabled(
                entry.installed and entry.tag.casefold() != self._current_value.casefold()
            )
        else:
            self.apply_selected_button.setEnabled(False)

    def _apply_current_row(self):
        row = self.table.currentRow()
        if 0 <= row < len(self._entries) and self._entries[row].installed:
            self._select_tag(self._entries[row].tag)

    def _select_tag(self, tag: str):
        self._current_value = tag
        self.languageSelected.emit(tag)
        self._update_apply_button()


class OcrLanguageButton(QPushButton):
    valueChanged = Signal(str)

    def __init__(self, value, parent=None, *, runner_factory=None, catalog_loader=None):
        super().__init__(parent)
        self._value = value
        self._languages = ()
        self._loaded = False
        self._loading = False
        self._error = ''
        self._closed = False
        self._menu = None
        self._catalog_dialog = None
        self._request = None
        self._runner = None
        self._runner_factory = runner_factory or AsyncOcrRunner
        self._catalog_loader = catalog_loader
        self.setFixedWidth(200)
        self.setAccessibleName('文字识别语言')
        self.clicked.connect(self.show_language_menu)
        self.refresh_label()

    def value(self):
        return self._value

    def setValue(self, value):
        if not valid_ocr_language(value):
            raise ValueError('文字识别语言无效')
        changed = self._value != value
        self._value = value
        self.refresh_label()
        if changed:
            self.valueChanged.emit(value)

    def refresh_label(self):
        names = {tag.casefold(): name for tag, name in self._languages}
        if self._value == FOLLOW_SOFTWARE:
            label = '跟随软件'
        else:
            label = names.get(self._value.casefold()) or canonical_language_name(
                self._value, self._value
            )
        if (
            self._loaded
            and self._value != FOLLOW_SOFTWARE
            and self._value.casefold() not in names
        ):
            label += '（未安装）'
        self.setText(label)
        self.setToolTip(label)

    def build_menu(self):
        menu = QMenu('语言', self)
        menu.setWindowFlag(Qt.WindowType.FramelessWindowHint, True)
        menu.setWindowFlag(Qt.WindowType.NoDropShadowWindowHint, True)
        menu.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground, True)
        self.populate_menu(menu)
        return menu

    def populate_menu(self, menu):
        menu.clear()
        choices = ((FOLLOW_SOFTWARE, '跟随软件'),) + self._languages
        for code, label in choices:
            action = menu.addAction(label)
            action.setProperty('LanguageCode', code)
            if code.casefold() == self._value.casefold():
                action.setCheckable(True)
                action.setChecked(True)
                action.setEnabled(False)
            action.triggered.connect(lambda checked=False, code=code: self.setValue(code))
        if not self._loaded:
            message = self._error or '正在读取识别语言…'
            menu.addSeparator()
            menu.addAction(message).setEnabled(False)
        elif not self._languages:
            menu.addSeparator()
            menu.addAction('未安装可用的本地 OCR 语言').setEnabled(False)
        if (
            self._loaded
            and self._value != FOLLOW_SOFTWARE
            and self._value.casefold() not in {tag.casefold() for tag, _ in self._languages}
        ):
            menu.addSeparator()
            missing_name = canonical_language_name(self._value, self._value)
            action = menu.addAction(f'{missing_name}（未安装）')
            action.setCheckable(True)
            action.setChecked(True)
            action.setEnabled(False)

    def open_catalog_dialog(self):
        if self._closed:
            return None
        if self._catalog_dialog is None:
            dialog = OcrLanguageCatalogDialog(
                self._value, self.window(), catalog_loader=self._catalog_loader
            )
            dialog.languageSelected.connect(self._on_catalog_language_selected)
            dialog.finished.connect(self._clear_catalog_dialog)
            self._catalog_dialog = dialog
        else:
            self._catalog_dialog.refresh_catalog()
        self._catalog_dialog.show()
        self._catalog_dialog.raise_()
        return self._catalog_dialog

    def _on_catalog_language_selected(self, tag: str):
        if self._catalog_dialog is not None:
            ready = tuple(
                (entry.tag, entry.display_name)
                for entry in self._catalog_dialog.entries
                if entry.installed
            )
            if ready:
                self._languages = ready
                self._loaded = True
        self.setValue(tag)

    def _clear_catalog_dialog(self, *_):
        if self._catalog_dialog is not None:
            self._catalog_dialog.deleteLater()
            self._catalog_dialog = None

    def show_language_menu(self):
        if self._closed:
            return
        if not self._loaded and not self._loading:
            self._loading = True
            self._error = ''
            if self._runner is None:
                runner = self._runner_factory()
                self._runner = runner
                runner.languages_ready.connect(self.languages_loaded)
                runner.failed.connect(self.languages_failed)
                self.destroyed.connect(lambda *_: runner.shutdown())
            self._request = self._runner.request_languages()
        self._menu = self.build_menu()
        menu = self._menu
        menu.aboutToHide.connect(lambda: self.menu_hidden(menu))
        menu.popup(QCursor.pos())

    def menu_hidden(self, menu):
        if self._menu is menu:
            self._menu = None
        menu.deleteLater()

    def languages_loaded(self, request, languages):
        if self._closed or request != self._request:
            return
        self._languages = tuple(
            (tag, name) for tag, name in languages if valid_ocr_language(tag)
        )
        self._loading = False
        self._loaded = True
        self.refresh_label()
        if self._menu is not None:
            self.populate_menu(self._menu)
            self._menu.adjustSize()

    def languages_failed(self, request, message):
        if self._closed or request != self._request:
            return
        self._loading = False
        self._error = message
        if self._menu is not None:
            self.populate_menu(self._menu)

    def shutdown(self, *_):
        if self._closed:
            return
        self._closed = True
        self._request = None
        if self._menu is not None:
            self._menu.close()
        if self._catalog_dialog is not None:
            self._catalog_dialog.close()
            self._catalog_dialog = None
        if self._runner is not None:
            self._runner.shutdown()
