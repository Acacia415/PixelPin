"""Independent local filename template expansion from the mechanism specification."""
from __future__ import annotations
import os
from pathlib import Path
import re
from collections.abc import Mapping
from PySide6.QtCore import QDateTime,QDir,QStandardPaths,QSysInfo,QUuid

DEFAULT_IMAGE_TEMPLATE='PixelPin_$yyyy-MM-dd_HH-mm-ss$.png'
DEFAULT_RECORDING_TEMPLATE='PixelPin_$yyyy-MM-dd_HH-mm-ss$.mp4'
IMAGE_TEMPLATE_SUFFIXES=('.png','.tiff','.bmp','.jpg','.webp','.avif')
RECORDING_SUFFIXES=('.mp4','.gif','.webp')
_TOKENS=re.compile(r'\$([^$]*)\$|%([^%]*)%')
_VARIABLE=re.compile(r'([^#!&]+)(&)?(!)?(?:#(\d+))?\Z')
_DIRECTORIES={'MYDOCUMENTS','MYDESKTOP','ONEDRIVE'}
_CREDENTIAL=re.compile(r'(^|_)(API_?KEY|SECRET|TOKEN|PASSWORD|PASSWD|CREDENTIAL)(_|$)',re.I)
_RESERVED=re.compile(r'^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\.|$)',re.I)


def replace_template_suffix(text,suffix,*,allowed_suffixes=IMAGE_TEMPLATE_SUFFIXES):
    if suffix not in allowed_suffixes:
        raise ValueError('不支持的扩展名')
    separator=max(text.rfind('\\'),text.rfind('/'))
    dot=text.rfind('.')
    if dot>separator+1:
        text=text[:dot]
    return text+suffix


def _environment_value(environment,name):
    wanted=name.casefold()
    return next((str(value) for key,value in environment.items() if key.casefold()==wanted),None)


def _variable_value(name,now,variables,environment):
    if variables is not None:
        if name in ('title','process'):
            alternate='process' if name=='title' else 'title'
            return str(variables.get(name) or variables.get(alternate) or 'unknown')
        if name in variables:
            return str(variables[name])
    upper=name.upper()
    if upper=='MYDOCUMENTS':
        return QStandardPaths.writableLocation(QStandardPaths.StandardLocation.DocumentsLocation)
    if upper=='MYDESKTOP':
        return QStandardPaths.writableLocation(QStandardPaths.StandardLocation.DesktopLocation)
    if upper=='ONEDRIVE':
        for key in ('OneDrive','OneDriveConsumer','OneDriveCommercial'):
            value=_environment_value(environment,key)
            if value:
                return value
        fallback=Path(QDir.homePath())/'OneDrive'
        if fallback.is_dir():
            return str(fallback)
        raise ValueError('未找到 OneDrive 目录')
    if upper=='COMPUTERNAME':
        return QSysInfo.machineHostName()
    if upper=='USERNAME':
        return next((value for key in ('USERNAME','USER','LOGNAME')
                     if (value:=_environment_value(environment,key))),Path(QDir.homePath()).name)
    defaults={'title':'PixelPin','process':'PixelPin.exe','os':'windows','width':'0','height':'0'}
    if name in defaults:
        return defaults[name]
    if name=='uuid':
        return QUuid.createUuid().toString(QUuid.StringFormat.WithoutBraces)
    if name=='uuidv7':
        return QUuid.createUuidV7().toString(QUuid.StringFormat.WithoutBraces)
    if name=='timestampS':
        return str(now.toSecsSinceEpoch())
    if name=='timestampMS':
        return str(now.toMSecsSinceEpoch())
    if _CREDENTIAL.search(name):
        raise ValueError('文件名不能使用凭据类环境变量')
    value=_environment_value(environment,name)
    if value is None:
        raise ValueError(f'未找到变量：{name}')
    return value


def expand_save_template(
    template,
    *,
    now=None,
    variables:Mapping[str,str]|None=None,
    environment=None,
    default_template=DEFAULT_IMAGE_TEMPLATE,
    default_ext='png',
):
    if not isinstance(template,str) or len(template)>8192 or '\0' in template:
        raise ValueError('保存模板无效或过长')
    text=template
    clean_ext=str(default_ext).lstrip('.') or 'png'
    if not text or text.endswith(('\\','/')):
        text+=default_template
    elif text.endswith('.'):
        text+=clean_ext
    elif '.' not in text:
        text+=f'.{clean_ext}'
    timestamp=QDateTime(now) if now is not None else QDateTime.currentDateTime()
    env=os.environ if environment is None else environment
    output=[]
    cursor=0
    for token in _TOKENS.finditer(text):
        literal=text[cursor:token.start()]
        if '$' in literal or '%' in literal:
            raise ValueError('保存模板中的 $ 或 % 未闭合')
        output.append(literal)
        date_format,variable=token.groups()
        if date_format is not None:
            output.append(timestamp.toString(date_format) if date_format else '$')
        elif not variable:
            output.append('%')
        else:
            spec=_VARIABLE.fullmatch(variable)
            if spec is None:
                raise ValueError('变量修饰符无效')
            name,directory,stem,limit=spec.groups()
            value=_variable_value(name,timestamp,variables,env)
            if stem and '.' in value:
                value=value.rsplit('.',1)[0]
            if limit is not None:
                value=value[:int(limit)]
            preserve_path=directory is not None or name.upper() in _DIRECTORIES
            value=re.sub(r'[*?"<>|]' if preserve_path else r'[\\/:*?"<>|]','-',value)
            output.append(value)
        cursor=token.end()
    tail=text[cursor:]
    if '$' in tail or '%' in tail:
        raise ValueError('保存模板中的 $ 或 % 未闭合')
    output.append(tail)
    return re.sub(r'[*?"<>|]','',''.join(output))


def validate_filename(filename):
    if (not filename or filename in ('.','..') or filename[-1:] in (' ','.')
            or re.search(r'[\\/:*?"<>|\x00-\x1f]',filename) or _RESERVED.match(filename)):
        raise ValueError('文件名含有 Windows 不支持的字符或保留名称')
    return filename


def formatted_output_path(
    template,
    root,
    *,
    manual=False,
    now=None,
    variables=None,
    environment=None,
    default_template=DEFAULT_IMAGE_TEMPLATE,
    default_ext='png',
):
    from utils.storage_policy import require_storage_path
    base=require_storage_path(root,'保存目录')
    rendered=expand_save_template(
        template,
        now=now,
        variables=variables,
        environment=environment,
        default_template=default_template,
        default_ext=default_ext,
    )
    if manual:
        validate_filename(rendered)
        target=base/rendered
    else:
        target=Path(rendered)
        if not target.is_absolute():
            target=base/target
    target=require_storage_path(target,'保存路径')
    for component in target.parts[1:]:
        validate_filename(component)
    return target
