#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy>=2", "tifffile>=2024"]
# ///
"""Numeric frame oracle (VAL-ORACLE-001).

Compares two exported frames and reports dims, bit depth and per-channel
max/mean absolute error, with PASS/FAIL against fixed tolerances. Expected =
documented transform applied to the no-plugin export at identical settings
(see docs/phase1/numeric-oracle.md):

  expected = clamp(base_lvl/1023 * gain + offset) per channel  (calibration)
  expected = base_lvl                                          (pass-through)

base_lvl is BASE decoded on the same 10-bit level grid as REF
(_pipeline_levels). Decoding BASE as raw code/65535 instead carries a
65472/65535 scale bias (fixed 2026-12-19, VAL-ORACLE-002).

Host quantization (measured on Resolve 21.2.2, see oracle doc): ExportFrame
16-bit TIFF codes lie on a 10-bit grid, code = round(v * 1023) * 64. All
comparisons therefore run in 10-bit level space (1 level = 64 16-bit codes =
1/1023); raw 16-bit code differences are reported as diagnostics.

Tolerances (fixed by the oracle doc, in 10-bit levels):
  PASS_TOL_LEVELS = 0.5  pass-through at defaults is level-exact (measured 0).
  transform tolerance = 0.5 * max_gain + 0.5 levels (input level quantization
                         scaled by gain + output rounding), >= PASS_TOL_LEVELS.

Self-test (run before any host results are trusted):
  uv run tools/phase1/frame_check.py --self-test
verifies detection of an injected 1-code change, an R/B swap and a dims
mismatch, and a clean PASS on identical frames.
"""

from __future__ import annotations

import argparse
import json
import math
import sys
import tempfile
from pathlib import Path

import numpy as np

from frameio import CODES16, Frame, read_frame
from make_fixtures import fixture_array

HOST_LEVEL_CODES = 64  # 16-bit codes per 10-bit level in exported TIFFs
PASS_TOL_LEVELS = 0.5


class CalibrationError(ValueError):
    """Raised for calibration JSON that fails the documented schema."""


class Calibration:
    """Per-channel gain/offset, mirroring the plugin's documented bounds."""

    def __init__(
        self, gain: tuple[float, float, float], offset: tuple[float, float, float]
    ) -> None:
        self.gain = gain
        self.offset = offset
        self.max_gain = max(gain)

    @classmethod
    def from_json(cls, path: Path) -> Calibration:
        import json

        try:
            doc = json.loads(path.read_text(encoding="utf-8"))
        except (json.JSONDecodeError, UnicodeDecodeError) as exc:
            raise CalibrationError(f"{path}: not valid UTF-8 JSON: {exc}") from exc
        if not isinstance(doc, dict) or set(doc) != {
            "schema_version",
            "gain",
            "offset",
        }:
            raise CalibrationError(
                f"{path}: expected keys schema_version, gain, offset exactly"
            )
        if doc["schema_version"] != 1:
            raise CalibrationError(
                f"{path}: unsupported schema_version {doc['schema_version']!r}"
            )

        def vec(key: str, lo: float, hi: float) -> tuple[float, float, float]:
            val = doc[key]
            if (
                not isinstance(val, list)
                or len(val) != 3
                or not all(
                    isinstance(v, (int, float)) and math.isfinite(v) for v in val
                )
            ):
                raise CalibrationError(f"{path}: {key} must be 3 finite numbers")
            if not all(lo <= v <= hi for v in val):
                raise CalibrationError(f"{path}: {key} out of bounds [{lo}, {hi}]")
            return tuple(float(v) for v in val)  # type: ignore[return-value]

        return cls(vec("gain", 0.01, 100.0), vec("offset", -10.0, 10.0))


