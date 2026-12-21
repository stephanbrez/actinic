#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy>=2", "tifffile>=2024"]
# ///
"""Offline fixture statistics and hypothesis comparison (VAL-ANALYZE-002/004).

Independent NumPy implementation — shares no code with the plugin's C++
statistics; validators use it to test what the Analyze button measured
against the fixture under competing hypotheses (pre/post crop, flip, gain,
Full vs Video levels).

Sub-commands:
  stats IMG [--crop X,Y,W,H]
      Per-channel min/max/mean/std of IMG (fixture or export) for the full
      frame and the fixture's known regions (border, interior, corners,
      center patch). Values in 16-bit code units with a normalized copy.
      `--crop` restricts every region to the given x,y,w,h box first.

  compare A B [--flip h|v|hv] [--crop X,Y,W,H] [--levels video]
              [--gain R,G,B] [--offset R,G,B] [--tol-codes N]
      Error of A' against B, where A' = A after the given hypothesis ops:
      crop (applied to BOTH images — region selection), flip and
      video->full levels conversion and gain/offset (applied to A only).
      Reports per-channel max/mean absolute error in 16-bit code units.

Examples:
  uv run tools/phase1/fixture_stats.py stats fixtures/phase1/actinic-fixture-16bit.tif
  uv run tools/phase1/fixture_stats.py compare export.tif fixtures/phase1/actinic-fixture-16bit.tif --levels video
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

import numpy as np

from frameio import CODES16, read_frame
from make_fixtures import BORDER, CENTER, CORNER, HEIGHT, WIDTH

VIDEO_BLACK16 = 4096.0  # 64 * 64
VIDEO_WHITE16 = 60160.0  # 940 * 64


def _region_boxes() -> dict[str, tuple]:
    """Fixture region boxes (x0, y0, x1, y1) in fixture coordinates."""
    return {
        "full": (0, 0, WIDTH, HEIGHT),
        "interior": (BORDER, BORDER, WIDTH - BORDER, HEIGHT - BORDER),
        "borderRing": None,  # ring minus corner patches (see _mask_for)
        "cornerTL": (0, 0, CORNER, CORNER),
        "cornerTR": (WIDTH - CORNER, 0, WIDTH, CORNER),
        "cornerBL": (0, HEIGHT - CORNER, CORNER, HEIGHT),
        "cornerBR": (WIDTH - CORNER, HEIGHT - CORNER, WIDTH, HEIGHT),
        "centerPatch": (
            WIDTH // 2 - CENTER // 2,
            HEIGHT // 2 - CENTER // 2,
            WIDTH // 2 + CENTER // 2,
            HEIGHT // 2 + CENTER // 2,
        ),
    }


def _mask_for(
    name: str,
    box: tuple[int, int, int, int] | None,
    shape: tuple[int, int],
    crop: tuple[int, int, int, int] | None,
) -> np.ndarray:
    h, w = shape
    m = np.zeros((h, w), dtype=bool)
    if name == "borderRing":
        # Pure border band: the ring minus the corner patches painted over it.
        m[:BORDER, :] = True
        m[-BORDER:, :] = True
        m[:, :BORDER] = True
        m[:, -BORDER:] = True
        for cy, cx in (
            (0, 0),
            (0, w - CORNER),
            (h - CORNER, 0),
            (h - CORNER, w - CORNER),
        ):
            m[cy : cy + CORNER, cx : cx + CORNER] = False
    else:
        x0, y0, x1, y1 = box  # type: ignore[misc]
        m[y0:y1, x0:x1] = True
    if crop is not None:
        # Every region is restricted to the crop box (fixture coordinates),
        # so a crop that excludes a region yields 0 pixels for it.
        keep = np.zeros((h, w), dtype=bool)
        keep[crop[1] : crop[1] + crop[3], crop[0] : crop[0] + crop[2]] = True
        m &= keep
    return m


def region_stats(path: Path, crop: tuple[int, int, int, int] | None) -> dict:
    """Per-region, per-channel statistics of `path` in 16-bit code units."""
    frame = read_frame(path)
    data = frame.data
    boxes = _region_boxes()
    regions: dict[str, dict] = {}
    for name, box in boxes.items():
        if name == "borderRing":
            mask = _mask_for(name, None, data.shape[:2], crop)
        else:
            mask = _mask_for(name, box, data.shape[:2], crop)
        sel = data[mask]  # Nx3
        regions[name] = {}
        for c, chan in enumerate("RGB"):
            if sel.shape[0] == 0:
                regions[name][chan] = {
                    "pixels": 0,
                    "min": None,
                    "max": None,
                    "mean": None,
                    "std": None,
                    "norm": None,
                }
                continue
            vals = sel[:, c] * CODES16
            regions[name][chan] = {
                "min": round(float(vals.min()), 3),
                "max": round(float(vals.max()), 3),
                "mean": round(float(vals.mean()), 3),
                "std": round(float(vals.std()), 3),
                "pixels": int(mask.sum()),
                "norm": {
                    k: round(float(v) / CODES16, 7)
                    for k, v in (
                        ("min", vals.min()),
                        ("max", vals.max()),
                        ("mean", vals.mean()),
                    )
                },
            }
    return {
        "image": str(path),
        "fmt": frame.fmt,
        "bits": frame.bits,
        "dims": [frame.width, frame.height],
        "crop": list(crop) if crop else None,
        "regions": regions,
    }


def _apply_ops(
    data: np.ndarray,
    flip: str | None,
    levels: str | None,
    gain: tuple | None,
    offset: tuple | None,
) -> np.ndarray:
    out = data
    if flip:
        axes = {"h": (1,), "v": (0,), "hv": (0, 1)}[flip]
        out = np.flip(out, axis=axes)
    if levels == "video":
        codes = np.clip(out * CODES16, 0.0, CODES16)
        out = np.clip(
            (codes - VIDEO_BLACK16) / (VIDEO_WHITE16 - VIDEO_BLACK16), 0.0, 1.0
        )
    if gain is not None or offset is not None:
        g = np.asarray(gain or (1.0, 1.0, 1.0), dtype=np.float32)
        o = np.asarray(offset or (0.0, 0.0, 0.0), dtype=np.float32)
        out = np.clip(out * g + o, 0.0, 1.0)
    return np.ascontiguousarray(out, dtype=np.float32)


def compare(
    path_a: Path, path_b: Path, flip: str | None, crop, levels, gain, offset, tol: float
) -> dict:
    """Compare hypothesis-transformed A against B (see module docstring)."""
    fa, fb = read_frame(path_a), read_frame(path_b)
    da, db = fa.data, fb.data
    if crop is not None:
        x, y, w, h = crop
        da, db = da[y : y + h, x : x + w], db[y : y + h, x : x + w]
    da = _apply_ops(da, flip, levels, gain, offset)
    report: dict = {
        "a": {"path": str(path_a), "fmt": fa.fmt, "dims": [fa.width, fa.height]},
        "b": {"path": str(path_b), "fmt": fb.fmt, "dims": [fb.width, fb.height]},
        "ops": {
            "flip": flip,
            "crop": list(crop) if crop else None,
            "levels": levels,
            "gain": list(gain) if gain else None,
            "offset": list(offset) if offset else None,
        },
        "toleranceCodes": tol,
    }
    if da.shape != db.shape:
        report.update(
            {
                "pass": False,
                "failure": "dims-mismatch",
                "aShape": list(da.shape),
                "bShape": list(db.shape),
            }
        )
        return report
    err = np.abs(da - db) * CODES16
    per = {
        name: {
            "maxAbsErrorCodes": round(float(err[..., c].max()), 3),
            "meanAbsErrorCodes": round(float(err[..., c].mean()), 3),
        }
        for c, name in enumerate("RGB")
    }
    worst = max(v["maxAbsErrorCodes"] for v in per.values())
    report.update(
        {
            "perChannel": per,
            "maxAbsErrorCodes": worst,
            "pass": bool(worst <= tol),
            "failure": None if worst <= tol else "error-above-tolerance",
        }
    )
    return report


def _triplet(text: str) -> tuple[float, float, float]:
    parts = [float(p) for p in text.split(",")]
    if len(parts) != 3:
        raise argparse.ArgumentTypeError("expected R,G,B")
    return tuple(parts)  # type: ignore[return-value]


def _crop(text: str) -> tuple[int, int, int, int]:
    parts = [int(p) for p in text.split(",")]
    if len(parts) != 4:
        raise argparse.ArgumentTypeError("expected X,Y,W,H")
    return tuple(parts)  # type: ignore[return-value]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)

    sp = sub.add_parser("stats", help="per-region statistics of one image")
    sp.add_argument("image", type=Path)
    sp.add_argument(
        "--crop",
        type=_crop,
        default=None,
        help="restrict regions to X,Y,W,H (VAL-ANALYZE-002 pre/post-crop hypotheses)",
    )
    sp.add_argument("--json", type=Path, default=None)

    cp = sub.add_parser("compare", help="compare A (with hypothesis ops) to B")
    cp.add_argument("a", type=Path)
    cp.add_argument("b", type=Path)
    cp.add_argument("--flip", choices=["h", "v", "hv"], default=None)
    cp.add_argument("--crop", type=_crop, default=None)
    cp.add_argument(
        "--levels",
        choices=["video"],
        default=None,
        help="A is in Video levels (16-bit 4096..60160); convert "
        "to Full before comparing",
    )
    cp.add_argument("--gain", type=_triplet, default=None)
    cp.add_argument("--offset", type=_triplet, default=None)
    cp.add_argument("--tol-codes", type=float, default=0.5)
    cp.add_argument("--json", type=Path, default=None)

    args = ap.parse_args()
    if args.cmd == "stats":
        out = region_stats(args.image, args.crop)
    else:
        out = compare(
            args.a,
            args.b,
            args.flip,
            args.crop,
            args.levels,
            args.gain,
            args.offset,
            args.tol_codes,
        )
    text = json.dumps(out, indent=2)
    if args.json:
        args.json.write_text(text + "\n")
    print(text)
    return 0 if (args.cmd != "compare" or out["pass"]) else 1


if __name__ == "__main__":
    sys.exit(main())
