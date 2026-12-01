"""Clean-room Windows HDR / ACM display detection, R16G16B16A16_FLOAT capture, and scRGB-to-sRGB tone mapping."""
from __future__ import annotations

import ctypes
from ctypes import wintypes
from dataclasses import dataclass, replace
import logging
import time
from typing import Any, cast

import numpy as np
from PySide6.QtGui import QImage

log = logging.getLogger(__name__)

DXGI_FORMAT_R16G16B16A16_FLOAT = 10
DXGI_FORMAT_B8G8R8A8_UNORM = 87

# DXGI_COLOR_SPACE_TYPE values indicating active HDR PQ output (REA 0x1800026b0: (cs - 12 & ~2) == 0)
DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 = 12
DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020 = 14

CONVERT_NONE = 0
CONVERT_LINEAR_TO_SRGB = 1
CONVERT_TONEMAP_SIMPLE = 2
CONVERT_TONEMAP_ACES_FILM = 3

HDR_FILTER_CHOICES: tuple[tuple[str, int], ...] = (
    ("标准", CONVERT_TONEMAP_SIMPLE),
    ("视频", CONVERT_TONEMAP_ACES_FILM),
)

QDC_ONLY_ACTIVE_PATHS = 2
DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME = 1
DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO = 9
DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL = 11


@dataclass(frozen=True)
class DisplayHdrInfo:
    device_name: str
    advanced_color: bool = False
    hdr_enabled: bool = False
    sdr_white_nits: float = 80.0
    paper_white_nits: float = 80.0
    max_luminance_nits: float = 1000.0
    hdr_filter: int = CONVERT_TONEMAP_SIMPLE

    @property
    def convert_type(self) -> int:
        if self.hdr_enabled:
            if self.hdr_filter == CONVERT_TONEMAP_ACES_FILM:
                return CONVERT_TONEMAP_ACES_FILM
            return CONVERT_TONEMAP_SIMPLE
        if self.advanced_color:
            return CONVERT_LINEAR_TO_SRGB
        return CONVERT_NONE

    @property
    def white_adjust(self) -> float:
        if self.convert_type not in (CONVERT_TONEMAP_SIMPLE, CONVERT_TONEMAP_ACES_FILM):
            return 1.0
        return max(float(self.sdr_white_nits) / max(float(self.paper_white_nits), 1.0), 0.001)

    @property
    def max_linear_ceiling(self) -> float:
        return max(float(self.max_luminance_nits), 1000.0) / 1000.0

    def with_filter(self, hdr_filter: int) -> DisplayHdrInfo:
        normalized = (
            CONVERT_TONEMAP_ACES_FILM
            if int(hdr_filter) == CONVERT_TONEMAP_ACES_FILM
            else CONVERT_TONEMAP_SIMPLE
        )
        if self.hdr_filter == normalized:
            return self
        return replace(self, hdr_filter=normalized)


class _LUID(ctypes.Structure):
    _fields_ = [("LowPart", wintypes.DWORD), ("HighPart", wintypes.LONG)]


class _DISPLAYCONFIG_RATIONAL(ctypes.Structure):
    _fields_ = [("Numerator", wintypes.UINT), ("Denominator", wintypes.UINT)]


class _DISPLAYCONFIG_PATH_SOURCE_INFO(ctypes.Structure):
    _fields_ = [
        ("adapterId", _LUID),
        ("id", wintypes.UINT),
        ("modeInfoIdx", wintypes.UINT),
        ("statusFlags", wintypes.UINT),
    ]


class _DISPLAYCONFIG_PATH_TARGET_INFO(ctypes.Structure):
    _fields_ = [
        ("adapterId", _LUID),
        ("id", wintypes.UINT),
        ("modeInfoIdx", wintypes.UINT),
        ("outputTechnology", wintypes.UINT),
        ("rotation", wintypes.UINT),
        ("scaling", wintypes.UINT),
        ("refreshRate", _DISPLAYCONFIG_RATIONAL),
        ("scanLineOrdering", wintypes.UINT),
        ("targetAvailable", wintypes.BOOL),
        ("statusFlags", wintypes.UINT),
    ]


