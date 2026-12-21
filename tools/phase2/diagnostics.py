#!/usr/bin/env python3
"""Capture/check NegPy clip-fraction goldens for the Analyze diagnostics.

Calls the pinned NegPy's own measure_clip_fractions(image, roi=None,
analysis_buffer=0.05) (negpy/features/exposure/normalization.py:146-168; kernel
negpy_core/src/analysis.rs clip_fractions) on exactly the arrays the C++ side
constructs in ofx/tests/test_diagnostics.cpp -- the formulas are mirrored and
must stay in sync -- and stores the per-channel fractions in
fixtures/phase2/diagnostics.json. Mirrors tools/phase2/reference.py: pin/dirty
guard, capture only via explicit flag, --check never writes.

Usage (pinned venv):
  NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python \
      tools/phase2/diagnostics.py cache/phase0/negpy fixtures/phase2 --capture
  NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python \
      tools/phase2/diagnostics.py cache/phase0/negpy fixtures/phase2 --check
"""

import argparse
import hashlib
import json
import subprocess
import sys
from pathlib import Path

import numpy as np

PIN = "95003af8f82a1f9e2fc284b3456f0b4cbff2e667"

PROVENANCE = {
    "call": "negpy.features.exposure.normalization.measure_clip_fractions(image, None, 0.05): "
            "the default analysis buffer 0.05 (ProcessConfig.analysis_buffer, "
            "negpy/features/process/models.py), stride-4 row/column sampling, >= 0.99 on the "
            "linear values (negpy_core/src/analysis.rs clip_fractions)",
    "arrays": "the same formulas ofx/tests/test_diagnostics.cpp constructs; f32 values",
    "note": "Analyze reports these fractions per channel; counts of non-finite/<=0/>1 samples "
            "are plugin diagnostics with no NegPy counterpart and are tested against "
            "hand-derived values.",
}


def _pin_guard(source: Path) -> str:
    revision = subprocess.check_output(
        ["git", "-C", str(source), "rev-parse", "HEAD"], text=True
    ).strip()
    if revision != PIN or subprocess.check_output(
        ["git", "-C", str(source), "status", "--porcelain", "--untracked-files=no"]
    ):
        raise SystemExit("Expected an unmodified pinned NegPy checkout")
    return revision


def ramp_13x5() -> np.ndarray:
    img = (np.arange(13 * 5 * 3, dtype=np.float64).reshape(13, 5, 3) / 64.0).astype(np.float32)
    overrides = [(0, 0, -0.5), (1, 1, 0.0), (2, 2, 0.99), (3, 3, 1.0), (4, 4, 1.5),
                 (5, 0, np.float32("nan")), (6, 1, np.float32("inf")), (7, 2, np.float32("-inf"))]
    for r, c, v in overrides:
        img[r, c, :] = np.float32(v)
    return np.ascontiguousarray(img, dtype=np.float32)


def clips_64x64() -> np.ndarray:
    idx = np.arange(64 * 64 * 3).reshape(64, 64, 3)
    img = np.where(
        idx % 7 == 0,
        np.float32(1.25),
        (np.float32(idx % 89) / np.float32(128)).astype(np.float32),
    )
    return np.ascontiguousarray(img, dtype=np.float32)


def tiny_3x3() -> np.ndarray:
    values = [1.0, 0.99, 0.5, 0.98, 1.1, 0.0, -0.5, 2.0, np.float32("nan")]
    img = np.empty((3, 3, 3), np.float32)
    for i, v in enumerate(values):
        img[i // 3, i % 3, :] = np.float32(v)
    return np.ascontiguousarray(img, dtype=np.float32)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("source", type=Path, help="pinned NegPy checkout")
    parser.add_argument("destination", type=Path, help="golden fixture directory")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--capture", action="store_true", help="capture goldens (writes files)")
    group.add_argument("--check", action="store_true", help="recompute and compare; never writes")
    args = parser.parse_args()

    source = args.source.resolve()
    revision = _pin_guard(source)
    sys.path.insert(0, str(source))
    import negpy

    if Path(negpy.__file__).resolve() != (source / "negpy" / "__init__.py").resolve():
        raise SystemExit(f"negpy imports from {negpy.__file__}, not the pinned checkout")

    from negpy.features.exposure.normalization import measure_clip_fractions

    arrays = {
        "ramp_13x5": ramp_13x5(),
        "clips_64x64": clips_64x64(),
        "tiny_3x3": tiny_3x3(),
    }
    records = {
        name: {
            "shape": [int(d) for d in arr.shape],
            "dtype": str(arr.dtype),
            "sha256": hashlib.sha256(np.ascontiguousarray(arr).tobytes()).hexdigest(),
            "clip_fractions": [float(v) for v in measure_clip_fractions(arr, None, 0.05)],
        }
        for name, arr in arrays.items()
    }
    doc = {
        "negpy_commit": revision,
        "tool": "tools/phase2/diagnostics.py",
        "provenance": PROVENANCE,
        "arrays": records,
    }

    if args.capture:
        args.destination.mkdir(parents=True, exist_ok=True)
        (args.destination / "diagnostics.json").write_text(json.dumps(doc, indent=2) + "\n")
        print(json.dumps({"status": "captured", "arrays": len(records),
                          "size": (args.destination / "diagnostics.json").stat().st_size}))
        return 0

    stored = json.loads((args.destination / "diagnostics.json").read_text())
    failures = []
    if stored.get("negpy_commit") != revision:
        failures.append("negpy_commit differs")
    if stored.get("provenance") != PROVENANCE:
        failures.append("provenance differs")
    if stored.get("arrays") != records:
        failures.append("clip fractions/shapes differ from the recomputed values")
    if failures:
        print(json.dumps({"status": "failed", "failures": failures}, indent=2))
        return 1
    print(json.dumps({"status": "passed", "arrays": len(records)}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
