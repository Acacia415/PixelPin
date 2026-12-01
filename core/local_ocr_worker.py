"""Private cached CPU OCR process. JSON lines / in-memory PNG, no runtime network."""
import argparse,base64,contextlib,ctypes,io,json,os,socket,sys,threading
from ctypes import wintypes
from core.ocr_model_store import model_paths

def watch_parent(pid):
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.OpenProcess.argtypes=[wintypes.DWORD,wintypes.BOOL,wintypes.DWORD]
    kernel.OpenProcess.restype=wintypes.HANDLE
    kernel.WaitForSingleObject.argtypes=[wintypes.HANDLE,wintypes.DWORD]
    kernel.WaitForSingleObject.restype=wintypes.DWORD
    kernel.CloseHandle.argtypes=[wintypes.HANDLE]
    handle=kernel.OpenProcess(0x00100000,False,pid)
    if not handle:
        os._exit(1)
    def wait():
        outcome=kernel.WaitForSingleObject(handle,0xffffffff)
        kernel.CloseHandle(handle)
        if outcome==0:
            os._exit(0)
    threading.Thread(target=wait,daemon=True).start()

def no_network(*args,**kwargs):
    raise RuntimeError('本地识别不允许发起网络连接')

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--parent-pid',type=int,required=True)
    args=parser.parse_args()
    watch_parent(args.parent_pid)
    socket.create_connection=no_network
    socket.socket.connect=no_network
    engine=None
    for line in sys.stdin:
        request={}
        try:
            request=json.loads(line)
            if engine is None:
                with contextlib.redirect_stdout(sys.stderr or io.StringIO()):
                    import onnxruntime
                    onnxruntime.disable_telemetry_events()
                    from rapidocr import RapidOCR
                    paths=model_paths(verify=True)
                    engine=RapidOCR(params={
                        'Global.model_root_dir':str(next(iter(paths.values())).parent),
                        'Global.log_level':'warning','Global.return_word_box':True,
                        'Global.return_single_char_box':True,
                        'EngineConfig.onnxruntime.intra_op_num_threads':2,
                        'EngineConfig.onnxruntime.inter_op_num_threads':1,
                        'Det.model_path':str(paths['PP-OCRv6_det_small.onnx']),
                        'Rec.model_path':str(paths['PP-OCRv6_rec_small.onnx']),
                        'Cls.model_path':str(paths['ch_ppocr_mobile_v2.0_cls_mobile.onnx']),
                    })
            from PIL import Image,ImageDraw,ImageFont
            if request.get('operation')=='warmup':
                image=Image.new('RGB',(256,64),'white')
                ImageDraw.Draw(image).text((12,12),'PixelPin 012345',font=ImageFont.load_default(size=24),fill='black')
            else:
                image=Image.open(io.BytesIO(base64.b64decode(request['png'],validate=True))).convert('RGB')
            with contextlib.redirect_stdout(sys.stderr or io.StringIO()):
                output=engine(image)
            rows=[]
            for index,text in enumerate(output.txts or ()):
                words=[]
                if index<len(output.word_results):
                    for word,score,box in output.word_results[index]:
                        if box is not None:
                            words.append({'text':word,'polygon':box.tolist() if hasattr(box,'tolist') else box})
                rows.append({'text':text,'polygon':output.boxes[index].tolist(),'words':words})
            result={'id':request['id'],'pid':os.getpid(),'lines':rows,'width':image.width,'height':image.height}
        except Exception as exc:
            result={'id':request.get('id'),'error':str(exc)[:600]}
        sys.stdout.write(json.dumps(result,ensure_ascii=False)+'\n')
        sys.stdout.flush()

if __name__=='__main__':
    main()