class _DISPLAYCONFIG_PATH_INFO(ctypes.Structure):
    _fields_ = [
        ("sourceInfo", _DISPLAYCONFIG_PATH_SOURCE_INFO),
        ("targetInfo", _DISPLAYCONFIG_PATH_TARGET_INFO),
        ("flags", wintypes.UINT),
    ]


class _DISPLAYCONFIG_MODE_INFO(ctypes.Structure):
    _fields_ = [
        ("infoType", wintypes.UINT),
        ("id", wintypes.UINT),
        ("adapterId", _LUID),
        ("pad", ctypes.c_byte * 48),
    ]


class _DISPLAYCONFIG_DEVICE_INFO_HEADER(ctypes.Structure):
    _fields_ = [
        ("type", ctypes.c_int),
        ("size", wintypes.UINT),
        ("adapterId", _LUID),
        ("id", wintypes.UINT),
    ]


class _DISPLAYCONFIG_SOURCE_DEVICE_NAME(ctypes.Structure):
    _fields_ = [
        ("header", _DISPLAYCONFIG_DEVICE_INFO_HEADER),
        ("viewGdiDeviceName", wintypes.WCHAR * 32),
    ]


class _DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO(ctypes.Structure):
    _fields_ = [
        ("header", _DISPLAYCONFIG_DEVICE_INFO_HEADER),
        ("value", wintypes.UINT),
        ("colorEncoding", ctypes.c_int),
        ("bitsPerColorChannel", wintypes.UINT),
    ]


class _DISPLAYCONFIG_SDR_WHITE_LEVEL(ctypes.Structure):
    _fields_ = [
        ("header", _DISPLAYCONFIG_DEVICE_INFO_HEADER),
        ("SDRWhiteLevel", wintypes.ULONG),
    ]


class _DXGI_OUTPUT_DESC1(ctypes.Structure):
    _fields_ = [
        ("DeviceName", wintypes.WCHAR * 32),
        ("DesktopCoordinates", wintypes.RECT),
        ("AttachedToDesktop", wintypes.BOOL),
        ("Rotation", wintypes.UINT),
        ("Monitor", wintypes.HMONITOR),
        ("BitsPerColor", wintypes.UINT),
        ("ColorSpace", wintypes.UINT),
        ("RedPrimary", ctypes.c_float * 2),
        ("GreenPrimary", ctypes.c_float * 2),
        ("BluePrimary", ctypes.c_float * 2),
        ("WhitePoint", ctypes.c_float * 2),
        ("MinLuminance", ctypes.c_float),
        ("MaxLuminance", ctypes.c_float),
        ("MaxFullFrameLuminance", ctypes.c_float),
    ]


def _query_dxgi_hdr_outputs() -> dict[str, tuple[bool, float]]:
    """Return {device_name_casefold: (hdr_enabled, max_luminance_nits)} via IDXGIOutput6.GetDesc1."""
    result: dict[str, tuple[bool, float]] = {}
    try:
        import comtypes
        from dxcam._libs.dxgi import IDXGIOutput5
        from dxcam.util.io import enum_dxgi_adapters, enum_dxgi_outputs

        class IDXGIOutput6(IDXGIOutput5):
            _iid_ = comtypes.GUID("{068346e8-aaec-4b84-add7-137f513f77a1}")
            _methods_ = [
                comtypes.STDMETHOD(comtypes.HRESULT, "GetDesc1", [ctypes.POINTER(_DXGI_OUTPUT_DESC1)]),
                comtypes.STDMETHOD(comtypes.HRESULT, "CheckHardwareCompositionSupport", [ctypes.POINTER(wintypes.UINT)]),
            ]

        for adapter in enum_dxgi_adapters():
            for out in enum_dxgi_outputs(adapter):
                try:
                    out6 = out.QueryInterface(IDXGIOutput6)
                    desc1 = _DXGI_OUTPUT_DESC1()
                    out6.GetDesc1(ctypes.byref(desc1))
                    name = desc1.DeviceName.casefold()
                    is_hdr = int(desc1.ColorSpace) in (
                        DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020,
                        DXGI_COLOR_SPACE_RGB_STUDIO_G2084_NONE_P2020,
                    )
                    max_lum = max(float(desc1.MaxLuminance), 1000.0)
                    result[name] = (is_hdr, max_lum)
                except Exception:
                    continue
    except Exception:
        log.debug("DXGI HDR output query skipped", exc_info=True)
    return result


