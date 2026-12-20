"""Minimal scanline EXR writer/reader (stdlib only).

Covers the encoding this spike needs: single-part scanline files with
HALF/FLOAT channels, one scanline per chunk, NO_COMPRESSION (0). Tiled,
multipart, deep and compressed (RLE/ZIP/PIZ/DWA) files are rejected with a
clear error. Used to generate the float EXR fixture and to read EXR frames
for the numeric oracle. The uncompressed layout is validated byte-for-byte
against OpenImageIO 2.5; compressed variants are intentionally unsupported
(my ZIPS output decoded incorrectly in both OpenImageIO and Resolve).

Layout (validated byte-for-byte against OpenImageIO 2.5): each scanline
chunk stores the row of every channel in alphabetical order, channel planes
adjacent (B row, G row, R row[, A row]) — NOT per-pixel interleaved.

Attribute reference: OpenEXR "Technical Introduction to EXR" (openexr.com).
"""

from __future__ import annotations

import struct
from pathlib import Path

import numpy as np

_MAGIC = b"\x76\x2f\x31\x01"  # 0x76, 0x2f, 0x31, 0x01
_EXR_UINT, _EXR_HALF, _EXR_FLOAT = 0, 1, 2
_PTYPE_NAME = {_EXR_UINT: "uint32", _EXR_HALF: "half", _EXR_FLOAT: "float32"}


class ExrError(ValueError):
    """Raised for EXR files outside the supported subset."""


def _attr(name: str, typ: str, payload: bytes) -> bytes:
    return (
        name.encode()
        + b"\0"
        + typ.encode()
        + b"\0"
        + struct.pack("<I", len(payload))
        + payload
    )


def _channels_attr(names: list[str], ptypes: list[int]) -> bytes:
    """chlist payload: per channel name, pixel type, pLinear, 3 pad, sampling."""
    out = b""
    for name, pt in zip(names, ptypes):
        out += (
            name.encode()
            + b"\0"
            + struct.pack("<i", pt)
            + struct.pack("<B", 0)
            + b"\0\0\0"
            + struct.pack("<ii", 1, 1)
        )
    return out + b"\0"


def write_exr(
    path: Path, rgb: np.ndarray, alpha: bool = False, half: bool = False
) -> None:
    """Write an uncompressed scanline RGB(A) EXR (FLOAT or HALF channels).

    Parameters
    ----------
    path : Path
        Output file path.
    rgb : np.ndarray
        HxWx3 float32 array (R, G, B), values in arbitrary float range.
    alpha : bool
        When True, add an A channel preset to 1.0.
    half : bool
        When True, store channels as HALF (16-bit float) instead of FLOAT.
    """
    rgb = np.ascontiguousarray(rgb, dtype=np.float32)
    if rgb.ndim != 3 or rgb.shape[2] != 3:
        raise ValueError(f"expected HxWx3 array, got shape {rgb.shape}")
    h, w = rgb.shape[:2]
    names = ["B", "G", "R"] + (["A"] if alpha else [])
    nch = len(names)
    ptype = _EXR_HALF if half else _EXR_FLOAT
    header = b""
    header += _attr("channels", "chlist", _channels_attr(sorted(names), [ptype] * nch))
    header += _attr("compression", "compression", struct.pack("<B", 0))
    header += _attr("dataWindow", "box2i", struct.pack("<4i", 0, 0, w - 1, h - 1))
    header += _attr("displayWindow", "box2i", struct.pack("<4i", 0, 0, w - 1, h - 1))
    header += _attr("lineOrder", "lineOrder", struct.pack("<B", 0))  # INCREASING_Y
    header += _attr("pixelAspectRatio", "float", struct.pack("<f", 1.0))
    header += _attr("screenWindowCenter", "v2f", struct.pack("<2f", 0.0, 0.0))
    header += _attr("screenWindowWidth", "float", struct.pack("<f", 1.0))
    header += b"\0"

    # Per scanline: channel planes in alphabetical order (see module doc).
    dtype = "<f2" if half else "<f4"
    planes = {"B": rgb[..., 2], "G": rgb[..., 1], "R": rgb[..., 0]}
    if alpha:
        planes["A"] = np.ones((h, w), dtype=np.float32)
    names = sorted(planes)  # chunk layout requires alphabetical order
    rows = np.empty((h, nch, w), dtype=dtype)
    for i, name in enumerate(names):
        rows[:, i] = planes[name]
    plane_row_bytes = w * (2 if half else 4)

    with path.open("wb") as f:
        f.write(_MAGIC)
        f.write(struct.pack("<I", 2))  # version 2, no flags
        f.write(header)
        # Reserve the chunk-offset table, then rewrite it once chunk positions
        # are known (EXR readers expect the table right after the header).
        table_pos = f.tell()
        f.write(b"\0" * (8 * h))
        offsets = []
        flat = rows.tobytes()  # h rows x nch planes x w samples
        for y in range(h):
            offsets.append(f.tell())
            data = flat[(y * nch) * plane_row_bytes : ((y + 1) * nch) * plane_row_bytes]
            f.write(struct.pack("<ii", y, len(data)))
            f.write(data)
        f.seek(table_pos)
        f.write(struct.pack("<%dQ" % h, *offsets))


