"""Independent compact flags selector with a persistent checkable popup."""
import time
from PySide6.QtCore import QEvent,Qt,QSize,Signal,QSignalBlocker
from PySide6.QtGui import QCursor
from PySide6.QtWidgets import QComboBox,QListWidget,QListWidgetItem,QHBoxLayout,QWidget
from ui.settings_layout import SettingsFlags,SettingsCheckBox


class _FlagsCombo(QComboBox):
    def __init__(self,owner):
        super().__init__(owner)
        self.owner=owner
        self.closed_at=float('-inf')
        self.setProperty('settingsInternalControl',True)
        self.setEditable(True)
        self.lineEdit().setReadOnly(True)
        self.lineEdit().setProperty('settingsInternalControl',True)
        self.lineEdit().installEventFilter(self)
        self.list=QListWidget(self)
        self.list.installEventFilter(self)
        self.setMinimumContentsLength(16)
        self.activated.connect(owner.toggle_row)

    def attach_list_view(self):
        self.setModel(self.list.model())
        self.setView(self.list)

    def eventFilter(self,watched,event):
        if watched is self.lineEdit() and event.type()==QEvent.Type.MouseButtonRelease:
            if not self.view().window().isVisible() and time.monotonic()-self.closed_at>=.5:
                self.showPopup()
        elif watched is self.list and event.type()==QEvent.Type.KeyPress:
            if event.key()==Qt.Key.Key_Escape:
                self.close_popup()
                return True
            if event.key()==Qt.Key.Key_Space:
                self.owner.toggle_row(self.list.currentRow())
                return True
        return super().eventFilter(watched,event)

    def showPopup(self):
        super().showPopup()
        self.owner.refresh_text()

    def hidePopup(self):
        popup=self.view().window()
        if popup.isVisible() and popup.geometry().contains(QCursor.pos()):
            return
        self.close_popup()

    def close_popup(self):
        visible=self.view().window().isVisible()
        super().hidePopup()
        if visible:
            self.closed_at=time.monotonic()
        self.owner.refresh_text()

    def wheelEvent(self,event):
        event.ignore()

    def keyPressEvent(self,event):
        if event.key()==Qt.Key.Key_Escape:
            self.close_popup()
            event.accept()
            return
        super().keyPressEvent(event)
        self.owner.refresh_text()


class SettingsFlagsCombo(SettingsFlags):
    valueChanged=Signal(int)

    def __init__(self,choices,value,parent=None):
        QWidget.__init__(self,parent)
        self.checks=[]
        self.combo=_FlagsCombo(self)
        layout=QHBoxLayout(self)
        layout.setContentsMargins(0,0,0,0)
        layout.addWidget(self.combo)
        self._loading=True
        self.combo.list.setUpdatesEnabled(False)
        for label,flag in choices:
            item=QListWidgetItem(self.combo.list)
            check=SettingsCheckBox(label)
            check.setProperty('settingsInternalControl',True)
            check.setChecked(bool(value & flag))
            item.setSizeHint(check.sizeHint()+QSize(12,8))
            self.combo.list.setItemWidget(item,check)
            self.checks.append((check,flag))
            check.toggled.connect(self.changed)
        self.combo.list.setUpdatesEnabled(True)
        self.combo.attach_list_view()
        self.combo.currentIndexChanged.connect(self.refresh_text)
        self._loading=False
        self.refresh_text()

    def refresh_text(self,*_):
        text=';'.join(check.text() for check,_ in self.checks if check.isChecked())
        with QSignalBlocker(self.combo.lineEdit()):
            self.combo.lineEdit().setText(text if len(text)<=16 else text[:16]+'...')
            self.combo.lineEdit().setCursorPosition(0)
        self.combo.lineEdit().setToolTip(text)
        self.combo.setToolTip(text)

    def changed(self,*_):
        self.refresh_text()
        if not self._loading:
            self.valueChanged.emit(self.value())

    def toggle_row(self,row):
        if 0<=row<len(self.checks):
            check,_=self.checks[row]
            check.setChecked(not check.isChecked())

    def setValue(self,value):
        super().setValue(value)
        self.refresh_text()

    def hideEvent(self,event):
        self.combo.close_popup()
        super().hideEvent(event)