def query_display_hdr_info() -> dict[str, DisplayHdrInfo]:
    """Query per-display Windows Advanced Color, HDR PQ state, and SDR white level in nits."""
    infos: dict[str, DisplayHdrInfo] = {}
    try:
        user32 = ctypes.windll.user32
    except AttributeError:
        return infos

    dxgi_map = _query_dxgi_hdr_outputs()
    try:
        num_paths = wintypes.UINT(0)
        num_modes = wintypes.UINT(0)
        if user32.GetDisplayConfigBufferSizes(
            QDC_ONLY_ACTIVE_PATHS, ctypes.byref(num_paths), ctypes.byref(num_modes)
        ) != 0:
            return infos
        if num_paths.value == 0:
            return infos
        paths = (_DISPLAYCONFIG_PATH_INFO * num_paths.value)()
        modes = (_DISPLAYCONFIG_MODE_INFO * max(1, num_modes.value))()
        if user32.QueryDisplayConfig(
            QDC_ONLY_ACTIVE_PATHS,
            ctypes.byref(num_paths),
            paths,
            ctypes.byref(num_modes),
            modes,
            None,
        ) != 0:
            return infos

        for i in range(num_paths.value):
            path = paths[i]
            src_name = _DISPLAYCONFIG_SOURCE_DEVICE_NAME()
            src_name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME
            src_name.header.size = ctypes.sizeof(src_name)
            src_name.header.adapterId = path.sourceInfo.adapterId
            src_name.header.id = path.sourceInfo.id
            if user32.DisplayConfigGetDeviceInfo(ctypes.byref(src_name.header)) != 0:
                continue
            gdi_name = src_name.viewGdiDeviceName
            if not gdi_name:
                continue
            key = gdi_name.casefold()

            adv = _DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO()
            adv.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO
            adv.header.size = ctypes.sizeof(adv)
            adv.header.adapterId = path.targetInfo.adapterId
            adv.header.id = path.targetInfo.id
            advanced_color = False
            sdr_white_nits = 80.0
            if user32.DisplayConfigGetDeviceInfo(ctypes.byref(adv.header)) == 0:
                # Bit 0: advancedColorSupported, Bit 1: advancedColorEnabled
                advanced_color = bool((adv.value & 0x1) and (adv.value & 0x2))
                if advanced_color:
                    sdr_white_nits = 240.0
                    sdr = _DISPLAYCONFIG_SDR_WHITE_LEVEL()
                    sdr.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL
                    sdr.header.size = ctypes.sizeof(sdr)
                    sdr.header.adapterId = path.targetInfo.adapterId
                    sdr.header.id = path.targetInfo.id
                    if user32.DisplayConfigGetDeviceInfo(ctypes.byref(sdr.header)) == 0 and sdr.SDRWhiteLevel > 0:
                        sdr_white_nits = float(round((float(sdr.SDRWhiteLevel) / 1000.0) * 80.0))

            dxgi_hdr, max_lum = dxgi_map.get(key, (advanced_color, 1000.0))
            hdr_enabled = bool(advanced_color and dxgi_hdr)
            infos[key] = DisplayHdrInfo(
                device_name=gdi_name,
                advanced_color=advanced_color,
                hdr_enabled=hdr_enabled,
                sdr_white_nits=sdr_white_nits if advanced_color else 80.0,
                paper_white_nits=80.0,
                max_luminance_nits=max_lum,
            )
    except Exception:
        log.debug("QueryDisplayConfig HDR inspection failed", exc_info=True)
    return infos