def _parse_chlist(payload: bytes) -> list[tuple[str, int]]:
    """Parse a chlist payload into [(channel name, pixel type), ...]."""
    channels = []
    pos = 0
    while pos < len(payload) - 1:
        end = payload.index(b"\0", pos)
        name = payload[pos:end].decode()
        pos = end + 1
        (pt,) = struct.unpack_from("<i", payload, pos)
        pos += 4 + 1 + 3 + 8  # type, pLinear, 3 pad, xSampling, ySampling
        channels.append((name, pt))
    return channels


def read_exr(path: Path) -> tuple[np.ndarray, dict]:
    """Read a scanline EXR into an HxWx3 float32 RGB array.

    Returns
    -------
    (rgb, meta) : tuple of np.ndarray and dict
        rgb is float32 HxWx3; meta reports per-channel storage type,
        compression, data window and bit depth (16 for half, 32 for float).
    """
    data = path.read_bytes()
    if data[:4] != _MAGIC:
        raise ExrError(f"{path}: not an EXR file")
    (version,) = struct.unpack_from("<I", data, 4)
    if version & 0x200:
        raise ExrError(f"{path}: tiled EXR not supported")
    if version & 0x1000:
        raise ExrError(f"{path}: multipart EXR not supported")
    if version & 0x800:
        raise ExrError(f"{path}: deep EXR not supported")
    if version & 0x400:
        raise ExrError(f"{path}: long-name EXR not supported")

    pos = 8
    attrs: dict[str, tuple[str, bytes]] = {}
    while data[pos] != 0:
        nend = data.index(b"\0", pos)
        name = data[pos:nend].decode()
        tend = data.index(b"\0", nend + 1)
        typ = data[nend + 1 : tend].decode()
        (size,) = struct.unpack_from("<I", data, tend + 1)
        attrs[name] = (typ, data[tend + 5 : tend + 5 + size])
        pos = tend + 5 + size
    pos += 1  # header-terminating null byte

    for required in ("channels", "compression", "dataWindow", "displayWindow"):
        if required not in attrs:
            raise ExrError(f"{path}: missing attribute {required!r}")

    channels = _parse_chlist(attrs["channels"][1])
    names = sorted(name for name, _ in channels)
    if not {"R", "G", "B"} <= set(names):
        raise ExrError(f"{path}: channels {names} do not contain R, G, B")
    (comp,) = struct.unpack_from("<B", attrs["compression"][1])
    if comp != 0:
        raise ExrError(
            f"{path}: compression {comp} not supported "
            "(uncompressed scanline EXRs only)"
        )
    (x1, y1, x2, y2) = struct.unpack_from("<4i", attrs["dataWindow"][1])
    w, h = x2 - x1 + 1, y2 - y1 + 1

    itemsize = {0: 4, 1: 2, 2: 4}  # uint32, half, float32
    ptypes = {name: pt for name, pt in channels}
    dtype = {0: "<u4", 1: "<f2", 2: "<f4"}

    offsets = struct.unpack_from("<%dQ" % h, data, pos)
    rgb = np.empty((h, w, 3), dtype=np.float32)
    for y in range(h):
        p = offsets[y]
        (cy, size) = struct.unpack_from("<ii", data, p)
        if cy != y:
            raise ExrError(f"{path}: chunk y {cy} out of order (expected {y})")
        raw = data[p + 8 : p + 8 + size]
        off = 0
        for name in names:
            n = w * itemsize[ptypes[name]]
            if name in ("R", "G", "B"):
                plane = np.frombuffer(raw[off : off + n], dtype=dtype[ptypes[name]])
                rgb[y, :, "RGB".index(name)] = plane
            off += n
    meta = {
        "channels": {name: _PTYPE_NAME[pt] for name, pt in channels},
        "compression": "none",
        "dataWindow": [x1, y1, x2, y2],
        "bits": 16 if any(pt == _EXR_HALF for _, pt in channels) else 32,
    }
    return rgb, meta
