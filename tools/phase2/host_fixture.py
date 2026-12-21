#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy>=2", "tifffile>=2024"]
# ///
"""Generate the Phase 2 host patch fixture (VAL-HOST-005 part 1).

A piecewise-constant patch grid for host-side calibrated comparisons:
640x512 px, 10x8 patches of 64x64 px each (>= 64 px square), every patch a
constant linear transmittance triplet T in the declared range [0.0, 1.0].
The set deliberately contains patches whose expected normalized value is
< 0 (T below the calibration floors, incl. T = 0) or > 1 (T at the thin end
while the calibration ceils are negative), so the unclamped normalized
interface is exercised at the host.

Outputs (fixtures/phase2/host/):
  host-fixture-640x512-16bit.tif  16-bit RGB TIFF, code = round(T * 65535)
  patches.json                    patch layout + full-precision T triplets
  SHA256SUMS                      hashes of the committed files present

Capture is explicit (`make`); `--check` verifies and never writes.
Run: uv run tools/phase2/host_fixture.py make
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

import numpy as np
import tifffile

REPO = Path(__file__).resolve().parents[2]
HOST = REPO / "fixtures" / "phase2" / "host"
TIFF_NAME = "host-fixture-640x512-16bit.tif"
PATCHES_NAME = "patches.json"
WIDTH, HEIGHT = 640, 512
PATCH = 64
COLS, ROWS = WIDTH // PATCH, HEIGHT // PATCH  # 10 x 8 = 80 patches
# Declared transmittance range of every patch (full precision values).
T_RANGE = [0.0, 1.0]
# Interior inset (px) the host comparisons use: keeps patch edges out even
# if the host resamples at timeline resolutions != 1.
COMPARE_INSET = 8

# Hand-designed coverage (row-major, 10 per row). Chromatic patches make the
# crosstalk unmix visible; the low-T patches sit below the host calibration's
# floors (negative expected values) and T = 1.0 sits above its ceils (> 1).
# The minimum non-zero T (0.010) keeps the 16-bit input-quantization error
# inside the 0.25-level budget (measured by host_expected.py, not assumed).
ROW0 = [
    ("gray-0.020", (0.020, 0.020, 0.020)),
    ("gray-0.050", (0.050, 0.050, 0.050)),
    ("gray-0.100", (0.100, 0.100, 0.100)),
    ("gray-0.200", (0.200, 0.200, 0.200)),
    ("gray-0.350", (0.350, 0.350, 0.350)),
    ("gray-0.500", (0.500, 0.500, 0.500)),
    ("gray-0.700", (0.700, 0.700, 0.700)),
    ("gray-0.900", (0.900, 0.900, 0.900)),
    ("white-1.000", (1.000, 1.000, 1.000)),  # expected > 1 (ceil_eff < 0)
    ("black-0.000", (0.000, 0.000, 0.000)),  # expected < 0 (below floors)
]
ROW1 = [
    ("chroma-r-high", (0.900, 0.300, 0.120)),
    ("chroma-g-high", (0.120, 0.900, 0.300)),
    ("chroma-b-high", (0.300, 0.120, 0.900)),
    ("chroma-r-mid", (0.600, 0.200, 0.080)),
    ("chroma-g-mid", (0.080, 0.600, 0.200)),
    ("chroma-b-mid", (0.200, 0.080, 0.600)),
    ("low-gray-0.010", (0.010, 0.010, 0.010)),  # below all floors: < 0
    ("low-gray-0.012", (0.012, 0.012, 0.012)),  # below all floors: < 0
    ("low-chroma-1", (0.010, 0.012, 0.016)),  # < 0 in R and G
    ("low-chroma-2", (0.012, 0.014, 0.020)),  # < 0 in R and G
]
ROW2 = [
    ("low-chroma-3", (0.014, 0.020, 0.030)),
    ("film-base", (0.600, 0.580, 0.560)),
    ("skin-warm", (0.550, 0.500, 0.450)),
    ("skin-cool", (0.450, 0.520, 0.600)),
    ("foliage", (0.350, 0.450, 0.250)),
    ("sunset", (0.700, 0.400, 0.200)),
    ("r-ceil", (1.000, 0.500, 0.250)),  # R > 1
    ("g-ceil", (0.250, 1.000, 0.500)),  # G > 1
    ("b-ceil", (0.500, 0.250, 1.000)),  # B > 1
    ("near-white", (0.980, 0.950, 0.900)),
]
ROW3 = [
    ("near-white-2", (0.950, 0.980, 0.920)),
    ("near-black", (0.008, 0.008, 0.008)),  # < 0 in all channels
    ("near-black-2", (0.010, 0.008, 0.012)),  # < 0 in all channels
    ("gray-warm-0.25", (0.250, 0.240, 0.230)),
    ("gray-warm-0.40", (0.400, 0.390, 0.380)),
    ("gray-cool-0.60", (0.600, 0.610, 0.620)),
    ("gray-cool-0.80", (0.800, 0.810, 0.820)),
    ("white-warm", (0.999, 0.990, 0.970)),
    ("white-cool", (0.970, 0.985, 0.999)),
    ("mixed-extreme", (0.999, 0.500, 0.020)),
]
# Filler rows 4-7: a fixed 10-entry sweep, tiled (deterministic, covers the
# mid density range chromatically).
FILLER = [
    (0.030, 0.060, 0.100),
    (0.060, 0.100, 0.180),
    (0.100, 0.180, 0.300),
    (0.180, 0.300, 0.450),
    (0.300, 0.450, 0.600),
    (0.450, 0.600, 0.750),
    (0.600, 0.750, 0.850),
    (0.750, 0.850, 0.920),
    (0.850, 0.920, 0.960),
    (0.920, 0.960, 0.980),
]


def patch_table() -> list[dict]:
    rows = [ROW0, ROW1, ROW2, ROW3] + [[(f"fill-{i}", FILLER[i]) for i in range(10)] for _ in range(4)]
    patches = []
    for r, row in enumerate(rows):
        assert len(row) == COLS, f"row {r} has {len(row)} entries, expected {COLS}"
        for c, (name, t) in enumerate(row):
            assert len(t) == 3 and all(T_RANGE[0] <= v <= T_RANGE[1] for v in t), (name, t)
            patches.append(
                {"name": name, "x": c * PATCH, "y": r * PATCH, "t": [float(v) for v in t]}
            )
    assert len(patches) == COLS * ROWS
    return patches


def patches_doc() -> dict:
    return {
        "description": "Phase 2 host patch fixture layout (VAL-HOST-005); full-precision "
        "linear transmittance triplets for NegPy expected-value generation",
        "width": WIDTH,
        "height": HEIGHT,
        "patchSize": PATCH,
        "cols": COLS,
        "rows": ROWS,
        "compareInset": COMPARE_INSET,
        "declaredTRange": T_RANGE,
        "tiff": TIFF_NAME,
        "codeMax": 65535,
        "patches": patch_table(),
    }


def _codes(img: np.ndarray) -> np.ndarray:
    """uint16 codes exactly as the TIFF stores them: round(T * 65535)."""
    return np.round(np.clip(img, 0.0, 1.0) * 65535.0).astype(np.uint16)


def build_array() -> np.ndarray:
    """Full-precision HxWx3 float32 transmittance image."""
    img = np.empty((HEIGHT, WIDTH, 3), np.float32)
    for p in patch_table():
        y, x, t = p["y"], p["x"], p["t"]
        img[y : y + PATCH, x : x + PATCH, :] = np.asarray(t, dtype=np.float32)
    return img


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_sums() -> None:
    """Rewrite SHA256SUMS as the union of the committed files present."""
    names = [TIFF_NAME, PATCHES_NAME, "expected.json"]
    lines = []
    for name in names:
        path = HOST / name
        if path.exists():
            lines.append(f"{_sha256(path)}  {name}")
    (HOST / "SHA256SUMS").write_text("\n".join(lines) + "\n")


def verify() -> dict:
    """--check: files exist, hashes match SHA256SUMS, TIFF decodes to the
    declared patches. Never writes."""
    sums = {}
    for line in (HOST / "SHA256SUMS").read_text().splitlines():
        digest, name = line.split()
        sums[name] = digest
    doc = json.loads((HOST / PATCHES_NAME).read_text())
    problems = []
    for name in (TIFF_NAME, PATCHES_NAME):
        if name not in sums:
            problems.append(f"{name}: no SHA256SUMS entry")
        elif not (HOST / name).exists():
            problems.append(f"{name}: missing")
        elif _sha256(HOST / name) != sums[name]:
            problems.append(f"{name}: sha256 mismatch")
    if problems:
        raise SystemExit("fixture check failed:\n  " + "\n  ".join(problems))
    raw = tifffile.imread(HOST / TIFF_NAME)
    if raw.dtype != np.uint16 or raw.shape != (HEIGHT, WIDTH, 3):
        raise SystemExit(f"unexpected TIFF shape/dtype: {raw.shape} {raw.dtype}")
    want = _codes(build_array())
    if not np.array_equal(raw, want):
        raise SystemExit("TIFF codes differ from the declared patch table")
    print(
        json.dumps(
            {
                "check": "ok",
                "files": sorted(sums),
                "patches": len(doc["patches"]),
                "tiff": f"{WIDTH}x{HEIGHT} 16-bit",
            }
        )
    )
    return doc


def make() -> int:
    HOST.mkdir(parents=True, exist_ok=True)
    tiff_path = HOST / TIFF_NAME
    codes = _codes(build_array())
    tifffile.imwrite(tiff_path, codes, photometric="rgb", metadata=None)
    (HOST / PATCHES_NAME).write_text(json.dumps(patches_doc(), indent=2) + "\n")
    write_sums()
    print(
        json.dumps(
            {
                "made": [TIFF_NAME, PATCHES_NAME, "SHA256SUMS"],
                "tiffBytes": tiff_path.stat().st_size,
                "patches": COLS * ROWS,
                "patchPx": PATCH,
                "dims": [WIDTH, HEIGHT],
                "declaredTRange": T_RANGE,
            }
        )
    )
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--make", action="store_true", help="write the fixture (explicit capture)")
    mode.add_argument("--check", action="store_true", help="verify only; never writes")
    args = ap.parse_args()
    if args.check:
        verify()
        return 0
    return make()


if __name__ == "__main__":
    sys.exit(main())
