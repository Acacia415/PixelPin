"""Local serial image output, with explicit D-drive ownership for auto cleanup."""
from dataclasses import dataclass,replace
import hashlib
import json
from pathlib import Path
import time

from PySide6.QtCore import QObject,QRunnable,QThreadPool,Signal,QMimeData,QUrl
from PySide6.QtGui import QImage
from core.image_export import atomic_write_bytes,export_image,image_output_path
from core.save_paths import formatted_output_path
from utils.settings import data_directory


@dataclass(frozen=True)
class SaveResult:
    kind: str
    path: Path
    settings: object
    context: object = None
    data: bytes | None = None


@dataclass(frozen=True)
class SaveFailure:
    kind: str
    context: object
    message: str


def file_clipboard_data(path,actions):
    mime=QMimeData()
    if actions & 1:
        mime.setUrls([QUrl.fromLocalFile(str(path))])
    if actions & 2:
        mime.setText(str(path))
    return mime


def _digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream,'sha256').hexdigest()


def _fingerprint(path):
    stat=path.stat()
    return {'size':stat.st_size,'mtime_ns':stat.st_mtime_ns,'sha256':_digest(path)}


class AutoSaveLedger:
    """Only unchanged files created by this app can become cleanup candidates."""
    def __init__(self,path):
        from utils.storage_policy import require_storage_path
        self.path=require_storage_path(path,'自动保存台账')
        self.records={}
        if self.path.exists():
            with self.path.open('rb') as stream:
                raw=stream.read(2_000_001)
            if len(raw)>2_000_000:
                raise ValueError('自动保存台账过大')
            values=json.loads(raw)
            if not isinstance(values,dict) or values.get('version')!=1 or not isinstance(values.get('files'),dict):
                raise ValueError('自动保存台账无效')
            self.records=values['files']

    def owns(self,path):
        from utils.storage_policy import is_storage_path_allowed
        key=str(path.resolve())
        entry=self.records.get(key)
        if not isinstance(entry,dict) or not is_storage_path_allowed(path) or not path.is_file():
            return False
        try:
            stat=path.stat()
            return (stat.st_size==entry.get('size') and stat.st_mtime_ns==entry.get('mtime_ns')
                    and _digest(path)==entry.get('sha256'))
        except OSError:
            return False

    def record(self,path):
        from utils.storage_policy import is_storage_path_allowed
        target=path.resolve()
        if not is_storage_path_allowed(target) or target==self.path:
            raise ValueError('自动保存记录路径无效')
        self.records[str(target)]=_fingerprint(target)

    def cleanup(self,days,*,now=None):
        from utils.storage_policy import is_storage_path_allowed
        if type(days) is not int or not 1<=days<=365:
            raise ValueError('自动清理天数无效')
        cutoff=(time.time() if now is None else now)-days*86400
        removed=[]
        for name,entry in list(self.records.items()):
            path=Path(name)
            if not self.owns(path):
                self.records.pop(name,None)
                continue
            if entry['mtime_ns']/1e9<cutoff:
                # Resolve and verify ownership again immediately before deletion.
                if is_storage_path_allowed(path) and self.owns(path):
                    path.unlink()
                    removed.append(path)
                    self.records.pop(name,None)
        return removed

    def save(self):
        self.path.parent.mkdir(parents=True,exist_ok=True)
        temporary=self.path.with_suffix('.json.tmp')
        temporary.write_text(json.dumps({'version':1,'files':self.records},ensure_ascii=False),encoding='utf-8')
        temporary.replace(self.path)


def reserve_output(path,conflict):
    """Reserve suffix-mode names atomically; native numbering uses baseName."""
    from utils.storage_policy import require_storage_path
    if conflict not in (0,1):
        raise ValueError('保存路径或冲突处理无效')
    target=require_storage_path(path,'保存路径')
    target.parent.mkdir(parents=True,exist_ok=True)
    if conflict==0:
        return target,False
    candidate=target
    index=0
    while True:
        try:
            with candidate.open('xb'):
                pass
            return candidate,True
        except FileExistsError:
            index+=1
            candidate=target.with_name(f'{target.name.split(".",1)[0]}_{index}{target.suffix}')