def has_hdr_monitor() -> bool:
    """Return True when at least one active display supports or enables Windows HDR / Advanced Color."""
    try:
        user32 = ctypes.windll.user32
    except AttributeError:
        return False
    try:
        num_paths = wintypes.UINT(0)
        num_modes = wintypes.UINT(0)
        if user32.GetDisplayConfigBufferSizes(
            QDC_ONLY_ACTIVE_PATHS, ctypes.byref(num_paths), ctypes.byref(num_modes)
        ) != 0 or num_paths.value == 0:
            return False
        paths = (_DISPLAYCONFIG_PATH_INFO * num_paths.value)()
        modes = (_DISPLAYCONFIG_MODE_INFO * max(1, num_modes.value))()
        if user32.QueryDisplayConfig(
            QDC_ONLY_ACTIVE_PATHS,
            ctypes.byref(num_paths),
            paths,
            ctypes.byref(num_modes),
            modes,
            None,
        ) != 0:
            return False
        for i in range(num_paths.value):
            adv = _DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO()
            adv.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO
            adv.header.size = ctypes.sizeof(adv)
            adv.header.adapterId = paths[i].targetInfo.adapterId
            adv.header.id = paths[i].targetInfo.id
            if user32.DisplayConfigGetDeviceInfo(ctypes.byref(adv.header)) == 0 and (adv.value & 0x1):
                return True
    except Exception:
        log.debug("has_hdr_monitor query failed", exc_info=True)
    return False


_LUT_CACHE: dict[tuple[int, float, float, float], np.ndarray] = {}


def _linear_to_srgb_u8(linear_rgb: np.ndarray) -> np.ndarray:
    clamped = np.clip(linear_rgb, 0.0, 1.0)
    srgb = np.where(
        clamped <= 0.0031308,
        clamped * 12.92,
        1.055 * np.power(np.maximum(clamped, 0.0031308), 1.0 / 2.4) - 0.055,
    )
    return np.clip(np.rint(srgb * 255.0), 0.0, 255.0).astype(np.uint8)


def _linear_to_st2084(linear_val: np.ndarray) -> np.ndarray:
    m1 = 2610.0 / 16384.0
    m2 = 2523.0 / 32.0
    c1 = 3424.0 / 4096.0
    c2 = 2413.0 / 128.0
    c3 = 2392.0 / 128.0
    p = np.power(np.maximum(linear_val, 0.0), m1)
    return np.power((c1 + c2 * p) / (1.0 + c3 * p), m2)


def _st2084_to_linear(pq_val: np.ndarray) -> np.ndarray:
    m1 = 2610.0 / 16384.0
    m2 = 2523.0 / 32.0
    c1 = 3424.0 / 4096.0
    c2 = 2413.0 / 128.0
    c3 = 2392.0 / 128.0
    p = np.power(np.maximum(pq_val, 0.0), 1.0 / m2)
    denom = np.maximum(c2 - c3 * p, 1e-6)
    return np.power(np.maximum(p - c1, 0.0) / denom, 1.0 / m1)


def _aces_film_tonemap(linear_rgb: np.ndarray) -> np.ndarray:
    x = np.maximum(linear_rgb, 0.0)
    num = x * (2.51 * x + 0.03)
    den = x * (2.43 * x + 0.59) + 0.14
    return np.clip(num / np.maximum(den, 1e-6), 0.0, 1.0)