def _pipeline_levels(frame: Frame) -> np.ndarray:
    """Frame data in 10-bit pipeline-level units.

    Float files (EXR) carry exact sample values: level = round(v * 1023).
    Integer files on the host's export grid (all codes multiples of 64)
    decode exactly: level = code / 64. Any other integer file (e.g. the
    16-bit source fixture) decodes as the pipeline level it represents,
    using the host's float32 sample decode:
    level = round(float32(code / 65535) * 1023).
    """
    if frame.is_float:
        v32 = frame.data.astype(np.float32)
        return np.round(v32.astype(np.float64) * 1023.0)
    codes = np.round(frame.data * CODES16)
    if bool(np.all(codes % HOST_LEVEL_CODES == 0)):
        return codes / HOST_LEVEL_CODES
    v32 = (codes / CODES16).astype(np.float32)
    return np.round(v32.astype(np.float64) * 1023.0)


def apply_transform(data: np.ndarray, cal: Calibration) -> np.ndarray:
    """out = clamp(in * gain + offset) per channel, in level units (float).

    `data` must be pipeline-normalized samples (10-bit level / 1023, the
    same grid REF's codes encode: code = level * 64), not raw 16-bit
    codes / 65535 — the export grid's full scale is 65472, so code/65535
    is off by a 65472/65535 scale factor.
    """
    out = data * np.asarray(cal.gain, dtype=np.float64) + np.asarray(
        cal.offset, dtype=np.float64
    )
    return np.clip(out, 0.0, 1.0) * 1023.0


def compare_frames(
    base: Frame, ref: Frame, cal: Calibration | None, tol_levels: float
) -> dict:
    """Compare `ref` against the expected transform of `base`.

    Returns
    -------
    dict
        Report with dims/bit-depth comparison, per-channel max/mean absolute
        error (in 16-bit code units, i.e. levels * 64), the raw 16-bit code
        difference (diagnostic) and the PASS/FAIL verdict.
    """
    report: dict = {
        "base": {
            "path": base.path,
            "fmt": base.fmt,
            "bits": base.bits,
            "dims": [base.width, base.height],
        },
        "ref": {
            "path": ref.path,
            "fmt": ref.fmt,
            "bits": ref.bits,
            "dims": [ref.width, ref.height],
        },
        "toleranceLevels": tol_levels,
        "toleranceCodes": tol_levels * HOST_LEVEL_CODES,
        "calibration": (
            None
            if cal is None
            else {"gain": list(cal.gain), "offset": list(cal.offset)}
        ),
    }
    if (base.width, base.height) != (ref.width, ref.height):
        report.update(
            {"pass": False, "failure": "dims-mismatch", "maxAbsErrorCodes": None}
        )
        return report
    base_lvl = _pipeline_levels(base)
    expected_lvl = (
        base_lvl if cal is None else apply_transform(base_lvl / 1023.0, cal)
    )
    ref_lvl = _pipeline_levels(ref)
    err_lvl = np.abs(ref_lvl - expected_lvl)
    raw_diff = np.abs(np.round(ref.data * CODES16) - np.round(base.data * CODES16))
    per_channel = {
        name: {
            "maxAbsErrorCodes": round(
                float(err_lvl[..., c].max()) * HOST_LEVEL_CODES, 3
            ),
            "meanAbsErrorCodes": round(
                float(err_lvl[..., c].mean()) * HOST_LEVEL_CODES, 3
            ),
        }
        for c, name in enumerate("RGB")
    }
    worst_lvl = (
        max(v["maxAbsErrorCodes"] for v in per_channel.values()) / HOST_LEVEL_CODES
    )
    report.update(
        {
            "perChannel": per_channel,
            "maxAbsErrorCodes": round(worst_lvl * HOST_LEVEL_CODES, 3),
            "maxAbsErrorLevels": round(worst_lvl, 3),
            "rawMaxCodeDiff16": round(float(raw_diff.max()), 3),
            "pass": bool(worst_lvl <= tol_levels),
            "failure": None if worst_lvl <= tol_levels else "error-above-tolerance",
        }
    )
    return report


