"""Independent color state and D-only picker preferences from the mechanism spec."""
import json,math,re
from PySide6.QtCore import QSettings
from PySide6.QtGui import QColor
from utils.settings import data_directory


def argb_color(value):
    if not isinstance(value,str) or re.fullmatch(r'#[0-9a-fA-F]{8}',value) is None:
        raise ValueError('颜色必须为 #AARRGGBB')
    return QColor(value)


def configure_qt_color_storage():
    root=data_directory()/'qt-settings'
    for scope,name in ((QSettings.Scope.UserScope,'user'),(QSettings.Scope.SystemScope,'system')):
        path=root/name
        path.mkdir(parents=True,exist_ok=True)
        QSettings.setPath(QSettings.Format.IniFormat,scope,str(path))
    QSettings.setDefaultFormat(QSettings.Format.IniFormat)


def load_color_format():
    path=data_directory()/'color_picker.json'
    try:
        if path.stat().st_size>4096:
            return 0
        value=json.loads(path.read_text(encoding='utf-8')).get('format',0)
        return value if type(value) is int and value in (0,1,2) else 0
    except (OSError,ValueError,AttributeError):
        return 0


def save_color_format(value):
    if type(value) is not int or value not in (0,1,2):
        raise ValueError('未知颜色格式')
    path=data_directory()/'color_picker.json'
    temporary=path.with_suffix('.json.tmp')
    temporary.write_text(json.dumps({'format':value}),encoding='utf-8')
    temporary.replace(path)


class ColorPickerState:
    def __init__(self,color):
        color=QColor(color)
        if not color.isValid():
            raise ValueError('无效颜色')
        self.hue=0.0
        self.saturation=self.value=0.0
        self.opacity=min(100,max(0,math.floor(color.alphaF()*100+.5)))
        self.set_color(color)

    def color(self):
        return QColor.fromHsvF(self.hue,self.saturation,self.value,self.opacity/100)

    def set_color(self,color):
        color=QColor(color)
        if not color.isValid():
            return False
        if color.hsvHueF()>=0:
            self.hue=color.hsvHueF()
        self.saturation=color.hsvSaturationF()
        self.value=color.valueF()
        return True

    def set_sv(self,saturation,value):
        self.saturation=max(0.0,min(1.0,saturation))
        self.value=max(0.0,min(1.0,value))

    def set_hue(self,value):
        self.hue=max(0.0,min(1.0,value))

    def set_opacity(self,value):
        self.opacity=max(0,min(100,int(value)))

    def set_hex(self,text):
        if re.fullmatch(r'#[0-9a-fA-F]{6}',text) is None:
            return False
        return self.set_color(QColor(text))

    def set_channels(self,mode,values):
        if mode==1:
            color=QColor(*values)
        elif mode==2:
            # Native static input path passes raw QColor HSV channels; no
            # unverified percentage rescaling is introduced here.
            color=QColor.fromHsv(*values)
        else:
            return False
        return self.set_color(color)

    def channels(self,mode):
        color=self.color()
        if mode==1:
            return color.red(),color.green(),color.blue()
        if mode==2:
            return int(self.hue*360),color.hsvSaturation(),color.value()
        return color.name(QColor.NameFormat.HexRgb)
