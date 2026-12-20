#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy>=2", "tifffile>=2024"]
# ///
"""Generate the Phase 1 synthetic source fixture (VAL-ORACLE-001).

Deterministic 320x256 per-channel structure: horizontal R ramp, vertical G
ramp, diagonal B ramp, 8 px border ring, four distinct asymmetric corner
patches (crop/flip detectable), distinct center patch. All values stay in
[0.10, 0.75] so the documented calibration (`calibration-valid.json`, gain
<= 1.25, offset >= -0.03) cannot clip any channel.

Outputs (idempotent: skipped when files match `SHA256SUMS`):
  fixtures/phase1/actinic-fixture-16bit.tif   uint16 RGB TIFF, code = v*65535
  fixtures/phase1/actinic-float.exr           float32 RGB EXR (uncompressed)
  fixtures/phase1/SHA256SUMS                  sha256 of both files

Usage: uv run tools/phase1/make_fixtures.py [--force]
"""

from __future__ import annotations

import argparse
import hashlib
from pathlib import Path

import numpy as np
import tifffile

from exr_io import read_exr, write_exr

REPO = Path(__file__).resolve().parents[2]
FIXTURES = REPO / "fixtures" / "phase1"

# Resolve 21.2.2 clamps timeline/clip heights below 256 up to 256, so the
# fixture uses 320x256 (verified against GetSetting on this host).
WIDTH, HEIGHT = 320, 256
BORDER = 8          # border ring width, px
CORNER = 32         # corner patch size, px
CENTER = 24         # center patch size, px
TIFF_NAME = "actinic-fixture-16bit.tif"
EXR_NAME = "actinic-float.exr"

# Background ramps: R varies left->right, G top->bottom, B diagonal. Each
# channel therefore has a distinct structure, so channel swaps fail checks.
R_LO, R_HI = 0.10, 0.75
G_LO, G_HI = 0.10, 0.75  # used top->bottom as 0.75 -> 0.10
B_LO, B_HI = 0.10, 0.75
BORDER_RGB = (0.70, 0.15, 0.60)
CORNER_TL = (0.45, 0.20, 0.75)
CORNER_TR = (0.20, 0.70, 0.25)
CORNER_BL = (0.75, 0.25, 0.15)
CORNER_BR = (0.30, 0.55, 0.65)
CENTER_RGB = (0.55, 0.40, 0.30)


def fixture_array() -> np.ndarray:
    """Build the fixture as an HxWx3 float32 array in [0.1, 0.75].

    Returns
    -------
    np.ndarray
        Float32 image; the 16-bit TIFF stores round(v * 65535), the EXR
        stores the float values directly.
    """
    xs = np.linspace(R_LO, R_HI, WIDTH, dtype=np.float32)
    ys = np.linspace(G_HI, G_LO, HEIGHT, dtype=np.float32)  # top -> bottom
    t = (
        np.arange(HEIGHT, dtype=np.float32)[:, None]
        + np.arange(WIDTH, dtype=np.float32)[None, :]
    ) / (WIDTH + HEIGHT - 2)
    img = np.empty((HEIGHT, WIDTH, 3), dtype=np.float32)
    img[..., 0] = xs[None, :]
    img[..., 1] = ys[:, None]
    img[..., 2] = B_LO + (B_HI - B_LO) * t

    def fill(y0: int, x0: int, size: int, rgb: tuple[float, float, float]) -> None:
        img[y0 : y0 + size, x0 : x0 + size, 0] = rgb[0]
        img[y0 : y0 + size, x0 : x0 + size, 1] = rgb[1]
        img[y0 : y0 + size, x0 : x0 + size, 2] = rgb[2]

    # Border ring rows/cols (corner patches are painted on top later).
    img[:BORDER, :, 0] = BORDER_RGB[0]
    img[:BORDER, :, 1] = BORDER_RGB[1]
    img[:BORDER, :, 2] = BORDER_RGB[2]
    img[-BORDER:, :, 0] = BORDER_RGB[0]
    img[-BORDER:, :, 1] = BORDER_RGB[1]
    img[-BORDER:, :, 2] = BORDER_RGB[2]
    img[:, :BORDER, 0] = BORDER_RGB[0]
    img[:, :BORDER, 1] = BORDER_RGB[1]
    img[:, :BORDER, 2] = BORDER_RGB[2]
    img[:, -BORDER:, 0] = BORDER_RGB[0]
    img[:, -BORDER:, 1] = BORDER_RGB[1]
    img[:, -BORDER:, 2] = BORDER_RGB[2]

    fill(0, 0, CORNER, CORNER_TL)
    fill(0, WIDTH - CORNER, CORNER, CORNER_TR)
    fill(HEIGHT - CORNER, 0, CORNER, CORNER_BL)
    fill(HEIGHT - CORNER, WIDTH - CORNER, CORNER, CORNER_BR)
    cy, cx = HEIGHT // 2 - CENTER // 2, WIDTH // 2 - CENTER // 2
    fill(cy, cx, CENTER, CENTER_RGB)
    return img


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def generate(force: bool) -> dict[str, str]:
    """Write both fixture files (unless current hashes match) and SHA256SUMS.

    Returns
    -------
    dict[str, str]
        Mapping of file name to sha256 for the written (or verified) files.
    """
    img = fixture_array()
    assert img.min() >= 0.10 and img.max() <= 0.75, "fixture outside safe range"
    tiff_path = FIXTURES / TIFF_NAME
    exr_path = FIXTURES / EXR_NAME
    sums_path = FIXTURES / "SHA256SUMS"

    codes = np.round(img * 65535.0).astype(np.uint16)
    if force or not _matches(tiff_path, codes, exr_path, img):
        FIXTURES.mkdir(parents=True, exist_ok=True)
        tifffile.imwrite(tiff_path, codes, photometric="rgb", metadata=None)
        write_exr(exr_path, img)
        sums_path.write_text(
            f"{_sha256(tiff_path)}  {TIFF_NAME}\n{_sha256(exr_path)}  {EXR_NAME}\n"
        )
    hashes = {}
    for line in sums_path.read_text().splitlines():
        digest, name = line.split()
        hashes[name] = digest
    return hashes


def _matches(
    tiff_path: Path, codes: np.ndarray, exr_path: Path, img: np.ndarray
) -> bool:
    """True when both fixture files exist and decode to the expected pixels."""
    if not (tiff_path.exists() and exr_path.exists()):
        return False
    try:
        got = tifffile.imread(tiff_path)
        exr, _meta = read_exr(exr_path)
    except Exception:
        return False
    return (
        got.shape == codes.shape
        and np.array_equal(got, codes)
        and np.array_equal(exr, img)
    )


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument(
        "--force",
        action="store_true",
        help="rewrite fixture files even if hashes match",
    )
    args = ap.parse_args()
    hashes = generate(args.force)
    for name, digest in hashes.items():
        print(f"{digest}  {name}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