def _write_tiff16(path: Path, data: np.ndarray) -> None:
    import tifffile

    codes = np.round(np.clip(data, 0.0, 1.0) * CODES16).astype(np.uint16)
    tifffile.imwrite(path, codes, photometric="rgb", metadata=None)


def _write_tiff16_codes(path: Path, codes: np.ndarray) -> None:
    import tifffile

    tifffile.imwrite(
        path,
        np.clip(codes, 0, 65535).astype(np.uint16),
        photometric="rgb",
        metadata=None,
    )


def self_test(out_path: Path | None) -> int:
    """Detect injected 1-code change, R/B swap, dims mismatch and a
    calibrated-pair scale bias (REF built from the raw code/65535 decode
    vs the plugin's export grid).

    The 1-code case writes the fixture and bumps every G sample by exactly
    one 16-bit code. Samples that sit just below a 10-bit level boundary
    (the finest step the host's export grid can express) cross it, so the
    tool must report rawMaxCodeDiff16 == 1 AND a FAIL.

    Returns
    -------
    int
        0 when every case behaved as required, 1 otherwise.
    """
    base = fixture_array()
    base_codes = np.round(base * CODES16)
    one_code_codes = base_codes.copy()
    one_code_codes[..., 1] += 1.0  # exactly one 16-bit code on every G sample
    rb_swap = base[..., [2, 1, 0]]
    dims_cut = base[:96, :128]  # half size
    cases = [
        ("identical-frames-pass", base, base, True, None, None),
        ("one-code-change-detected", base, one_code_codes, False, "G", True),
        ("rb-swap-detected", base, rb_swap, False, None, None),
        ("dims-mismatch-detected", base, dims_cut, False, None, None),
    ]
    results = []
    with tempfile.TemporaryDirectory() as tmp:
        for name, b, r, want_pass, want_channel, r_is_codes in cases:
            bp = Path(tmp) / f"{name}-base.tif"
            rp = Path(tmp) / f"{name}-ref.tif"
            _write_tiff16(bp, b)
            if r_is_codes:
                _write_tiff16_codes(rp, r)
            else:
                _write_tiff16(rp, r)
            rep = compare_frames(read_frame(bp), read_frame(rp), None, PASS_TOL_LEVELS)
            ok = rep["pass"] == want_pass
            if want_channel is not None:
                others = max(
                    per["maxAbsErrorCodes"]
                    for k, per in rep["perChannel"].items()
                    if k != want_channel
                )
                ok = ok and others <= PASS_TOL_LEVELS * HOST_LEVEL_CODES
                ok = ok and rep["perChannel"][want_channel]["maxAbsErrorCodes"] >= 1.0
            if name == "one-code-change-detected":
                ok = ok and rep["rawMaxCodeDiff16"] == 1.0
            if name == "rb-swap-detected":
                ok = ok and rep["maxAbsErrorCodes"] > 1000.0
            if name == "dims-mismatch-detected":
                ok = ok and rep["failure"] == "dims-mismatch"
            results.append(
                {
                    "case": name,
                    "pass": rep["pass"],
                    "expectedPass": want_pass,
                    "detected": ok,
                    "report": rep,
                }
            )
            print(
                f"[{'ok' if ok else 'FAIL'}] {name}: pass={rep['pass']} "
                f"maxErr={rep.get('maxAbsErrorCodes')} "
                f"raw16={rep.get('rawMaxCodeDiff16')}"
            )
        # Calibrated-pair scale bias (VAL-ORACLE-002): a REF built on the
        # plugin's export grid (levels/1023 -> codes = level*64) must match
        # the calibrated expectation to within pure grid rounding
        # (<= 0.5 level), while a REF built from the raw code/65535 decode
        # (the pre-2026-12-19 oracle bug) must show a measurably larger
        # error. The bias stays below the transform tolerance for the
        # committed calibrations, so the detector is the 0.5-level rounding
        # floor, not the PASS/FAIL verdict.
        cal = Calibration((1.25, 0.9, 1.1), (0.02, -0.03, 0.05))
        cal_tol = max(
            PASS_TOL_LEVELS, math.ceil(2 * (0.5 * cal.max_gain + 0.5)) / 2
        )
        bp = Path(tmp) / "calibrated-base.tif"
        _write_tiff16_codes(bp, np.round(base * 1023.0) * HOST_LEVEL_CODES)
        base_frame = read_frame(bp)
        ref_grid = np.round(
            apply_transform(_pipeline_levels(base_frame) / 1023.0, cal)
        ) * HOST_LEVEL_CODES
        ref_biased = np.round(
            apply_transform(base_frame.data, cal)
        ) * HOST_LEVEL_CODES
        grid_path = Path(tmp) / "calibrated-ref-grid.tif"
        biased_path = Path(tmp) / "calibrated-ref-code65535.tif"
        _write_tiff16_codes(grid_path, ref_grid)
        _write_tiff16_codes(biased_path, ref_biased)
        rep_grid = compare_frames(
            base_frame, read_frame(grid_path), cal, cal_tol
        )
        rep_biased = compare_frames(
            base_frame, read_frame(biased_path), cal, cal_tol
        )
        ok = (
            rep_grid["pass"]
            and rep_grid["maxAbsErrorLevels"] <= PASS_TOL_LEVELS + 1e-9
            and rep_biased["maxAbsErrorLevels"] > PASS_TOL_LEVELS
        )
        results.append(
            {
                "case": "calibrated-scale-bias-detected",
                "pass": rep_biased["pass"],
                "expectedPass": None,
                "detected": ok,
                "report": {"gridDecode": rep_grid, "code65535Decode": rep_biased},
            }
        )
        print(
            f"[{'ok' if ok else 'FAIL'}] calibrated-scale-bias-detected: "
            f"grid maxErr={rep_grid['maxAbsErrorLevels']} "
            f"code65535 maxErr={rep_biased['maxAbsErrorLevels']} "
            f"levels (grid must be <= {PASS_TOL_LEVELS} < code65535)"
        )
    all_ok = all(r["detected"] for r in results)
    if out_path:
        out_path.write_text(
            json.dumps({"selfTestPass": all_ok, "cases": results}, indent=2) + "\n"
        )
    print("SELF-TEST", "PASS" if all_ok else "FAIL")
    return 0 if all_ok else 1


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument(
        "base", nargs="?", type=Path, help="no-plugin export (expected source)"
    )
    ap.add_argument("ref", nargs="?", type=Path, help="with-plugin export (actual)")
    ap.add_argument(
        "--calibration",
        type=Path,
        default=None,
        help="calibration JSON; expected = gain/offset applied to BASE "
        "(omit for pass-through at defaults)",
    )
    ap.add_argument(
        "--tol-levels",
        type=float,
        default=None,
        help="override tolerance in 10-bit levels (default: "
        f"{PASS_TOL_LEVELS} pass-through, 0.5*max_gain+0.5 with calibration)",
    )
    ap.add_argument("--json", type=Path, default=None, help="write the report as JSON")
    ap.add_argument(
        "--self-test",
        action="store_true",
        help="run the oracle self-test instead of comparing",
    )
    args = ap.parse_args()
    if args.self_test:
        return self_test(args.json)
    if args.base is None or args.ref is None:
        ap.error("compare mode needs BASE and REF frame paths")
    cal = Calibration.from_json(args.calibration) if args.calibration else None
    tol = args.tol_levels
    if tol is None:
        tol = (
            PASS_TOL_LEVELS
            if cal is None
            else max(PASS_TOL_LEVELS, math.ceil(2 * (0.5 * cal.max_gain + 0.5)) / 2)
        )
    report = compare_frames(read_frame(args.base), read_frame(args.ref), cal, tol)
    if args.json:
        args.json.write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))
    return 0 if report["pass"] else 1


if __name__ == "__main__":
    sys.exit(main())
