"""Windows file selection, invoked only by an explicit save-notification click."""
import ctypes
from ctypes import wintypes
import os
from pathlib import Path


def locate_saved_file(path):
    from utils.storage_policy import require_storage_path
    target=require_storage_path(path,'保存文件')
    if not target.is_file():
        raise ValueError('保存文件不存在')
    if os.name!='nt':
        raise OSError('定位文件需要 Windows')
    shell=ctypes.WinDLL('shell32',use_last_error=True)
    ole=ctypes.WinDLL('ole32',use_last_error=True)
    ole.CoInitializeEx.argtypes=[ctypes.c_void_p,wintypes.DWORD]
    ole.CoInitializeEx.restype=ctypes.c_long
    ole.CoUninitialize.argtypes=[]
    ole.CoUninitialize.restype=None
    ole.CoTaskMemFree.argtypes=[ctypes.c_void_p]
    ole.CoTaskMemFree.restype=None
    shell.SHParseDisplayName.argtypes=[wintypes.LPCWSTR,ctypes.c_void_p,
                                    ctypes.POINTER(ctypes.c_void_p),wintypes.DWORD,ctypes.c_void_p]
    shell.SHParseDisplayName.restype=ctypes.c_long
    shell.SHOpenFolderAndSelectItems.argtypes=[ctypes.c_void_p,wintypes.UINT,ctypes.c_void_p,wintypes.DWORD]
    shell.SHOpenFolderAndSelectItems.restype=ctypes.c_long
    initialized=ole.CoInitializeEx(None,2)
    if initialized<0 and initialized!=-2147417850: # RPC_E_CHANGED_MODE: existing apartment is usable.
        raise OSError(f'无法初始化文件定位：{initialized:#x}')
    pidl=ctypes.c_void_p()
    try:
        status=shell.SHParseDisplayName(str(target),None,ctypes.byref(pidl),0,None)
        if status<0 or not pidl.value:
            raise OSError(f'无法解析保存文件：{status:#x}')
        status=shell.SHOpenFolderAndSelectItems(pidl,0,None,0)
        if status<0:
            raise OSError(f'无法定位保存文件：{status:#x}')
    finally:
        if pidl.value:
            ole.CoTaskMemFree(pidl)
        if initialized>=0:
            ole.CoUninitialize()
