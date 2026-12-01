"""Clean-room TIFF/EXIF 2.31 metadata builder and container injectors (`WriteExif`).

Grounded in public specifications (TIFF 6.0, EXIF 2.31 / CIPA DC-008-2016, PNG 1.2 `eXIf`,
JFIF `APP1`) and mechanism report `docs/research/save-write-exif-settings.md`:
- `PixPin.exe` `0x14062c4d8` default `False`
- `PixUtils.dll` `0x18007e8b0` (`SupportsImageOutputExif`): `png`, `jpg`, `jpeg`, `webp`, `avif`
- `PixUtils.dll` `0x18007db90`: IFD0 (`0x0131`, `0x0132`, `0x8769`) + Exif SubIFD (`0x9000`,
  `0x9003`, `0x9004`, `0x9010`, `0x9011`, `0x9012`, `0xA002`, `0xA003`).
"""

from __future__ import annotations

from datetime import datetime
import struct
import zlib

EXIF_SUPPORTED_FORMATS = frozenset({"png", "jpg", "jpeg", "webp", "avif"})
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
JPEG_SOI = b"\xff\xd8"
EXIF_APP1_HEADER = b"Exif\x00\x00"
DEFAULT_EXIF_SOFTWARE = "PixelPin 1.0"

_TIFF_ASCII = 2
_TIFF_LONG = 4
_TIFF_UNDEFINED = 7


def supports_image_exif(format_name: str) -> bool:
    """Return True if `format_name` supports EXIF output (`0x18007e8b0`)."""
    if not isinstance(format_name, str):
        return False
    normalized = format_name.strip().lower().lstrip(".")
    return normalized in EXIF_SUPPORTED_FORMATS


def _format_exif_datetime_and_offset(timestamp: datetime | None = None) -> tuple[bytes, bytes]:
    dt = datetime.now().astimezone() if timestamp is None else (
        timestamp if timestamp.tzinfo is not None else timestamp.astimezone()
    )
    dt_bytes = dt.strftime("%Y:%m:%d %H:%M:%S").encode("ascii") + b"\x00"
    offset = dt.utcoffset()
    total_seconds = int(offset.total_seconds()) if offset is not None else 0
    sign = "+" if total_seconds >= 0 else "-"
    abs_minutes = abs(total_seconds) // 60
    hours, minutes = divmod(abs_minutes, 60)
    tz_bytes = f"{sign}{hours:02d}:{minutes:02d}".encode("ascii") + b"\x00"
    return dt_bytes, tz_bytes


def build_exif_tiff_bytes(
    width: int,
    height: int,
    *,
    timestamp: datetime | None = None,
    software: str = DEFAULT_EXIF_SOFTWARE,
) -> bytes:
    """Build little-endian TIFF/EXIF 2.31 payload matching `0x18007db90`."""
    w = int(width)
    h = int(height)
    if w < 1 or h < 1:
        raise ValueError("写入 EXIF 的图像宽高必须大于 0")

    dt_bytes, tz_bytes = _format_exif_datetime_and_offset(timestamp)
    sw_text = (software or DEFAULT_EXIF_SOFTWARE).strip() or DEFAULT_EXIF_SOFTWARE
    sw_bytes = sw_text.encode("ascii", errors="replace") + b"\x00"

    # Layout:
    # 0x00..0x07 (8B) : "II" + 0x002A + first_ifd_offset(8)
    # 0x08..0x31 (42B): IFD0 (count=3, 3 * 12B entries, next_ifd=0)
    # 0x32..0x97 (102B): Exif SubIFD (count=8, 8 * 12B entries, next_ifd=0)
    # 0x98..          : variable data pool (2-byte aligned)
    pool_base = 0x98
    pool = bytearray()

    def _alloc_bytes(payload: bytes) -> tuple[int, bytes]:
        count = len(payload)
        if count <= 4:
            return count, payload.ljust(4, b"\x00")
        offset = pool_base + len(pool)
        pool.extend(payload)
        if len(pool) & 1:
            pool.append(0)
        return count, struct.pack("<I", offset)

    def _entry_bytes(tag: int, field_type: int, payload: bytes) -> bytes:
        count, val_or_off = _alloc_bytes(payload)
        return struct.pack("<HHI", tag, field_type, count) + val_or_off

    def _entry_long(tag: int, value: int) -> bytes:
        return struct.pack("<HHII", tag, _TIFF_LONG, 1, int(value) & 0xFFFFFFFF)

    ifd0_entries = [
        _entry_bytes(0x0131, _TIFF_ASCII, sw_bytes),   # Software
        _entry_bytes(0x0132, _TIFF_ASCII, dt_bytes),   # DateTime
        _entry_long(0x8769, 0x32),                     # ExifIFDPointer -> 0x32
    ]

    sub_ifd_entries = [
        struct.pack("<HHI4s", 0x9000, _TIFF_UNDEFINED, 4, b"0231"),  # ExifVersion 2.31
        _entry_bytes(0x9003, _TIFF_ASCII, dt_bytes),                 # DateTimeOriginal
        _entry_bytes(0x9004, _TIFF_ASCII, dt_bytes),                 # DateTimeDigitized
        _entry_bytes(0x9010, _TIFF_ASCII, tz_bytes),                 # OffsetTime
        _entry_bytes(0x9011, _TIFF_ASCII, tz_bytes),                 # OffsetTimeOriginal
        _entry_bytes(0x9012, _TIFF_ASCII, tz_bytes),                 # OffsetTimeDigitized
        _entry_long(0xA002, w),                                      # PixelXDimension
        _entry_long(0xA003, h),                                      # PixelYDimension
    ]

    out = bytearray()
    out.extend(b"II")
    out.extend(struct.pack("<HI", 0x002A, 8))
    out.extend(struct.pack("<H", len(ifd0_entries)))
    for entry in ifd0_entries:
        out.extend(entry)
    out.extend(struct.pack("<I", 0))

    assert len(out) == 0x32
    out.extend(struct.pack("<H", len(sub_ifd_entries)))
    for entry in sub_ifd_entries:
        out.extend(entry)
    out.extend(struct.pack("<I", 0))

    assert len(out) == pool_base
    out.extend(pool)
    return bytes(out)


