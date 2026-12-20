"""Frame file readers for the numeric oracle (PNG/TIFF/EXR).

Every reader returns the same `Frame` shape: HxWx3 float32 normalized to the
file's code space — integer files divide by their max code (8-bit: 255,
16-bit: 65535), float files pass values through. Comparisons between frames
are therefore done in normalized [0,1] space and reported in 16-bit code
units (`CODES16 = 65535`) regardless of file format.
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

import numpy as np
import tifffile

from exr_io import read_exr

CODES16 = 65535.0


@dataclass(frozen=True)
class Frame:
    """A decoded frame in normalized code space."""

    data: np.ndarray  # HxWx3 float32, [0,1] for integer formats
    width: int
    height: int
    bits: int  # bits per sample in the file (8, 16, 32)
    is_float: bool
    fmt: str  # 'png8', 'tiff8', 'tiff16', 'tiff32f', 'exr-float', 'exr-half'
    path: str
    samples: int = 3  # samples per pixel in the file (alpha dropped)

    @property
    def max_code(self) -> float:
        """Max integer code of the file format (1.0 for float files)."""
        return 1.0 if self.is_float else float(2**self.bits - 1)


def _from_rgb(
    raw: np.ndarray, bits: int, is_float: bool, fmt: str, path: Path, samples: int
) -> Frame:
    if raw.ndim == 2:  # grey -> RGB
        raw = np.stack([raw] * 3, axis=-1)
    if raw.ndim != 3 or raw.shape[2] < 3:
        raise ValueError(f"{path}: expected >=3 channels, got {raw.shape}")
    data = np.ascontiguousarray(raw[..., :3], dtype=np.float32)
    if not is_float:
        data /= float(2**bits - 1)
    return Frame(
        data=data,
        width=int(raw.shape[1]),
        height=int(raw.shape[0]),
        bits=bits,
        is_float=is_float,
        fmt=fmt,
        path=str(path),
        samples=samples,
    )


def read_frame(path: Path | str) -> Frame:
    """Read a PNG (8-bit), TIFF (8/16/32f) or EXR (half/float) frame.

    Parameters
    ----------
    path : Path | str
        File path; format is chosen by extension (.png/.tif/.tiff/.exr).

    Returns
    -------
    Frame
        Decoded frame; alpha (if present) is dropped.
    """
    path = Path(path)
    suffix = path.suffix.lower()
    if suffix == ".png":
        from resolve_smoke import read_png  # reuse the smoke's PNG decoder

        w, h, rgb = read_png(path)
        data = np.frombuffer(rgb, dtype=np.uint8).reshape(h, w, 3)
        return _from_rgb(data, 8, False, "png8", path, 3)
    if suffix in (".tif", ".tiff"):
        with tifffile.TiffFile(path) as tif:
            page = tif.pages[0]
            bps = page.bitspersample
            bits = int(bps[0] if isinstance(bps, (list, tuple)) else bps)
            sf = page.sampleformat
            fmts = list(sf) if isinstance(sf, (list, tuple)) else [int(sf)]
            samples = int(page.samplesperpixel)
        raw = tifffile.imread(path)
        if raw.ndim == 3 and raw.shape[2] not in (3, 4) and raw.shape[0] in (3, 4):
            raw = np.moveaxis(raw, 0, -1)  # planar TIFF
        is_float = fmts[0] == 3  # 3 = IEEE float in TIFF SampleFormat
        fmt = f"tiff{bits}f" if is_float else f"tiff{bits}"
        if is_float and bits != 32:
            raise ValueError(f"{path}: unsupported float TIFF depth {bits}")
        if not is_float and bits not in (8, 16):
            raise ValueError(f"{path}: unsupported integer TIFF depth {bits}")
        return _from_rgb(raw, bits, is_float, fmt, path, samples)
    if suffix == ".exr":
        rgb, meta = read_exr(path)
        fmt = "exr-float" if meta["bits"] == 32 else "exr-half"
        return _from_rgb(rgb, meta["bits"], True, fmt, path, len(meta["channels"]))
    raise ValueError(
        f"{path}: unsupported frame format {suffix!r} (.png/.tif/.tiff/.exr)"
    )
