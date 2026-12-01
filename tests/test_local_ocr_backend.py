"""Protocol and model integrity boundaries without loading neural models."""
import hashlib,io,json,os,tempfile,threading,time,unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock,patch
from core.local_ocr_client import LocalOcrClient
from core import ocr_model_store as store
from core.ocr_backend import recognize_text
from PySide6.QtGui import QImage
from utils.settings import data_directory

class BlockedPipe:
    def __init__(self):
        self.entered=threading.Event()
        self.released=threading.Event()
        self.finished=threading.Event()
        self.closed=False

    def write(self,message):
        self.entered.set()
        try:
            if not self.released.wait(2):
                raise AssertionError('test pipe was not interrupted')
            raise BrokenPipeError('owned helper stopped')
        finally:
            self.finished.set()

    def close(self):
        self.closed=True


def blocked_process():
    process=Mock()
    process.stdin=BlockedPipe()
    process.stdout=io.StringIO()
    process.poll.return_value=None
    process.kill.side_effect=process.stdin.released.set
    return process


class LocalBackendTests(unittest.TestCase):
    def test_full_pipe_timeout_releases_request_and_next_process_can_recover(self):
        client=LocalOcrClient()
        process=blocked_process()
        client.process=process
        before=time.monotonic()
        with patch.object(client,'start'):
            with self.assertRaises(TimeoutError):client.request({'png':'large'},timeout=.08)
        self.assertLess(time.monotonic()-before,1)
        self.assertTrue(process.stdin.entered.is_set())
        self.assertTrue(process.stdin.finished.wait(.5))
        process.kill.assert_called_once()
        self.assertTrue(process.stdin.closed)
        self.assertIsNone(client.process)
        recovered=SimpleNamespace(stdin=io.StringIO())
        def restart():
            client.process=recovered
            client.responses.put({'id':2,'lines':['recovered']})
        with patch.object(client,'start',side_effect=restart):
            self.assertEqual(client.request({})['lines'],['recovered'])
        self.assertEqual(json.loads(recovered.stdin.getvalue())['id'],2)

    def test_full_pipe_cancellation_stops_partial_record_without_waiting_for_timeout(self):
        client=LocalOcrClient()
        process=blocked_process()
        client.process=process
        before=time.monotonic()
        with patch.object(client,'start'):
            with self.assertRaisesRegex(RuntimeError,'已取消'):
                client.request({},timeout=30,cancelled=process.stdin.entered.is_set)
        self.assertLess(time.monotonic()-before,1)
        self.assertTrue(process.stdin.finished.wait(.5))
        process.kill.assert_called_once()
        self.assertTrue(client.lock.acquire(blocking=False))
        client.lock.release()

    def test_process_cleanup_cannot_stop_a_replacement_helper(self):
        client=LocalOcrClient()
        old,current=Mock(),Mock()
        client.process=current
        client.stop_process(expected=old)
        self.assertIs(client.process,current)
        current.kill.assert_not_called()

    def test_protocol_discards_old_ids_and_closed_client_never_writes(self):
        client=LocalOcrClient()
        process=SimpleNamespace(stdin=io.StringIO(),stdout=io.StringIO(),poll=lambda:0,wait=lambda **kw:0)
        client.process=process
        client.responses.put({'id':0,'lines':['stale']})
        client.responses.put({'id':1,'lines':['current']})
        with patch.object(client,'start'):
            self.assertEqual(client.request({'png':'memory'})['lines'],['current'])
        self.assertEqual(json.loads(process.stdin.getvalue())['id'],1)
        client.shutdown()
        with self.assertRaises(RuntimeError):client.request({'png':'must not send'})

    def test_cancelled_request_does_not_start_process_and_worker_errors_are_reported(self):
        client=LocalOcrClient()
        with patch.object(client,'start') as start:
            with self.assertRaises(RuntimeError):client.request({},cancelled=lambda:True)
            start.assert_not_called()
        client.process=SimpleNamespace(stdin=io.StringIO())
        client.responses.put({'id':1,'error':'model integrity failure'})
        with patch.object(client,'start'):
            with self.assertRaisesRegex(RuntimeError,'model integrity failure'):client.request({})

    def test_timeout_terminates_only_owned_process(self):
        client=LocalOcrClient()
        process=Mock()
        process.poll.return_value=None
        client.process=process
        with patch.object(client,'start'):
            with self.assertRaises(TimeoutError):client.request({},timeout=.01)
        process.kill.assert_called_once()
        process.wait.assert_called_once_with(timeout=2)
        self.assertIsNone(client.process)

    def test_integrity_checked_from_d_package_and_c_paths_rejected(self):
        root=data_directory().parent/'work'
        with tempfile.TemporaryDirectory(dir=root,prefix='model-integrity-') as folder:
            path=Path(folder).resolve()
            self.assertTrue(path.is_relative_to(root.resolve()))
            models=path/'models'
            models.mkdir()
            model=models/'sample.onnx'
            model.write_bytes(b'abcd')
            versions=lambda name: {'rapidocr':'3.10.0','onnxruntime':'1.32.0'}[name]
            with patch.object(store.importlib.metadata,'version',side_effect=versions), \
                 patch.object(store.importlib.util,'find_spec',return_value=SimpleNamespace(origin=str(path/'__init__.py'))), \
                 patch.dict(store.MODELS,{'sample.onnx':(4,hashlib.sha256(b'abcd').hexdigest())},clear=True):
                self.assertEqual(store.model_paths(True)['sample.onnx'],model)
                model.write_bytes(b'zzzz')
                with self.assertRaises(RuntimeError):store.model_paths(True)
            with patch.object(store.importlib.metadata,'version',side_effect=versions), \
                 patch.object(store.importlib.util,'find_spec',return_value=SimpleNamespace(origin=r'C:\not-project\__init__.py')):
                with self.assertRaises(ValueError):store.model_paths()

    def test_dispatch_maps_original_pixels_and_preserves_native_fallback(self):
        image=QImage(100,50,QImage.Format.Format_RGB32)
        response={'lines':[{'text':'中文 English','polygon':[[1.2,2.1],[90,2],[90,20],[1,20]],
            'words':[{'text':'中','polygon':[[1,2],[12,2],[12,20],[1,20]]}]}]}
        fake=Mock()
        fake.request.return_value=response
        with patch('core.ocr_backend.local_available',return_value=True),patch('core.ocr_backend.client',return_value=fake):
            result=recognize_text(image,'en-US',normalize_text=False)
            self.assertEqual(result.lines[0].text,'中文 English')
            self.assertEqual(result.lines[0].rect.width,89)
            self.assertEqual(result.lines[0].words[0].text,'中')
            self.assertEqual(result.lines[0].polygon,((1.2,2.1),(90.0,2.0),(90.0,20.0),(1.0,20.0)))
            self.assertEqual(result.lines[0].words[0].polygon,((1.0,2.0),(12.0,2.0),(12.0,20.0),(1.0,20.0)))
            self.assertEqual(result.engine_language,'en-US')
            self.assertIn('RapidOCR',result.engine_name)
        with patch('core.ocr_backend.local_available',return_value=False), \
             patch('core.ocr_backend.recognize_image_ocr',return_value='native') as native:
            self.assertEqual(recognize_text(image,'ja-JP',strict_language=True),'native')
            self.assertEqual(native.call_args.args[1],'ja-JP')
            self.assertTrue(native.call_args.kwargs['strict_language'])

    def test_invalid_model_polygon_is_rejected_before_it_reaches_a_view(self):
        image=QImage(100,50,QImage.Format.Format_RGB32)
        fake=Mock()
        with patch('core.ocr_backend.local_available',return_value=True),patch('core.ocr_backend.client',return_value=fake):
            for polygon in ([[0,0],[1,1]],[[0,0],[1,float('nan')],[2,2]],[[0,0,0],[1,1],[2,2]]):
                fake.request.return_value={'lines':[{'text':'x','words':[],'polygon':polygon}]}
                with self.subTest(polygon=polygon),self.assertRaisesRegex(ValueError,'无效坐标'):
                    recognize_text(image)
