"""Windows file dialogs for image and recording export on D:."""
from __future__ import annotations

import ctypes as ct
from contextlib import contextmanager
from ctypes import wintypes
import logging
from pathlib import Path
from uuid import UUID

from core.image_export import IMAGE_FILTERS, normalize_image_format
from core.save_paths import validate_filename

_SAVE = ('C0B4E2F3-BA21-4773-8DBA-335EC946EB8B', '84BCCD23-5FDE-4CDB-AEA4-AF64B83D78AB')
_OPEN = ('DC1C5A9C-E88A-4DDE-A5A1-60F82A20AEF7', 'D57C7288-D4AD-4768-BE02-9D969532D960')
_SHELL_ITEM = '43826D1E-E718-42EE-BC55-A1E261C37BFE'
_CLIENT = '0192CFB9-F061-49C1-B40B-598C820CD3B1'
_CANCELLED = 0x800704C7

_PTR = ct.c_void_p
_OUT = ct.POINTER(_PTR)
_WIDE = ct.c_wchar_p
_UINT = ct.c_uint
_HR = ct.c_long
_BASE_OPTIONS = 0x8 | 0x40 | 0x800 | 0x02000000  # NoChangeDir, ForceFileSystem, PathMustExist, DontAddToRecent
_SAVE_OPTIONS = _BASE_OPTIONS | 0x2 | 0x4 | 0x8000 | 0x10000
_FOLDER_OPTIONS = _BASE_OPTIONS | 0x20
_PDF_FILTER = 'PDF 文档 (*.pdf)'
_RECORDING_FILTERS = {
    'mp4': 'MP4 (*.mp4)',
    'gif': 'GIF (*.gif)',
    'webp': 'WEBP (*.webp)',
}
_RECORDING_SAVE_FLAGS = (
    0x00080000  # OFN_EXPLORER
    | 0x00000008  # OFN_NOCHANGEDIR
    | 0x00000800  # OFN_PATHMUSTEXIST
    | 0x00000002  # OFN_OVERWRITEPROMPT
    | 0x00010000  # OFN_NOTESTFILECREATE
    | 0x02000000  # OFN_DONTADDTORECENT
)


class _FilterSpec(ct.Structure):
    _fields_ = [('name', _WIDE), ('pattern', _WIDE)]


class _OpenFileName(ct.Structure):
    _fields_ = [
        ('lStructSize', wintypes.DWORD), ('hwndOwner', _PTR), ('hInstance', _PTR),
        ('lpstrFilter', _PTR), ('lpstrCustomFilter', _PTR), ('nMaxCustFilter', wintypes.DWORD),
        ('nFilterIndex', wintypes.DWORD), ('lpstrFile', _PTR), ('nMaxFile', wintypes.DWORD),
        ('lpstrFileTitle', _PTR), ('nMaxFileTitle', wintypes.DWORD), ('lpstrInitialDir', _WIDE),
        ('lpstrTitle', _WIDE), ('Flags', wintypes.DWORD), ('nFileOffset', wintypes.WORD),
        ('nFileExtension', wintypes.WORD), ('lpstrDefExt', _WIDE), ('lCustData', ct.c_ssize_t),
        ('lpfnHook', _PTR), ('lpTemplateName', _WIDE), ('pvReserved', _PTR),
        ('dwReserved', wintypes.DWORD), ('FlagsEx', wintypes.DWORD),
    ]


def _guid(value):
    return (ct.c_ubyte * 16).from_buffer_copy(UUID(value).bytes_le)


def _check(result, action):
    if result < 0:
        raise OSError(f'{action} (0x{result & 0xFFFFFFFF:08X})')


def _method(instance, slot, result, *types):
    table = ct.cast(instance, ct.POINTER(ct.POINTER(_PTR))).contents
    return ct.WINFUNCTYPE(result, _PTR, *types)(table[slot])


def _call(instance, slot, action, types=(), args=()):
    _check(_method(instance, slot, _HR, *types)(instance, *args), action)


def _release(instance):
    if instance:
        _method(instance, 2, _UINT)(instance)


def _drive_path(path):
    from utils.storage_policy import require_storage_path

    return require_storage_path(path, '保存位置', require_absolute=True)


@contextmanager
def _dialog(interfaces, folder, options, title):
    ole = ct.OleDLL('ole32')
    shell = ct.OleDLL('shell32')
    ole.CoInitializeEx.argtypes = [_PTR, _UINT]
    ole.CoCreateInstance.argtypes = [_PTR, _PTR, _UINT, _PTR, _OUT]
    ole.CoUninitialize.restype = None
    ole.CoTaskMemFree.argtypes = [_PTR]
    ole.CoTaskMemFree.restype = None
    shell.SHCreateItemFromParsingName.argtypes = [_WIDE, _PTR, _PTR, _OUT]
    ole.CoInitializeEx(None, 2)  # COINIT_APARTMENTTHREADED
    dialog, start = _PTR(), _PTR()
    try:
        ole.CoCreateInstance(_guid(interfaces[0]), None, 1, _guid(interfaces[1]), ct.byref(dialog))
        _call(dialog, 24, '设置窗口状态标识失败', (_PTR,), (_guid(_CLIENT),))  # SetClientGuid
        _call(dialog, 9, '设置系统对话框选项失败', (_UINT,), (options,))  # SetOptions
        shell.SHCreateItemFromParsingName(str(folder), None, _guid(_SHELL_ITEM), ct.byref(start))
        _call(dialog, 12, '设置起始目录失败', (_PTR,), (start,))  # SetFolder
        _call(dialog, 17, '设置对话框标题失败', (_WIDE,), (title,))  # SetTitle
        yield dialog, ole
    finally:
        _release(start)
        _release(dialog)
        ole.CoUninitialize()