def _float16_to_srgb_lut(info: DisplayHdrInfo) -> np.ndarray:
    key = (
        info.convert_type,
        round(info.sdr_white_nits, 2),
        round(info.paper_white_nits, 2),
        round(info.max_luminance_nits, 1),
    )
    cached = _LUT_CACHE.get(key)
    if cached is not None:
        return cached
    bits = np.arange(65536, dtype=np.uint16)
    f32 = bits.view(np.float16).astype(np.float32)
    # Replace NaN / -Inf with 0.0 and +Inf with a large finite peak before white adjustment.
    clean = np.where(np.isnan(f32), 0.0, f32)
    clean = np.where(np.isposinf(clean), 10000.0, clean)
    clean = np.maximum(clean, 0.0)
    if info.convert_type == CONVERT_TONEMAP_SIMPLE:
        clean = clean / info.white_adjust
    elif info.convert_type == CONVERT_TONEMAP_ACES_FILM:
        clean = _aces_film_tonemap(clean / info.white_adjust)
    lut = _linear_to_srgb_u8(clean)
    if len(_LUT_CACHE) >= 16:
        _LUT_CACHE.clear()
    _LUT_CACHE[key] = lut
    return lut


def _apply_hdr_highlight_rolloff_inplace(rgba8: np.ndarray, u16: np.ndarray, info: DisplayHdrInfo) -> None:
    if info.convert_type != CONVERT_TONEMAP_SIMPLE:
        return
    ceiling = info.max_linear_ceiling
    raw_ceiling = ceiling * info.white_adjust
    ceil_u16 = int(np.float16(min(raw_ceiling, 65504.0)).view(np.uint16))
    rgb_u16 = u16[..., :3]
    # Fast SIMD scalar bound check: on standard SDR desktop content max <= white_adjust <= raw_ceiling,
    # avoiding any full-frame boolean mask allocation.
    if int(rgb_u16.max()) <= ceil_u16:
        return
    over = ((rgb_u16 < 0x7C00) & (rgb_u16 > ceil_u16)).any(axis=2)
    if not np.any(over):
        return
    hi_rgb = np.maximum(rgb_u16[over].view(np.float16).astype(np.float32), 0.0) / info.white_adjust
    c_max = np.max(hi_rgb, axis=1)
    valid = c_max > 1e-6
    if np.any(valid):
        pq_c = _linear_to_st2084(c_max[valid])
        pq_lim = float(_linear_to_st2084(np.array([ceiling], dtype=np.float32))[0])
        pq_mapped = np.clip(pq_c / max(pq_lim, 1e-6), 0.0, 1.0) * pq_lim
        lin_mapped = _st2084_to_linear(pq_mapped)
        hi_rgb[valid] *= (lin_mapped / c_max[valid])[:, None]
    mapped_u8 = _linear_to_srgb_u8(hi_rgb)
    over_slice = rgba8[over]
    over_slice[:, :3] = mapped_u8
    rgba8[over] = over_slice


def tone_map_float16_rgba_to_qimage(rgba16: np.ndarray, info: DisplayHdrInfo) -> QImage:
    """Fast contiguous LUT + Qt6 C++ AVX2 RGBA8888->RGB32 conversion to owned QImage."""
    if rgba16.ndim != 3 or rgba16.shape[2] < 4:
        raise ValueError(f"Expected (H, W, 4) float16 array, got shape={rgba16.shape}")
    u16 = rgba16.view(np.uint16)
    lut = _float16_to_srgb_lut(info)
    rgba8 = lut[u16]
    _apply_hdr_highlight_rolloff_inplace(rgba8, u16, info)
    rgba8[..., 3] = 255
    if not rgba8.flags.c_contiguous:
        rgba8 = np.ascontiguousarray(rgba8)
    h, w = rgba8.shape[:2]
    view = QImage(rgba8.data, w, h, rgba8.strides[0], QImage.Format.Format_RGBA8888)
    return view.convertToFormat(QImage.Format.Format_RGB32)


