"""OCR window preferences are separate from the system's recognition defaults."""
from dataclasses import asdict, dataclass
from enum import IntEnum
import json

from utils.settings import data_directory


class OcrConfirmFlag(IntEnum):
    """Bitmask flags for System.Text Recognition.CopyTextConfirmation (0x14062c0f8)."""

    SCREENSHOT = 1
    PIN_SELECTED = 2
    PIN_ALL = 4


@dataclass
class OcrWindowPreferences:
    layout: int = 0
    punctuation: int = 0
    vertical_order: int = 0
    font_size: int = 0
    show_original: bool = True
    topmost: bool = True
    copy_on_close: bool = False
    close_after_all: bool = True
    close_after_selection: bool = False
    highlight_selection: bool = True
    close_source_pin: bool = False

    def validate(self):
        for key, definition in self.__dataclass_fields__.items():
            if type(getattr(self, key)) is not type(definition.default):
                raise ValueError(f'OCR 窗口偏好类型无效：{key}')
        for key, allowed in (('layout',(0,1,2)),('punctuation',(0,1,2)),
                             ('vertical_order',(0,1)),('font_size',(-1,0,1))):
            if getattr(self,key) not in allowed:
                raise ValueError(f'OCR 窗口偏好无效：{key}')

    @classmethod
    def _read_values(cls):
        path = data_directory()/'ocr_window.json'
        try:
            if path.stat().st_size > 8192:
                return {}
            values = json.loads(path.read_text(encoding='utf-8'))
            if not isinstance(values,dict):
                return {}
            selected = {key:value for key,value in values.items() if key in cls.__dataclass_fields__}
            cls(**selected).validate()
            return selected
        except (OSError,ValueError,TypeError,AttributeError):
            return {}

    @classmethod
    def load(cls, settings):
        defaults = asdict(cls(layout=settings.ocr_layout,punctuation=settings.ocr_punctuation))
        defaults.update(cls._read_values())
        return cls(**defaults)

    def save(self,fields=None):
        """Only explicitly changed fields override future system defaults."""
        self.validate()
        fields = tuple(self.__dataclass_fields__) if fields is None else tuple(fields)
        if any(key not in self.__dataclass_fields__ for key in fields):
            raise ValueError('无效的 OCR 窗口偏好字段')
        values = self._read_values()
        values.update({key:getattr(self,key) for key in fields})
        path = data_directory()/'ocr_window.json'
        temporary = path.with_suffix('.json.tmp')
        temporary.write_text(json.dumps(values,ensure_ascii=False,indent=2),encoding='utf-8')
        temporary.replace(path)
