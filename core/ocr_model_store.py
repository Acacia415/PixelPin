"""Pinned public OCR models; lookup never downloads or searches user profiles."""
import hashlib
import importlib.metadata
import importlib.util
from pathlib import Path

from utils.storage_policy import bundle_root, is_frozen_app, require_storage_path

MODELS={
 'PP-OCRv6_det_small.onnx':(9929594,'090f04abcd9d9a7498bc4ebf677e4cb9bdce1fe4197ddb7e529f1ef44e1ff94f'),
 'PP-OCRv6_rec_small.onnx':(21234383,'6f327246b50388f3c176ae304bd95767ea6dc0c9ae92153ef8cbe210b3c14884'),
 'ch_ppocr_mobile_v2.0_cls_mobile.onnx':(585532,'e47acedf663230f8863ff1ab0e64dd2d82b838fceb5957146dab185a89d6215c'),
}
LOCAL_LANGUAGES=(('zh-Hans-CN','简体中文'),('en-US','English'))

def model_paths(verify=False):
    for name,version in (('rapidocr','3.10.0'),('onnxruntime','1.32.0')):
        if importlib.metadata.version(name)!=version:
            raise RuntimeError(f'本地识别组件版本不匹配：{name}')
    spec=importlib.util.find_spec('rapidocr')
    if spec is not None and spec.origin:
        candidate=(Path(spec.origin).resolve().parent/'models')
    elif is_frozen_app():
        candidate=bundle_root()/'rapidocr'/'models'
    else:
        raise RuntimeError('本地识别组件未安装')
    if not candidate.is_dir() and is_frozen_app():
        alt=bundle_root()/'rapidocr'/'models'
        if alt.is_dir():
            candidate=alt
    root=require_storage_path(candidate,'本地识别模型')
    result={}
    for name,(size,digest) in MODELS.items():
        path=(root/name).resolve()
        if not path.is_relative_to(root) or path.stat().st_size!=size:
            raise RuntimeError('本地识别模型不完整')
        if verify and hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise RuntimeError('本地识别模型校验失败')
        result[name]=path
    return result

def local_available():
    try:
        model_paths()
        return True
    except (OSError,ValueError,RuntimeError,importlib.metadata.PackageNotFoundError):
        return False

def supports_local(language):
    return language.casefold() in ('auto','zh','zh-cn','zh-hans','zh-hans-cn','zh-chs','en','en-us','en-gb')