def write_save_request(image,settings,kind,root,*,variables=None,path=None,selected_filter='',context=None,
                       prepared_payload=None,prepared_format=None,prepared_overwrite=False):
    if kind not in ('manual','quick','auto','clipboard'):
        raise ValueError('未知保存类型')
    if image.isNull():
        raise ValueError('不能保存空图像')
    if prepared_payload is not None:
        if kind != 'manual' or not path:
            raise ValueError('已编码输出需要手动保存路径')
        target=Path(path).resolve()
        if prepared_format=='pdf':
            output_format=target.suffix.lower().lstrip('.')
        else:
            target,output_format=image_output_path(target,prepared_format)
        if output_format!=prepared_format:
            raise ValueError('导出内容与目标文件的扩展名不一致')
        if not prepared_overwrite and target.exists():
            raise FileExistsError('保存期间出现了同名文件，请确认后再保存')
        return SaveResult(kind,atomic_write_bytes(target,prepared_payload),settings,context)
    if kind in ('manual','clipboard'):
        if not path:
            raise ValueError('缺少手动保存路径')
        target,_=image_output_path(path,settings.save_format,selected_filter)
        conflict=1 if kind=='clipboard' else 0
    else:
        folder=Path(settings.capture_directory) if settings.capture_directory else Path(root)/'captures'
        if kind=='auto':
            folder=folder/'PixelPinAutoSave'
        target=formatted_output_path(getattr(settings,f'save_{kind}_template'),folder,variables=variables)
        target,_=image_output_path(target,settings.save_format)
        conflict=getattr(settings,f'save_{kind}_conflict')
    ledger=AutoSaveLedger(Path(root)/'autosave-files.json') if kind=='auto' else None
    managed=ledger.owns(target) if ledger else False
    existed=target.exists()
    target,reserved=reserve_output(target,conflict)
    created=reserved or not existed
    try:
        target=export_image(
            image,
            target,
            settings.save_format,
            settings.save_quality,
            selected_filter,
            write_exif=bool(getattr(settings,'save_write_exif',False)),
        )
    except Exception:
        if reserved:
            target.unlink(missing_ok=True)
        raise
    if ledger is not None:
        if created or managed:
            ledger.record(target)
        if settings.save_auto_cleanup:
            ledger.cleanup(settings.save_auto_days)
        ledger.save()
    encoded=target.read_bytes() if kind=='clipboard' and target.suffix.lower()=='.png' else None
    return SaveResult(kind,target,settings,context,encoded)


class _SaveTask(QRunnable):
    def __init__(self,service,image,settings,kind,root,arguments):
        super().__init__()
        self.service=service
        self.image=QImage(image)
        self.settings=settings
        self.kind=kind
        self.root=root
        self.arguments=arguments

    def run(self):
        try:
            result=write_save_request(self.image,self.settings,self.kind,self.root,**self.arguments)
            self.service._finished.emit(result,'')
        except Exception as exc:
            failure=SaveFailure(self.kind,self.arguments.get('context'),str(exc))
            self.service._finished.emit(failure,'')


class ImageSaveService(QObject):
    completed=Signal(object)
    failed=Signal(str)
    failed_request=Signal(object)
    _finished=Signal(object,str)

    def __init__(self,parent=None):
        super().__init__(parent)
        self.pool=QThreadPool(self)
        self.pool.setMaxThreadCount(1)
        self.pending=0
        self.stopped=False
        self._finished.connect(self._deliver)

    def submit(self,image,settings,kind,**arguments):
        if self.stopped or self.pending>=16:
            raise ValueError('保存队列暂不可用，请稍后重试')
        root=data_directory()
        self.pending+=1
        self.pool.start(_SaveTask(self,image,replace(settings),kind,root,arguments))

    def _deliver(self,result,error):
        self.pending-=1
        if isinstance(result,SaveFailure):
            self.failed.emit(f'{result.kind}：{result.message}')
            self.failed_request.emit(result)
        elif error:
            self.failed.emit(error)
        else:
            self.completed.emit(result)

    def shutdown(self):
        self.stopped=True
        self.pool.waitForDone()
