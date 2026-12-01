import os
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from pathlib import Path
import tempfile,time
from dataclasses import replace
from threading import Event
import unittest
from unittest.mock import patch
from PySide6.QtCore import QObject,Signal,QMimeData,QEvent
from PySide6.QtGui import QImage,QColor
from PySide6.QtWidgets import QApplication
from core.clipboard_images import ClipboardImagePublisher
from core.save_service import ImageSaveService,write_save_request
from utils.settings import Settings


class MemoryClipboard(QObject):
    dataChanged=Signal()

    def __init__(self):
        super().__init__()
        self._mime=QMimeData()
        self.writes=0

    def mimeData(self):
        return self._mime

    def setMimeData(self,mime):
        self._mime=mime
        self.writes+=1
        self.dataChanged.emit()

    def setText(self,text):
        mime=QMimeData()
        mime.setText(text)
        self.setMimeData(mime)


class ClipboardImagesTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([])
        cls.app.setQuitOnLastWindowClosed(False)

    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1]/'work',prefix='clipboard-images-')
        self.root=Path(self.temp.name)
        assert self.root.resolve().is_relative_to((Path(__file__).resolve().parents[1]/'work').resolve())
        self.environment=patch.dict(os.environ,{'PIXELPIN_DATA_DIR':self.temp.name})
        self.environment.start()
        self.saves=ImageSaveService()
        self.clipboard=MemoryClipboard()
        self.clipboard.setText('previous')
        self.publisher=ClipboardImagePublisher(self.clipboard,self.saves)
        self.copied=[]
        self.errors=[]
        self.publisher.copied.connect(lambda *args:self.copied.append(args))
        self.publisher.failed.connect(self.errors.append)
        self.settings=Settings()
        self.image=QImage(91,57,QImage.Format.Format_ARGB32)
        self.image.fill(QColor('#3885bd'))

    def tearDown(self):
        self.publisher.shutdown()
        self.saves.shutdown()
        self.app.processEvents()
        for obj in (self.publisher,self.saves,self.clipboard):
            obj.deleteLater()
        self.app.sendPostedEvents(None,QEvent.Type.DeferredDelete)
        self.environment.stop()
        self.temp.cleanup()

    def wait(self,predicate):
        deadline=time.monotonic()+5
        while not predicate() and time.monotonic()<deadline:
            self.app.processEvents()
            time.sleep(.002)
        self.assertTrue(predicate())

    def test_auto_opaque_publishes_image_immediately_without_file_or_url(self):
        self.publisher.copy_image(self.image,self.settings,report=True)
        mime=self.clipboard.mimeData()
        self.assertTrue(mime.hasImage())
        self.assertFalse(mime.hasUrls())
        self.assertFalse((self.root/'clipboard').exists())
        self.assertEqual(self.copied,[(91,57,True)])
        self.assertEqual(self.saves.pending,0)

    def test_transparent_auto_publishes_original_png_bytes_and_local_file_together(self):
        self.image.setPixelColor(20,10,QColor(20,60,120,73))
        self.publisher.copy_image(self.image,self.settings,report=True)
        self.assertEqual(self.clipboard.mimeData().text(),'previous')
        self.assertEqual(self.copied,[])
        self.wait(lambda:self.saves.pending==0)
        self.assertEqual(self.errors,[])
        mime=self.clipboard.mimeData()
        self.assertTrue(mime.hasImage())
        path=Path(mime.urls()[0].toLocalFile())
        self.assertTrue(path.is_relative_to(self.root/'clipboard'))
        self.assertTrue(path.is_file())
        self.assertEqual(bytes(mime.data('image/png')),path.read_bytes())
        decoded=QImage.fromData(mime.data('image/png'))
        self.assertEqual(decoded.pixelColor(20,10),QColor(20,60,120,73))
        self.assertEqual(QImage(mime.imageData()).pixelColor(20,10),QColor(20,60,120,73))
        self.assertEqual(self.copied,[(91,57,True)])

    def test_explicit_jpg_uses_quality_for_file_but_keeps_original_image_payload(self):
        settings=replace(self.settings,clipboard_image_file_format=1,save_quality=25)
        self.publisher.copy_image(self.image,settings)
        self.wait(lambda:self.saves.pending==0)
        mime=self.clipboard.mimeData()
        path=Path(mime.urls()[0].toLocalFile())
        self.assertEqual(path.suffix,'.jpg')
        self.assertFalse(QImage(str(path)).isNull())
        self.assertEqual(QImage(mime.imageData()).pixelColor(20,10),QColor('#3885bd'))
        self.assertEqual(self.copied,[(91,57,False)])

    def test_quality_changes_actual_copied_jpg_file_size(self):
        import numpy as np
        pixels=np.random.default_rng(31).integers(0,256,(140,180,3),dtype=np.uint8)
        image=QImage(pixels.data,180,140,540,QImage.Format.Format_RGB888).copy()
        self.publisher.copy_image(image,replace(self.settings,clipboard_image_file_format=1,save_quality=10))
        self.wait(lambda:self.saves.pending==0)
        low=Path(self.clipboard.mimeData().urls()[0].toLocalFile())
        self.publisher.copy_image(image,replace(self.settings,clipboard_image_file_format=1,save_quality=95))
        self.wait(lambda:self.saves.pending==0)
        high=Path(self.clipboard.mimeData().urls()[0].toLocalFile())
        self.assertNotEqual(low,high)
        self.assertGreater(high.stat().st_size,low.stat().st_size*2)
        self.assertTrue(low.exists())

    def test_external_clipboard_change_cancels_pending_publication_and_removes_private_file(self):
        gate=Event()
        started=Event()
        def delayed(*args,**kwargs):
            started.set()
            gate.wait(3)
            return write_save_request(*args,**kwargs)
        try:
            with patch('core.save_service.write_save_request',side_effect=delayed):
                self.publisher.copy_image(self.image,replace(self.settings,clipboard_image_file_format=0))
                self.wait(started.is_set)
                self.clipboard.setText('external content')
                gate.set()
                self.wait(lambda:self.saves.pending==0)
            self.assertEqual(self.clipboard.mimeData().text(),'external content')
            self.assertEqual(list((self.root/'clipboard').glob('*.png')),[])
            self.assertEqual(self.copied,[])
        finally:
            gate.set()

    def test_newer_memory_copy_survives_old_file_completion(self):
        gate=Event()
        started=Event()
        def delayed(*args,**kwargs):
            started.set()
            gate.wait(3)
            return write_save_request(*args,**kwargs)
        try:
            with patch('core.save_service.write_save_request',side_effect=delayed):
                self.publisher.copy_image(self.image,replace(self.settings,clipboard_image_file_format=0))
                self.wait(started.is_set)
                self.image.fill(QColor('red'))
                self.publisher.copy_image(self.image,replace(self.settings,clipboard_image_file_format=-1),report=True)
                gate.set()
                self.wait(lambda:self.saves.pending==0)
            mime=self.clipboard.mimeData()
            self.assertFalse(mime.hasUrls())
            self.assertEqual(QImage(mime.imageData()).pixelColor(20,10),QColor('red'))
            self.assertEqual(self.copied,[(91,57,True)])
            self.assertEqual(list((self.root/'clipboard').glob('*.png')),[])
        finally:
            gate.set()

    def test_encoder_failure_preserves_clipboard_and_reports_once(self):
        with patch('core.save_service.export_image',side_effect=OSError('test encode error')):
            self.publisher.copy_image(self.image,replace(self.settings,clipboard_image_file_format=0))
            self.wait(lambda:self.saves.pending==0)
        self.assertEqual(self.clipboard.mimeData().text(),'previous')
        self.assertEqual(len(self.errors),1)
        self.assertIn('test encode error',self.errors[0])
        self.assertEqual(self.copied,[])

    def test_shutdown_prevents_late_publication_and_keeps_published_file(self):
        self.publisher.copy_image(self.image,replace(self.settings,clipboard_image_file_format=0))
        self.wait(lambda:self.saves.pending==0)
        published=Path(self.clipboard.mimeData().urls()[0].toLocalFile())
        writes=self.clipboard.writes
        self.publisher.shutdown()
        self.publisher.copy_image(self.image,self.settings)
        self.assertTrue(published.exists())
        self.assertEqual(self.clipboard.writes,writes)


if __name__=='__main__':
    unittest.main()
