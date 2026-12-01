"""Real overwrite integrity, memory encoding and async failure/recovery."""
import ctypes,os,tempfile,time,unittest
from pathlib import Path
from unittest.mock import patch
os.environ.setdefault('QT_QPA_PLATFORM','offscreen')
from PySide6.QtCore import QSaveFile
from PySide6.QtGui import QColor,QImage
from PySide6.QtWidgets import QApplication
from core.image_export import atomic_write_bytes,encode_image_bytes,export_image
from core.save_service import ImageSaveService
from utils.settings import Settings,data_directory


class AtomicImageExportTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app=QApplication.instance() or QApplication([])

    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(dir=data_directory().parent/'work',prefix='atomic-export-')
        self.root=Path(self.temp.name)
        self.image=QImage(23,17,QImage.Format.Format_ARGB32);self.image.fill(QColor('#2563eb'))

    def tearDown(self):self.temp.cleanup()

    def test_all_six_encoders_use_memory_and_commit_readable_outputs_without_staging_leftovers(self):
        from io import BytesIO
        from PIL import Image
        for suffix in ('png','tiff','bmp','jpg','webp','avif'):
            before=set(self.root.iterdir())
            payload=encode_image_bytes(self.image,suffix,100)
            self.assertEqual(set(self.root.iterdir()),before)
            with Image.open(BytesIO(payload)) as decoded:
                self.assertEqual(decoded.size,(23,17))
                pixel=decoded.convert('RGB').getpixel((10,10))
                self.assertLessEqual(max(abs(a-b) for a,b in zip(pixel,(37,99,235))),5)
            target=self.root/f'authored.{suffix}';target.write_bytes(b'previous')
            self.assertEqual(export_image(self.image,target,quality=100),target)
            with Image.open(target) as decoded:self.assertEqual(decoded.size,(23,17))
            self.assertEqual(set(self.root.iterdir()),before|{target})

    def test_partial_encoder_exception_preserves_existing_data_and_cleans_staging_even_with_live_traceback(self):
        target=self.root/'existing.png';target.write_bytes(b'original image contents')
        def broken_encoder(image,device,suffix,quality):
            self.assertFalse(device.directWriteFallback())
            device.write(b'incomplete encoded output')
            raise OSError('injected encoder failure')
        with patch('core.image_export._write_image',side_effect=broken_encoder):
            try:export_image(self.image,target)
            except OSError as exc:
                retained_exception=exc
                self.assertIn('encoder failure',str(exc))
                self.assertEqual(target.read_bytes(),b'original image contents')
                self.assertEqual(set(self.root.iterdir()),{target})
            else:self.fail('encoder failure must propagate')
        self.assertIsNotNone(retained_exception.__traceback__)
        with patch('core.image_export.QSaveFile') as opened:
            with self.assertRaises(ValueError):atomic_write_bytes(r'C:\must-not-be-created.png',b'x')
            with self.assertRaises(ValueError):export_image(self.image,target,quality=-1)
            opened.assert_not_called()

    def test_short_write_is_rejected_without_replacing_destination(self):
        class ShortFile(QSaveFile):
            def write(self,payload):return super().write(payload[:3])
        target=self.root/'existing.bin';target.write_bytes(b'existing')
        with patch('core.image_export.QSaveFile',ShortFile):
            with self.assertRaises(OSError):atomic_write_bytes(target,b'new complete payload')
        self.assertEqual(target.read_bytes(),b'existing')
        self.assertEqual(set(self.root.iterdir()),{target})
        atomic_write_bytes(target,b'complete payload')
        self.assertEqual(target.read_bytes(),b'complete payload')

    @unittest.skipUnless(os.name=='nt','Windows sharing-lock commit boundary')
    def test_real_windows_replace_failure_keeps_locked_destination_and_removes_staging(self):
        from ctypes import wintypes
        kernel=ctypes.WinDLL('kernel32',use_last_error=True)
        create=kernel.CreateFileW;create.argtypes=[wintypes.LPCWSTR,wintypes.DWORD,wintypes.DWORD,
            ctypes.c_void_p,wintypes.DWORD,wintypes.DWORD,wintypes.HANDLE];create.restype=wintypes.HANDLE
        close=kernel.CloseHandle;close.argtypes=[wintypes.HANDLE];close.restype=wintypes.BOOL
        target=self.root/'locked.png';target.write_bytes(b'locked previous contents')
        # Allow reads/writes but deny replacement of this owned temporary file.
        handle=create(str(target),0x80000000,0x1|0x2,None,3,0x80,None)
        self.assertNotEqual(handle,ctypes.c_void_p(-1).value)
        try:
            with self.assertRaises(OSError):export_image(self.image,target)
            self.assertEqual(target.read_bytes(),b'locked previous contents')
            self.assertEqual(set(self.root.iterdir()),{target})
        finally:close(handle)
        export_image(self.image,target)
        self.assertFalse(QImage(str(target)).isNull())

    def test_async_failure_is_delivered_once_and_next_save_recovers(self):
        service=ImageSaveService();completed=[];failed=[]
        service.completed.connect(completed.append);service.failed_request.connect(failed.append)
        target=self.root/'async.png';target.write_bytes(b'old file')
        def wait():
            deadline=time.monotonic()+5
            while service.pending and time.monotonic()<deadline:
                self.app.processEvents();time.sleep(.002)
            self.assertEqual(service.pending,0)
        try:
            with patch('core.image_export._write_image',side_effect=OSError('encoding failed')):
                service.submit(self.image,Settings(),'manual',path=target,context='failure');wait()
            self.assertEqual(len(failed),1);self.assertEqual(completed,[])
            self.assertEqual(target.read_bytes(),b'old file');self.assertEqual(failed[0].context,'failure')
            service.submit(self.image,Settings(),'manual',path=target,context='recovered');wait()
            self.assertEqual(len(completed),1);self.assertEqual(len(failed),1)
            self.assertEqual(completed[0].context,'recovered')
            self.assertEqual(QImage(str(target)).pixelColor(10,10),QColor('#2563eb'))
            self.assertEqual(set(self.root.iterdir()),{target})
        finally:service.shutdown()
