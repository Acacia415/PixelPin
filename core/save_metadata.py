"""Read the foreground filename context before this app opens capture windows."""
import ctypes
from ctypes import wintypes
from pathlib import Path
from core.windows import user32


def foreground_save_variables():
    if user32 is None:
        return {}
    user32.GetForegroundWindow.argtypes=[]
    user32.GetForegroundWindow.restype=wintypes.HWND
    user32.GetWindowTextW.argtypes=[wintypes.HWND,wintypes.LPWSTR,ctypes.c_int]
    user32.GetWindowTextW.restype=ctypes.c_int
    user32.GetWindowThreadProcessId.argtypes=[wintypes.HWND,ctypes.POINTER(wintypes.DWORD)]
    user32.GetWindowThreadProcessId.restype=wintypes.DWORD
    window=user32.GetForegroundWindow()
    title=ctypes.create_unicode_buffer(1024)
    user32.GetWindowTextW(window,title,len(title))
    result={'title':title.value,'process':''}
    pid=wintypes.DWORD()
    user32.GetWindowThreadProcessId(window,ctypes.byref(pid))
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.OpenProcess.argtypes=[wintypes.DWORD,wintypes.BOOL,wintypes.DWORD]
    kernel.OpenProcess.restype=wintypes.HANDLE
    kernel.QueryFullProcessImageNameW.argtypes=[wintypes.HANDLE,wintypes.DWORD,wintypes.LPWSTR,ctypes.POINTER(wintypes.DWORD)]
    kernel.QueryFullProcessImageNameW.restype=wintypes.BOOL
    kernel.CloseHandle.argtypes=[wintypes.HANDLE]
    kernel.CloseHandle.restype=wintypes.BOOL
    process=kernel.OpenProcess(0x1000,False,pid.value)
    if process:
        try:
            text=ctypes.create_unicode_buffer(32768)
            length=wintypes.DWORD(len(text))
            if kernel.QueryFullProcessImageNameW(process,0,text,ctypes.byref(length)):
                result['process']=Path(text.value).name
        finally:
            kernel.CloseHandle(process)
    return result
