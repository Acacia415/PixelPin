"""Pure clipboard image-file policy, separate from ownership and publication."""
from pathlib import Path
import numpy as np
from PySide6.QtGui import QImage
from core.save_paths import DEFAULT_IMAGE_TEMPLATE,formatted_output_path,replace_template_suffix

COPY_FILE_CHOICES=(('已禁用',-1),('复制为 PNG',0),('复制为 JPG',1),('复制为 WEBP',2),
                   ('复制为 BMP',3),('复制为 AVIF',7),('自动',4))
_FORMATS={0:'png',1:'jpg',2:'webp',3:'bmp',7:'avif'}


def clipboard_file_format(image,policy):
    if type(policy) is not int or policy not in (-1,0,1,2,3,7,4):
        raise ValueError('未知剪贴板文件格式')
    if image.isNull():
        raise ValueError('不能复制空图像')
    if policy==-1:
        return None
    if policy!=4:
        return _FORMATS[policy]
    if not image.hasAlphaChannel():
        return None
    rgba=image.convertToFormat(QImage.Format.Format_RGBA8888)
    rows=np.frombuffer(rgba.constBits(),dtype=np.uint8,count=rgba.height()*rgba.bytesPerLine())
    rows=rows.reshape(rgba.height(),rgba.bytesPerLine())
    return 'png' if np.any(rows[:,3:rgba.width()*4:4]<255) else None


def clipboard_output_path(image,settings,root,*,variables=None):
    format_name=clipboard_file_format(image,settings.clipboard_image_file_format)
    if format_name is None:
        return None
    pattern=settings.save_manual_template or DEFAULT_IMAGE_TEMPLATE
    pattern=replace_template_suffix(pattern,'.'+format_name)
    metadata=dict(variables or {},width=str(image.width()),height=str(image.height()))
    return formatted_output_path(pattern,Path(root)/'clipboard',manual=True,variables=metadata)
