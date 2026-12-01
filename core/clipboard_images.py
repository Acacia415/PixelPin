"""Main-thread clipboard publication after optional local image encoding."""
from pathlib import Path
from PySide6.QtCore import QObject,QMimeData,QUrl,Signal
from PySide6.QtGui import QImage
from core.clipboard_policy import clipboard_output_path
from utils.settings import data_directory


class ClipboardImagePublisher(QObject):
    copied=Signal(int,int,bool)
    failed=Signal(str)
    intent_started=Signal()
    paste_requested=Signal()

    def __init__(self,clipboard,saves,parent=None):
        super().__init__(parent)
        self.clipboard=clipboard
        self.saves=saves
        self.generation=0
        self.pending=None
        self.closed=False
        self._publishing=False
        self.cache_root=(data_directory()/'clipboard').resolve()
        clipboard.dataChanged.connect(self.clipboard_changed)
        saves.completed.connect(self.save_completed)
        saves.failed_request.connect(self.save_failed)

    def clipboard_changed(self):
        if not self._publishing:
            self.generation+=1
            self.pending=None

    def copy_image(self,image,settings,*,variables=None,report=False,paste_after_copy=False):
        if self.closed:
            return
        self.invalidate()
        token=self.generation
        try:
            path=clipboard_output_path(image,settings,self.cache_root.parent,variables=variables)
            snapshot=QImage(image)
            if path is None:
                self.publish(snapshot,report=report,paste_after_copy=paste_after_copy)
                return
            self.pending=(token,snapshot,report,bool(paste_after_copy))
            self.saves.submit(snapshot,settings,'clipboard',path=path,context=token)
        except (ValueError,OSError) as exc:
            self.pending=None
            self.failed.emit(str(exc))

    def invalidate(self):
        """A newer clipboard intent invalidates older work before any bytes arrive."""
        self.generation+=1
        self.pending=None
        self.intent_started.emit()

    def publish(self,image,*,path=None,data=None,report=False,paste_after_copy=False):
        mime=QMimeData()
        mime.setImageData(image)
        if path is not None:
            mime.setUrls([QUrl.fromLocalFile(str(path))])
        if data is not None:
            mime.setData('image/png',data)
        self._publishing=True
        try:
            self.clipboard.setMimeData(mime)
        finally:
            self._publishing=False
        self.copied.emit(image.width(),image.height(),report)
        if paste_after_copy:
            self.paste_requested.emit()

    def save_completed(self,result):
        if result.kind!='clipboard':
            return
        pending=self.pending
        if self.closed or pending is None or pending[0]!=result.context or pending[0]!=self.generation:
            self.discard_file(result.path)
            return
        self.pending=None
        _,image,report,paste_after_copy=pending
        self.publish(image,path=result.path,data=result.data,report=report,paste_after_copy=paste_after_copy)

    def save_failed(self,failure):
        if failure.kind!='clipboard':
            return
        if self.pending is not None and self.pending[0]==failure.context:
            self.pending=None
            self.failed.emit(failure.message)

    def discard_file(self,path):
        from utils.storage_policy import is_storage_path_allowed
        target=Path(path).resolve()
        if is_storage_path_allowed(target) and target.is_relative_to(self.cache_root) and target.is_file():
            try:
                target.unlink()
            except OSError:
                pass

    def shutdown(self):
        if self.closed:
            return
        self.closed=True
        self.generation+=1
        self.pending=None
        self.clipboard.dataChanged.disconnect(self.clipboard_changed)
