"""Owned persistent OCR helper, finite requests and thread-safe model reuse."""
import atexit,base64,json,os,queue,subprocess,sys,threading,time
from pathlib import Path

class LocalOcrClient:
    def __init__(self):
        self.process=None
        self.responses=queue.Queue()
        self.lock=threading.Lock()
        self.state_lock=threading.Lock()
        self.closed=False
        self.sequence=0
        self.warm_thread=None

    def start(self):
        with self.state_lock:
            self._start()

    def _start(self):
        if self.closed:
            raise RuntimeError('本地文字识别已关闭')
        if self.process is not None and self.process.poll() is None:
            return
        from utils.settings import data_directory
        from utils.storage_policy import is_frozen_app, require_storage_path
        work=require_storage_path(data_directory().parent/'work'/'local-ocr','本地识别缓存')
        work.mkdir(parents=True,exist_ok=True)
        env=os.environ.copy()
        if is_frozen_app():
            exe=require_storage_path(Path(sys.executable),'本地识别运行时')
            cmd=[str(exe),'--internal-ocr-worker','--parent-pid',str(os.getpid())]
        else:
            root=Path(__file__).resolve().parents[1]
            python=require_storage_path(
                Path(getattr(sys,'_base_executable',sys.executable)).with_name('python.exe'),
                '本地识别运行时',
            )
            packages=Path(sys.prefix)/'Lib'/'site-packages'
            search=[str(root),str(packages),*filter(None,env.get('PYTHONPATH','').split(os.pathsep))]
            for path in search:
                require_storage_path(path,'本地识别依赖路径')
            env['PYTHONPATH']=os.pathsep.join(dict.fromkeys(search))
            cmd=[str(python),'-u','-B','-m','core.local_ocr_worker','--parent-pid',str(os.getpid())]
        env.update(PYTHONUTF8='1',
            PYTHONDONTWRITEBYTECODE='1',TEMP=str(work),TMP=str(work),
            XDG_CACHE_HOME=str(work/'cache'),APPDATA=str(work/'profile'/'Roaming'),
            LOCALAPPDATA=str(work/'profile'/'Local'),HF_HOME=str(work/'cache'/'huggingface'),
            MODELSCOPE_CACHE=str(work/'cache'/'modelscope'),TORCH_HOME=str(work/'cache'/'torch'))
        self.responses=queue.Queue()
        responses=self.responses
        process=subprocess.Popen(cmd,
            cwd=work,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,
            text=True,encoding='utf-8',bufsize=1,
            creationflags=subprocess.CREATE_NO_WINDOW|subprocess.BELOW_NORMAL_PRIORITY_CLASS)
        self.process=process
        def read():
            try:
                for line in process.stdout:
                    responses.put(json.loads(line))
            except (ValueError,OSError):
                pass
            finally:
                responses.put({'id':None,'error':'本地识别进程已结束'})
        threading.Thread(target=read,daemon=True).start()

    def request(self,payload,timeout=30.0,cancelled=lambda:False):
        deadline=time.monotonic()+timeout
        while not self.lock.acquire(timeout=.05):
            if cancelled() or self.closed:
                raise RuntimeError('文字识别已取消')
            if time.monotonic()>=deadline:
                raise TimeoutError('文字识别队列等待超时')
        try:
            if cancelled() or self.closed:
                raise RuntimeError('文字识别已取消')
            self.start()
            self.sequence+=1
            request_id=self.sequence
            process=self.process
            if process is None or self.closed:
                raise RuntimeError('文字识别已取消')
            self._send(process,json.dumps(dict(payload,id=request_id))+'\n',deadline,cancelled)
            while time.monotonic()<deadline:
                if cancelled() or self.closed:
                    raise RuntimeError('文字识别已取消')
                try:
                    response=self.responses.get(timeout=.1)
                except queue.Empty:
                    continue
                if response.get('id') not in (request_id,None):
                    continue
                if response.get('error'):
                    raise RuntimeError(response['error'])
                return response
            self.stop_process(expected=process)
            raise TimeoutError('本地文字识别超时，请缩小选区后重试。')
        finally:
            self.lock.release()

    def _send(self,process,message,deadline,cancelled):
        # A full pipe can block even before the response deadline loop begins.
        # A partially sent JSON record cannot be reused after cancellation.
        finished=threading.Event()
        errors=[]
        def write():
            try:
                process.stdin.write(message)
                process.stdin.flush()
            except (OSError,ValueError) as exc:
                errors.append(exc)
            finally:
                finished.set()
        threading.Thread(target=write,daemon=True).start()
        while True:
            if cancelled() or self.closed:
                self.stop_process(expected=process)
                raise RuntimeError('文字识别已取消')
            remaining=deadline-time.monotonic()
            if remaining<=0:
                self.stop_process(expected=process)
                raise TimeoutError('本地文字识别超时，请缩小选区后重试。')
            if finished.wait(min(.05,remaining)):
                break
        if errors:
            self.stop_process(expected=process)
            raise RuntimeError('文字识别已取消' if self.closed else '本地识别进程通信失败') from errors[0]

    def prewarm(self):
        if self.closed or self.warm_thread is not None:
            return
        def warm():
            try:
                self.request({'operation':'warmup'})
            except (OSError,ValueError,RuntimeError,TimeoutError):
                pass
        self.warm_thread=threading.Thread(target=warm,daemon=True)
        self.warm_thread.start()

    def stop_process(self,expected=None):
        with self.state_lock:
            if expected is not None and self.process is not expected:
                return
            process,self.process=self.process,None
        if process is None:
            return
        if process.poll() is None:
            process.kill()
        process.wait(timeout=2)
        for stream in (process.stdin,process.stdout):
            if stream is not None:
                try:
                    stream.close()
                except (OSError,ValueError):
                    pass

    def shutdown(self):
        with self.state_lock:
            self.closed=True
        self.stop_process()

_CLIENT=None
_GUARD=threading.Lock()

def client():
    global _CLIENT
    with _GUARD:
        if _CLIENT is None or _CLIENT.closed:
            _CLIENT=LocalOcrClient()
        return _CLIENT

def shutdown_local_ocr():
    if _CLIENT is not None:
        _CLIENT.shutdown()

atexit.register(shutdown_local_ocr)