def tone_map_float16_rgba_to_bgra8(rgba16: np.ndarray, info: DisplayHdrInfo) -> np.ndarray:
    """Convert an (H, W, 4) float16/uint16 linear scRGB RGBA frame to contiguous uint8 BGRA."""
    if rgba16.ndim != 3 or rgba16.shape[2] < 3:
        raise ValueError(f"Expected (H, W, 4) float16 array, got shape={rgba16.shape}")
    u16 = rgba16.view(np.uint16)
    lut = _float16_to_srgb_lut(info)
    rgba8 = lut[u16[..., :3]]
    _apply_hdr_highlight_rolloff_inplace(rgba8, u16, info)
    h, w = u16.shape[:2]
    bgra = np.empty((h, w, 4), dtype=np.uint8)
    bgra[..., 0] = rgba8[..., 2]
    bgra[..., 1] = rgba8[..., 1]
    bgra[..., 2] = rgba8[..., 0]
    bgra[..., 3] = 255
    return bgra


class ColdStartFrameNotReadyError(RuntimeError):
    """Raised when DXGI desktop duplication has just been created and DWM has not presented a desktop frame yet."""


class Float16Duplicator:
    """Persistent DXGI R16G16B16A16_FLOAT desktop duplicator for HDR / ACM monitors."""

    def __init__(self, device: Any, output: Any) -> None:
        import comtypes
        from dxcam._libs.d3d11 import (
            D3D11_CPU_ACCESS_READ,
            D3D11_TEXTURE2D_DESC,
            D3D11_USAGE_STAGING,
            ID3D11Texture2D,
        )
        from dxcam._libs.dxgi import (
            DXGI_OUTDUPL_FLAG_NONE,
            IDXGIOutput5,
            IDXGIOutputDuplication,
            IDXGISurface,
        )

        self._comtypes = comtypes
        self._device = device
        self._output = output
        self._output.update_desc()
        self.width, self.height = self._output.resolution
        self.rotation_angle = self._output.rotation_angle
        surf_w, surf_h = self._output.surface_size

        self._duplicator = ctypes.POINTER(IDXGIOutputDuplication)()
        out5 = self._output.output.QueryInterface(IDXGIOutput5)
        formats = (ctypes.c_uint * 2)(DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_B8G8R8A8_UNORM)
        out5.DuplicateOutput1(
            ctypes.cast(self._device.device, ctypes.c_void_p),
            DXGI_OUTDUPL_FLAG_NONE,
            len(formats),
            formats,
            ctypes.byref(self._duplicator),
        )

        self._stage_format = DXGI_FORMAT_R16G16B16A16_FLOAT
        self._stage_tex = ctypes.POINTER(ID3D11Texture2D)()
        self._stage_surf = None
        self._alloc_staging(surf_w, surf_h, DXGI_FORMAT_R16G16B16A16_FLOAT)
        self._has_staged_frame = False
        self._last_hdr_info: DisplayHdrInfo | None = None
        self._last_image: QImage | None = None

    def _alloc_staging(self, surf_w: int, surf_h: int, dxgi_format: int) -> None:
        from dxcam._libs.d3d11 import (
            D3D11_CPU_ACCESS_READ,
            D3D11_TEXTURE2D_DESC,
            D3D11_USAGE_STAGING,
            ID3D11Texture2D,
        )
        from dxcam._libs.dxgi import IDXGISurface

        if self._stage_tex:
            try:
                self._stage_tex.Release()
            except Exception:
                pass
        desc = D3D11_TEXTURE2D_DESC()
        desc.Width = surf_w
        desc.Height = surf_h
        desc.MipLevels = 1
        desc.ArraySize = 1
        desc.Format = dxgi_format
        desc.SampleDesc.Count = 1
        desc.SampleDesc.Quality = 0
        desc.Usage = D3D11_USAGE_STAGING
        desc.BindFlags = 0
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ
        desc.MiscFlags = 0
        tex = ctypes.POINTER(ID3D11Texture2D)()
        self._device.device.CreateTexture2D(ctypes.byref(desc), None, ctypes.byref(tex))
        self._stage_tex = tex
        self._stage_surf = cast(Any, tex).QueryInterface(IDXGISurface)
        self._stage_format = dxgi_format

    def _decode_staged_surface(self, hdr_info: DisplayHdrInfo, *, verify_non_empty: bool = False) -> QImage:
        from dxcam._libs.dxgi import DXGI_MAPPED_RECT

        surf_w, surf_h = self._output.surface_size
        rect = DXGI_MAPPED_RECT()
        self._stage_surf.Map(ctypes.byref(rect), 1)
        try:
            pitch = int(rect.Pitch)
            raw_bytes = np.ctypeslib.as_array(
                ctypes.cast(rect.pBits, ctypes.POINTER(ctypes.c_ubyte)),
                shape=(surf_h * pitch,),
            )
            if self._stage_format == DXGI_FORMAT_R16G16B16A16_FLOAT:
                row_u16 = raw_bytes.view(np.uint16).reshape((surf_h, pitch // 2))
                rgba16 = row_u16[:, : surf_w * 4].reshape((surf_h, surf_w, 4)).copy()
                if verify_non_empty and int(rgba16.max()) == 0:
                    raise ColdStartFrameNotReadyError("DXGI HDR 首帧纹理尚未填充")
            else:
                row_u8 = raw_bytes.reshape((surf_h, pitch))
                bgra = row_u8[:, : surf_w * 4].reshape((surf_h, surf_w, 4)).copy()
                if verify_non_empty and int(bgra.max()) == 0:
                    raise ColdStartFrameNotReadyError("DXGI 首帧纹理尚未填充")
                rgba16 = None
        finally:
            self._stage_surf.Unmap()

        if rgba16 is not None:
            if self.rotation_angle == 90:
                rgba16 = np.rot90(rgba16, axes=(1, 0))
            elif self.rotation_angle == 180:
                rgba16 = np.rot90(rgba16, k=2, axes=(0, 1))
            elif self.rotation_angle == 270:
                rgba16 = np.rot90(rgba16, axes=(0, 1))
            return tone_map_float16_rgba_to_qimage(np.ascontiguousarray(rgba16), hdr_info)
        else:
            if self.rotation_angle == 90:
                bgra = np.ascontiguousarray(np.rot90(bgra, axes=(1, 0)))
            elif self.rotation_angle == 180:
                bgra = np.ascontiguousarray(np.rot90(bgra, k=2, axes=(0, 1)))
            elif self.rotation_angle == 270:
                bgra = np.ascontiguousarray(np.rot90(bgra, axes=(0, 1)))

        return QImage(bgra.data, bgra.shape[1], bgra.shape[0], bgra.strides[0], QImage.Format.Format_RGB32).copy()

    def warmup(self, hdr_info: DisplayHdrInfo, max_attempts: int = 4, timeout_ms: int = 25) -> bool:
        """Non-throwing background warm-up that stages a real desktop frame if DWM presents one."""
        if self._has_staged_frame and self._last_image is not None:
            return True
        try:
            from dxcam._libs.d3d11 import D3D11_TEXTURE2D_DESC, ID3D11Texture2D
            from dxcam._libs.dxgi import DXGI_ERROR_WAIT_TIMEOUT, DXGI_OUTDUPL_FRAME_INFO, IDXGIResource
            from dxcam.core.dxgi_errors import com_error_hresult_u32, hresult_u32

            wait_timeout_u32 = hresult_u32(DXGI_ERROR_WAIT_TIMEOUT)
            for _ in range(max(1, int(max_attempts))):
                info = DXGI_OUTDUPL_FRAME_INFO()
                res = ctypes.POINTER(IDXGIResource)()
                try:
                    self._duplicator.AcquireNextFrame(timeout_ms, ctypes.byref(info), ctypes.byref(res))
                except self._comtypes.COMError as ce:
                    if com_error_hresult_u32(ce) == wait_timeout_u32:
                        continue
                    return False
                try:
                    if int(getattr(info, "LastPresentTime", 0)) == 0:
                        continue
                    tex = cast(Any, res).QueryInterface(ID3D11Texture2D)
                    src_desc = D3D11_TEXTURE2D_DESC()
                    tex.GetDesc(ctypes.byref(src_desc))
                    surf_w, surf_h = self._output.surface_size
                    if int(src_desc.Format) != self._stage_format:
                        self._alloc_staging(surf_w, surf_h, int(src_desc.Format))
                    self._device.im_context.CopyResource(self._stage_tex, tex)
                    decoded = self._decode_staged_surface(hdr_info, verify_non_empty=True)
                    self._last_image = decoded
                    self._last_hdr_info = hdr_info
                    self._has_staged_frame = True
                    return True
                finally:
                    try:
                        self._duplicator.ReleaseFrame()
                    except Exception:
                        pass
        except Exception:
            log.debug("DXGI HDR warmup deferred", exc_info=True)
        return False

    def grab(self, hdr_info: DisplayHdrInfo) -> QImage:
        from dxcam._libs.d3d11 import D3D11_TEXTURE2D_DESC, ID3D11Texture2D
        from dxcam._libs.dxgi import DXGI_ERROR_WAIT_TIMEOUT, DXGI_OUTDUPL_FRAME_INFO, IDXGIResource
        from dxcam.core.dxgi_errors import com_error_hresult_u32, hresult_u32

        wait_timeout_u32 = hresult_u32(DXGI_ERROR_WAIT_TIMEOUT)
        was_cold = not self._has_staged_frame
        acquired = False
        attempts = 1 if self._has_staged_frame else 16
        timeout_ms = 0 if self._has_staged_frame else 20

        for _ in range(attempts):
            info = DXGI_OUTDUPL_FRAME_INFO()
            res = ctypes.POINTER(IDXGIResource)()
            try:
                self._duplicator.AcquireNextFrame(timeout_ms, ctypes.byref(info), ctypes.byref(res))
            except self._comtypes.COMError as ce:
                hr = com_error_hresult_u32(ce)
                if hr == wait_timeout_u32:
                    if self._has_staged_frame:
                        break
                    time.sleep(0.01)
                    continue
                raise
            try:
                # Per DXGI_OUTDUPL_FRAME_INFO contract, LastPresentTime == 0 indicates a mouse-only update
                # whose ppDesktopResource contains no valid desktop image (all-zero blank texture).
                if int(getattr(info, "LastPresentTime", 0)) == 0:
                    if self._has_staged_frame:
                        break
                    time.sleep(0.01)
                    continue
                tex = cast(Any, res).QueryInterface(ID3D11Texture2D)
                src_desc = D3D11_TEXTURE2D_DESC()
                tex.GetDesc(ctypes.byref(src_desc))
                surf_w, surf_h = self._output.surface_size
                if int(src_desc.Format) != self._stage_format:
                    self._alloc_staging(surf_w, surf_h, int(src_desc.Format))
                self._device.im_context.CopyResource(self._stage_tex, tex)
                acquired = True
                break
            finally:
                try:
                    self._duplicator.ReleaseFrame()
                except Exception:
                    pass

        if not self._has_staged_frame and not acquired:
            raise ColdStartFrameNotReadyError("DXGI HDR 首帧尚未就绪，本次自动回退")

        if acquired or self._last_image is None or self._last_hdr_info != hdr_info:
            decoded = self._decode_staged_surface(hdr_info, verify_non_empty=was_cold)
            self._last_image = decoded
            self._last_hdr_info = hdr_info
            self._has_staged_frame = True
        return self._last_image

    def release(self) -> None:
        if getattr(self, "_stage_tex", None):
            try:
                self._stage_tex.Release()
            except Exception:
                pass
            self._stage_tex = None
            self._stage_surf = None
        if getattr(self, "_duplicator", None):
            try:
                self._duplicator.Release()
            except Exception:
                pass
            self._duplicator = None
        self._last_image = None
        self._has_staged_frame = False