def _selected_path(dialog, ole, owner):
    hr = _method(dialog, 3, _HR, _PTR)(dialog, owner)  # Show
    item, display = _PTR(), _PTR()
    try:
        if hr & 0xFFFFFFFF == _CANCELLED:
            return None
        _check(hr, '打开系统对话框失败')
        _call(dialog, 20, '读取选择失败', (_OUT,), (ct.byref(item),))  # GetResult
        _call(item, 5, '读取文件位置失败', (_UINT, _OUT), (0x80058000, ct.byref(display)))
        return _drive_path(ct.wstring_at(display))
    finally:
        ole.CoTaskMemFree(display)
        _release(item)
        # Only clear this application's GUID, never shared shell history.
        try:
            _call(dialog, 25, '清理系统对话框状态失败')
        except OSError as exc:
            logging.getLogger(__name__).warning('%s', exc)


def validate_save_selection(path, formats) -> Path:
    """Validate the actual name confirmed by the system dialog."""
    selected = _drive_path(path)
    validate_filename(selected.name)
    if selected.is_dir():
        raise ValueError("请选择文件名")
    if normalize_image_format(selected.suffix) not in formats:
        raise ValueError("保存文件的扩展名与可用格式不一致")
    return selected


def pick_save_path(initial, format_name, *, owner=None, formats=None):
    """Return a validated path and filter; cancel returns an empty pair."""
    initial = _drive_path(initial)
    filters = dict(IMAGE_FILTERS)
    filters['pdf'] = _PDF_FILTER
    formats = tuple(dict.fromkeys(normalize_image_format(fmt) for fmt in (formats or IMAGE_FILTERS)))
    format_name = normalize_image_format(format_name)
    if format_name not in formats or any(fmt not in filters for fmt in formats):
        raise ValueError("系统保存窗口的格式无效")
    first = formats.index(format_name) + 1
    choices = (_FilterSpec * len(formats))(*[
        _FilterSpec(filters[fmt], filters[fmt].split('(', 1)[1][:-1].replace(' ', ';'))
        for fmt in formats
    ])
    with _dialog(_SAVE, initial.parent, _SAVE_OPTIONS, '保存截图') as (dialog, ole):
        _call(dialog, 4, '设置保存格式失败', (_UINT, ct.POINTER(_FilterSpec)), (len(choices), choices))
        _call(dialog, 5, '设置初始格式失败', (_UINT,), (first,))
        _call(dialog, 15, '设置初始文件名失败', (_WIDE,), (initial.stem,))
        _call(dialog, 22, '设置默认扩展名失败', (_WIDE,), (format_name,))
        path = _selected_path(dialog, ole, owner)
        if path is None:
            return '', ''
        index = _UINT()
        _call(dialog, 6, '读取保存格式失败', (ct.POINTER(_UINT),), (ct.byref(index),))
        if not 1 <= index.value <= len(formats):
            raise ValueError('无法识别系统对话框选择的格式')
        selected = validate_save_selection(path, formats)
        return str(selected), filters[formats[index.value - 1]]


def pick_save_directory(initial, *, owner=None):
    initial = _drive_path(initial)
    with _dialog(_OPEN, initial, _FOLDER_OPTIONS, '选择保存目录') as (dialog, ole):
        return _selected_path(dialog, ole, owner)


def pick_recording_save_path(initial, format_name, *, owner=None) -> Path | None:
    """Choose an MP4, GIF or WebP target in the native Windows recording dialog."""
    initial = _drive_path(initial)
    formats = tuple(_RECORDING_FILTERS)
    if format_name not in formats:
        raise ValueError('不支持的录屏保存格式')
    folder = next(parent for parent in initial.parents if parent.is_dir())
    filter_text = ''.join(f'{label}\0*.{suffix}\0' for suffix, label in _RECORDING_FILTERS.items())
    filters = ct.create_unicode_buffer(filter_text)
    filename = ct.create_unicode_buffer(initial.stem, 32768)
    options = _OpenFileName(
        lStructSize=ct.sizeof(_OpenFileName), hwndOwner=owner,
        lpstrFilter=ct.addressof(filters), nFilterIndex=formats.index(format_name) + 1,
        lpstrFile=ct.addressof(filename), nMaxFile=len(filename),
        lpstrInitialDir=str(folder), lpstrTitle='保存录制', Flags=_RECORDING_SAVE_FLAGS,
    )
    common_dialog = ct.WinDLL('comdlg32')
    save = common_dialog.GetSaveFileNameW
    save.argtypes = [ct.POINTER(_OpenFileName)]
    save.restype = wintypes.BOOL
    if not save(ct.byref(options)):
        extended_error = common_dialog.CommDlgExtendedError
        extended_error.restype = wintypes.DWORD
        error = extended_error()
        if error:
            raise OSError(f'打开系统保存框失败 (0x{error:04X})')
        return None
    if not 1 <= options.nFilterIndex <= len(formats):
        raise ValueError('无法识别系统对话框选择的格式')
    chosen = _drive_path(filename.value)
    if chosen.suffix:
        return validate_save_selection(chosen, formats)

    # The native default extension can truncate WebP. Apply the selected suffix here.
    if chosen.is_dir():
        raise ValueError('请选择文件名')
    selected = validate_save_selection(chosen.with_suffix(f'.{formats[options.nFilterIndex - 1]}'), formats)
    if selected.exists():
        confirm = ct.WinDLL('user32').MessageBoxW
        confirm.argtypes = [_PTR, _WIDE, _WIDE, wintypes.UINT]
        confirm.restype = ct.c_int
        if confirm(owner, f'已存在同名文件，是否覆盖？\n\n{selected.name}', '保存录制', 0x124) != 6:
            return None
    return selected
