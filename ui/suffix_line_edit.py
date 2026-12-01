"""A standalone QLineEdit with its image format picker inside the right edge."""
from PySide6.QtCore import Qt,Signal,QSignalBlocker
from PySide6.QtGui import QColor,QPainter,QPen
from PySide6.QtWidgets import QLineEdit,QComboBox,QWidget,QStyle
from core.save_paths import replace_template_suffix

IMAGE_SUFFIXES=('.png','.tiff','.bmp','.jpg','.webp','.avif')


def template_suffix(text):
    basename=text.replace('\\','/').rsplit('/',1)[-1]
    dot=basename.rfind('.')
    return basename[dot:].lower() if 0<dot<len(basename)-1 else ''


class _Separator(QWidget):
    def paintEvent(self,event):
        painter=QPainter(self)
        painter.setPen(QPen(QColor(214,220,228,180),1))
        painter.drawLine(0,0,0,self.height()-1)
        painter.end()


class SuffixLineEdit(QLineEdit):
    suffixSelected=Signal(str)

    def __init__(self,text='',parent=None,*,suffixes=IMAGE_SUFFIXES):
        super().__init__(text,parent)
        self.selector=QComboBox(self)
        self.selector.setObjectName('imageFormatPicker')
        self.selector.setProperty('settingsInternalControl',True)
        self.selector.setCursor(Qt.CursorShape.ArrowCursor)
        self.selector.setFocusPolicy(Qt.FocusPolicy.NoFocus)
        self.selector.setFixedWidth(76)
        self.selector.addItems(tuple(suffixes))
        for index in range(self.selector.count()):
            self.selector.setItemData(index,Qt.AlignmentFlag.AlignCenter,Qt.ItemDataRole.TextAlignmentRole)
        self.selector.setStyleSheet('''QComboBox#imageFormatPicker {
            background-color:rgba(255,255,255,0); border-width:0; border-radius:0; padding:0 8px;
        } QComboBox#imageFormatPicker::drop-down {
            background-color:transparent; border-width:0; width:10px;
        }''')
        self.separator=_Separator(self)
        self.separator.setAttribute(Qt.WidgetAttribute.WA_TransparentForMouseEvents)
        self.selector.currentIndexChanged.connect(self._selected)
        self.textChanged.connect(self.sync_suffix)
        self.sync_suffix()
        self.update_selector_geometry()

    def sync_suffix(self,*_):
        with QSignalBlocker(self.selector):
            self.selector.setCurrentIndex(self.selector.findText(template_suffix(self.text()),Qt.MatchFlag.MatchExactly))

    def setText(self,text):
        super().setText(text)
        if hasattr(self,'selector'):
            self.sync_suffix()

    def _selected(self,index):
        if index>=0:
            self.suffixSelected.emit(self.selector.itemText(index))

    def update_selector_geometry(self):
        if not hasattr(self,'selector'):
            return
        frame=max(0,self.style().pixelMetric(QStyle.PixelMetric.PM_DefaultFrameWidth,None,self))
        height=max(1,self.height()-2*frame)
        width=self.selector.width()
        self.selector.setGeometry(self.width()-frame-width,frame,width,height)
        line_height=max(1,height-8)
        self.separator.setGeometry(self.width()-frame-width-2,frame+(height-line_height)//2,1,line_height)
        self.setTextMargins(0,0,width+6,0)

    def resizeEvent(self,event):
        super().resizeEvent(event)
        self.update_selector_geometry()