def build_pil_exif_bytes(
    width: int,
    height: int,
    *,
    timestamp: datetime | None = None,
    software: str = DEFAULT_EXIF_SOFTWARE,
) -> bytes:
    """Return `b'Exif\\x00\\x00' + tiff_bytes` suitable for Pillow `save(..., exif=...)`."""
    return EXIF_APP1_HEADER + build_exif_tiff_bytes(
        width,
        height,
        timestamp=timestamp,
        software=software,
    )


def inject_png_exif(png_bytes: bytes, tiff_bytes: bytes) -> bytes:
    """Insert or replace PNG `eXIf` chunk immediately after `IHDR`."""
    if not png_bytes.startswith(PNG_SIGNATURE):
        raise ValueError("无效的 PNG 图像字节流")
    exif_chunk_body = b"eXIf" + tiff_bytes
    exif_crc = zlib.crc32(exif_chunk_body) & 0xFFFFFFFF
    exif_chunk = struct.pack(">I", len(tiff_bytes)) + exif_chunk_body + struct.pack(">I", exif_crc)

    out = bytearray(PNG_SIGNATURE)
    pos = len(PNG_SIGNATURE)
    inserted = False
    total = len(png_bytes)

    while pos + 8 <= total:
        length = struct.unpack_from(">I", png_bytes, pos)[0]
        chunk_type = png_bytes[pos + 4 : pos + 8]
        chunk_end = pos + 12 + length
        if chunk_end > total:
            raise ValueError("损坏的 PNG 数据块")
        if chunk_type != b"eXIf":
            out.extend(png_bytes[pos:chunk_end])
        if chunk_type == b"IHDR" and not inserted:
            out.extend(exif_chunk)
            inserted = True
        pos = chunk_end

    if not inserted:
        raise ValueError("PNG 缺少 IHDR 头块")
    return bytes(out)


def inject_jpeg_exif(jpeg_bytes: bytes, tiff_bytes: bytes) -> bytes:
    """Insert or replace JPEG `APP1` (`Exif\\0\\0`) segment right after SOI / `APP0`."""
    if not jpeg_bytes.startswith(JPEG_SOI):
        raise ValueError("无效的 JPEG 图像字节流")
    app1_payload = EXIF_APP1_HEADER + tiff_bytes
    seg_length = 2 + len(app1_payload)
    if seg_length > 0xFFFF:
        raise ValueError("EXIF 段超过 JPEG APP1 长度上限")
    app1_segment = b"\xff\xe1" + struct.pack(">H", seg_length) + app1_payload

    out = bytearray(JPEG_SOI)
    pos = 2
    total = len(jpeg_bytes)
    inserted = False

    while pos + 4 <= total and jpeg_bytes[pos] == 0xFF:
        marker = jpeg_bytes[pos + 1]
        if marker in (0xDA, 0xD9):  # SOS or EOI
            break
        if marker == 0xFF:
            pos += 1
            continue
        seg_len = struct.unpack_from(">H", jpeg_bytes, pos + 2)[0]
        seg_end = pos + 2 + seg_len
        if seg_len < 2 or seg_end > total:
            break
        is_exif_app1 = (
            marker == 0xE1
            and seg_len >= 8
            and jpeg_bytes[pos + 4 : pos + 10] == EXIF_APP1_HEADER
        )
        if marker == 0xE0 and not inserted:
            out.extend(jpeg_bytes[pos:seg_end])
            out.extend(app1_segment)
            inserted = True
        elif not is_exif_app1:
            if not inserted:
                out.extend(app1_segment)
                inserted = True
            out.extend(jpeg_bytes[pos:seg_end])
        pos = seg_end

    if not inserted:
        out.extend(app1_segment)
    out.extend(jpeg_bytes[pos:])
    return bytes(out)
