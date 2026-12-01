"""Save profile controls built independently from the bounded layout specification."""
from pathlib import Path
from PySide6.QtCore import QUrl
from PySide6.QtGui import QDesktopServices
from PySide6.QtWidgets import (QWidget,QGridLayout,QHBoxLayout,QLabel,QLineEdit,
                               QComboBox,QPushButton,QSpinBox,QFileDialog)
from core.save_paths import (
    DEFAULT_IMAGE_TEMPLATE,
    DEFAULT_RECORDING_TEMPLATE,
    IMAGE_TEMPLATE_SUFFIXES,
    RECORDING_SUFFIXES,
    formatted_output_path,
)
from ui.settings_layout import SettingsCheckBox
from ui.settings_flags import SettingsFlagsCombo
from ui.suffix_line_edit import SuffixLineEdit,replace_template_suffix

CAPTURE_CLICK_CHOICES=(('无动作',16),('复制',1),('快速保存',7),('保存',6),('贴图',2),('识别并复制',5),('关闭',9))
AUTO_SAVE_TYPES=(('复制',1),('贴图',2),('文字识别',4),('翻译',8),('保存',16),('长截图',32),('截图',64))


class SaveSettingsSection(QWidget):
    def __init__(self,kind,settings,root_getter,parent=None):
        super().__init__(parent)
        self.kind=kind
        self.root_getter=root_getter
        self.controls={}
        self.grid=QGridLayout(self)
        self.grid.setContentsMargins(0,0,0,0)
        self.grid.setHorizontalSpacing(12)
        self.grid.setVerticalSpacing(12)
        self.grid.setColumnStretch(1,1)
        self._row=0
        if kind=='quick':
            notify=SettingsCheckBox('显示通知')
            notify.setChecked(settings.save_quick_notification)
            self.controls['save_quick_notification']=notify
            action=QComboBox()
            for text,code in (('定位文件',0),('复制文件',1),('复制路径',2)):
                action.addItem(text,code)
            action.setCurrentIndex(settings.save_quick_notification_action)
            self.controls['save_quick_notification_action']=action
            notification_row=QWidget()
            notification_layout=QHBoxLayout(notification_row)
            notification_layout.setContentsMargins(0,0,0,0)
            notification_layout.addWidget(notify)
            notification_layout.addWidget(action)
            notification_layout.addStretch()
            self.grid.addWidget(notification_row,self._row,0,1,2)
            self._row+=1
            notify.toggled.connect(action.setEnabled)
            action.setEnabled(notify.isChecked())
        key=f'save_{kind}_template'
        is_recording=(kind=='quick_recording')
        self.template=SuffixLineEdit(
            getattr(settings,key),
            suffixes=RECORDING_SUFFIXES if is_recording else IMAGE_TEMPLATE_SUFFIXES,
        )
        self.template.setPlaceholderText(DEFAULT_IMAGE_TEMPLATE if kind=='manual' else '默认使用截图保存目录')
        self.template.setMaxLength(8192)
        self.add('文件名：' if kind=='manual' else '路径：',self.template,key)
        self.preview=QLineEdit()
        self.preview.setReadOnly(True)
        self.add('预览：',self.preview)
        if kind=='manual':
            self.add_check('记住上次使用的扩展名','save_remember_extension',settings)
        else:
            self.conflict=QComboBox()
            self.conflict.addItem('覆盖',0)
            self.conflict.addItem('添加数字后缀',1)
            self.conflict.setCurrentIndex(getattr(settings,f'save_{kind}_conflict'))
            self.controls[f'save_{kind}_conflict']=self.conflict
            buttons=QWidget()
            row=QHBoxLayout(buttons)
            row.setContentsMargins(0,0,0,0)
            conflict_label=QLabel('如果文件存在：')
            self.conflict._settings_label=conflict_label
            row.addWidget(conflict_label)
            row.addWidget(self.conflict)
            row.addStretch()
            self.open_button=QPushButton('打开文件夹')
            self.change_button=QPushButton('更改文件夹')
            row.addWidget(self.open_button)
            row.addWidget(self.change_button)
            self.grid.addWidget(buttons,self._row,0,1,2)
            self._row+=1
            self.open_button.clicked.connect(self.open_folder)
            self.change_button.clicked.connect(self.change_folder)
            if kind=='auto':
                flags=SettingsFlagsCombo(AUTO_SAVE_TYPES,settings.save_auto_types)
                self.controls['save_auto_types']=flags
                cleanup=SettingsCheckBox('自动清理早于')
                cleanup.setChecked(settings.save_auto_cleanup)
                self.controls['save_auto_cleanup']=cleanup
                days=QSpinBox()
                days.setRange(1,365)
                days.setValue(settings.save_auto_days)
                self.controls['save_auto_days']=days
                line=QWidget()
                row=QHBoxLayout(line)
                row.setContentsMargins(0,0,0,0)
                row.addWidget(cleanup)
                row.addWidget(days)
                row.addWidget(QLabel('天'))
                row.addStretch()
                row.addWidget(QLabel('保存类型：'))
                row.addWidget(flags)
                self.grid.addWidget(line,self._row,0,1,2)
                cleanup.toggled.connect(days.setEnabled)
                days.setEnabled(cleanup.isChecked())
        self.template.textChanged.connect(self.refresh_preview)
        self.template.suffixSelected.connect(self.choose_suffix)
        self.refresh_preview()

    def choose_suffix(self,suffix):
        is_recording=(self.kind=='quick_recording')
        default_tpl=DEFAULT_RECORDING_TEMPLATE if is_recording else DEFAULT_IMAGE_TEMPLATE
        allowed=RECORDING_SUFFIXES if is_recording else IMAGE_TEMPLATE_SUFFIXES
        text=self.template.text()
        if not text:
            text=default_tpl
            if self.kind!='manual':
                folder=Path(self.root_getter())
                if self.kind=='auto':
                    folder=folder/'PixelPinAutoSave'
                text=str(folder/text)
        self.template.setText(replace_template_suffix(text,suffix,allowed_suffixes=allowed))
        self.template.editingFinished.emit()

    def add(self,label,control,key=None):
        title=QLabel(label)
        control._settings_label=title
        self.grid.addWidget(title,self._row,0)
        self.grid.addWidget(control,self._row,1)
        self._row+=1
        if key:
            self.controls[key]=control

    def add_check(self,label,key,settings):
        control=SettingsCheckBox(label)
        control.setChecked(getattr(settings,key))
        self.controls[key]=control
        self.grid.addWidget(control,self._row,0,1,2)
        self._row+=1
        return control

    def resolved_path(self):
        root=Path(self.root_getter())
        if self.kind=='auto':
            root=root/'PixelPinAutoSave'
        if self.kind=='quick_recording':
            return formatted_output_path(
                self.template.text(),
                root,
                manual=False,
                default_template=DEFAULT_RECORDING_TEMPLATE,
                default_ext='mp4',
            )
        return formatted_output_path(self.template.text(),root,manual=self.kind=='manual')

    def refresh_preview(self,*_):
        try:
            target=self.resolved_path()
            self.preview.setText(target.name if self.kind=='manual' else str(target))
            self.preview.setToolTip(str(target))
            self.preview.setStyleSheet('')
            valid=True
        except (ValueError,OSError) as exc:
            self.preview.setText(str(exc))
            self.preview.setToolTip(str(exc))
            self.preview.setStyleSheet('color:#d84a2f;')
            valid=False
        if hasattr(self,'open_button'):
            self.open_button.setEnabled(valid and target.parent.is_dir())

    def open_folder(self):
        try:
            target=self.resolved_path().parent
        except (ValueError,OSError):
            return
        if target.is_dir():
            QDesktopServices.openUrl(QUrl.fromLocalFile(str(target)))

    def change_folder(self):
        try:
            initial=self.resolved_path().parent
        except (ValueError,OSError):
            initial=Path(self.root_getter())
        directory=QFileDialog.getExistingDirectory(self,'更改文件夹',str(initial),
                    QFileDialog.Option.DontUseNativeDialog|QFileDialog.Option.ShowDirsOnly)
        if not directory:
            return
        from utils.storage_policy import require_storage_path
        try:
            folder=require_storage_path(directory,'保存目录')
        except ValueError as exc:
            self.preview.setText(str(exc))
            return
        default_tpl=DEFAULT_RECORDING_TEMPLATE if self.kind=='quick_recording' else DEFAULT_IMAGE_TEMPLATE
        pattern=self.template.text().replace('\\','/').rsplit('/',1)[-1] or default_tpl
        self.template.setText(str(folder/pattern))
        self.template.editingFinished.emit()

    def refresh_dependencies(self):
        if self.kind=='quick':
            self.controls['save_quick_notification_action'].setEnabled(self.controls['save_quick_notification'].isChecked())
        elif self.kind=='auto':
            self.controls['save_auto_days'].setEnabled(self.controls['save_auto_cleanup'].isChecked())
        self.refresh_preview()
