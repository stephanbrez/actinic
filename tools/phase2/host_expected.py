#!/usr/bin/env python3
"""NegPy expected values + error budget for the Phase 2 host fixture
(VAL-HOST-005 part 1, NegPy-side generator).

Runs the pinned NegPy NormalizationProcessor on the host fixture's
full-precision patch transmittances AND on the 16-bit codes the committed
TIFF actually stores, with the committed host calibration. The expected
values come from NegPy only (no math re-implemented here); the tool computes
the input-quantization error budget — max |expected_full - expected_stored|
in 10-bit export levels over the compared patch interiors — and asserts the
documented budget of 0.25 levels.

Run with the pinned venv (never with uv; NegPy pin guard applies):

  NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python \
      tools/phase2/host_expected.py cache/phase0/negpy --capture
  NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python \
      tools/phase2/host_expected.py cache/phase0/negpy --check

--capture writes fixtures/phase2/host/expected.json and refreshes
fixtures/phase2/host/SHA256SUMS; --check never writes.
"""

from __future__ import annotations

import argparse
import dataclasses
import hashlib
import json
import subprocess
import sys
from pathlib import Path

PIN = "95003af8f82a1f9e2fc284b3456f0b4cbff2e667"
LEVELS = 1023.0  # 10-bit export levels
BUDGET_LEVELS = 0.25

REPO = Path(__file__).resolve().parents[2]
HOST = REPO / "fixtures" / "phase2" / "host"


def _pin_guard(source: Path) -> str:
    revision = subprocess.check_output(
        ["git", "-C", str(source), "rev-parse", "HEAD"], text=True
    ).strip()
    if revision != PIN or subprocess.check_output(
        ["git", "-C", str(source), "status", "--porcelain", "--untracked-files=no"]
    ):
        raise SystemExit("Expected an unmodified pinned NegPy checkout")
    return revision


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _config(ProcessConfig, ProcessMode, CrosstalkProfiles, default_name, cal: dict):
    """Committed calibration JSON -> NegPy ProcessConfig (same mapping as the
    plugin's importer; validated against it by VAL-CROSS-001).

    The profile NAME is resolved to its matrix with NegPy's own
    CrosstalkProfiles parser and passed as crosstalk_matrix: the render path
    consumes the crosstalk_matrix field (normalization.py
    resolve_crosstalk_matrix) — a bare crosstalk_profile name would silently
    fall back to DEFAULT_CROSSTALK_MATRIX (found 2026-12-28, VAL-HOST-002)."""
    b = cal["bounds"]
    profile = cal.get("crosstalk", {}).get("profile", default_name)
    kwargs = dict(
        local_floors=tuple(float(v) for v in b["floors"]),
        local_ceils=tuple(float(v) for v in b["ceils"]),
        white_point_offset=float(cal.get("white_point_offset", 0.0)),
        black_point_offset=float(cal.get("black_point_offset", 0.0)),
        crosstalk_profile=profile,
        crosstalk_strength=float(cal.get("crosstalk", {}).get("strength", 0.0)),
    )
    if profile != default_name:
        matrix = CrosstalkProfiles.get_matrix(profile)
        if not matrix:
            raise SystemExit(f"bundled crosstalk profile missing in NegPy: {profile!r}")
        kwargs["crosstalk_matrix"] = tuple(float(v) for v in matrix)
    if "manual_dmax" in b:
        kwargs["manual_dmax"] = tuple(float(v) for v in b["manual_dmax"])
    if "manual_dmin" in b:
        kwargs["manual_dmin"] = tuple(float(v) for v in b["manual_dmin"])
    wt = cal.get("white_point_trim")
    if wt:
        kwargs["white_point_trim_red"], kwargs["white_point_trim_green"], kwargs["white_point_trim_blue"] = (
            float(wt[0]), float(wt[1]), float(wt[2]))
    bt = cal.get("black_point_trim")
    if bt:
        kwargs["black_point_trim_red"], kwargs["black_point_trim_green"], kwargs["black_point_trim_blue"] = (
            float(bt[0]), float(bt[1]), float(bt[2]))
    mode = cal["process_mode"]
    if mode not in ("Color Negative", "B&W Negative"):
        raise SystemExit(f"host calibration process_mode {mode!r} is not a Phase 2 mode")
    kwargs["process_mode"] = {"Color Negative": ProcessMode.C41, "B&W Negative": ProcessMode.BW}[mode]
    return ProcessConfig(**kwargs)


def run(source: Path, capture: bool) -> int:
    revision = _pin_guard(source)
    sys.path.insert(0, str(source))
    import numpy as np
    import negpy
    import tifffile

    if Path(negpy.__file__).resolve() != (source / "negpy" / "__init__.py").resolve():
        raise SystemExit(f"negpy imports from {negpy.__file__}, not the pinned checkout")

    from negpy.domain.interfaces import PipelineContext
    from negpy.features.exposure.processor import NormalizationProcessor
    import negpy.features.exposure.processor as processor_module
    import negpy.features.exposure.normalization as normalization_module
    from negpy.features.process.models import ProcessConfig, ProcessMode
    from negpy.services.assets.crosstalk import DEFAULT_NAME, CrosstalkProfiles

    def forbid_auto_analysis(*_args, **_kwargs):
        raise AssertionError("automatic bounds analysis ran; fixed-calibration expected values must never analyze")

    processor_module.analyze_log_exposure_bounds_from_log = forbid_auto_analysis
    normalization_module.analyze_log_exposure_bounds_from_log = forbid_auto_analysis

    patches_doc = json.loads((HOST / "patches.json").read_text())
    cal = json.loads((HOST / "host-calibration.json").read_text())
    config = _config(ProcessConfig, ProcessMode, CrosstalkProfiles, DEFAULT_NAME, cal)
    if not config.is_local_initialized:
        raise SystemExit("host calibration has all-zero floors; NegPy would auto-analyze")

    width, height = patches_doc["width"], patches_doc["height"]
    inset = patches_doc["compareInset"]
    full = np.empty((height, width, 3), np.float32)
    for p in patches_doc["patches"]:
        y, x, t = p["y"], p["x"], p["t"]
        full[y : y + patches_doc["patchSize"], x : x + patches_doc["patchSize"], :] = np.asarray(
            t, dtype=np.float32
        )
    codes = tifffile.imread(HOST / patches_doc["tiff"])
    if codes.dtype != np.uint16 or codes.shape != (height, width, 3):
        raise SystemExit(f"unexpected fixture TIFF {codes.shape} {codes.dtype}")
    # The host decodes the 16-bit fixture as float32 samples: code / 65535.
    stored = codes.astype(np.float32) / np.float32(patches_doc["codeMax"])

    context = PipelineContext(
        original_size=(height, width), scale_factor=1.0, process_mode=config.process_mode
    )
    normalized_full = NormalizationProcessor(config).process(full, context)
    normalized_stored = NormalizationProcessor(config).process(stored, context)
    for name, arr in (("full", normalized_full), ("stored", normalized_stored)):
        if arr.shape != (height, width, 3) or not np.isfinite(arr).all():
            raise SystemExit(f"NegPy returned a bad {name} array")

    patch_records = []
    budget = 0.0
    budget_patch = None
    for p in patches_doc["patches"]:
        y, x = p["y"], p["x"]
        sl = (
            slice(y + inset, y + patches_doc["patchSize"] - inset),
            slice(x + inset, x + patches_doc["patchSize"] - inset),
        )
        for tag, img in (("full", full), ("stored", stored)):
            block = img[sl]
            if not (block == block[0, 0]).all():
                raise SystemExit(f"patch {p['name']} is not piecewise-constant ({tag})")
        v_full = normalized_full[sl].reshape(-1, 3).mean(axis=0)
        v_stored = normalized_stored[sl].reshape(-1, 3).mean(axis=0)
        err = np.abs(v_full - v_stored) * LEVELS
        if float(err.max()) > budget:
            budget = float(err.max())
            budget_patch = p["name"]
        patch_records.append(
            {
                "name": p["name"],
                "x": x,
                "y": y,
                "t": [float(v) for v in p["t"]],
                "expected": [float(v) for v in v_full],
                "expectedFromStoredCodes": [float(v) for v in v_stored],
                "quantErrorLevels": [round(float(v), 6) for v in err],
                "outOfRange": [bool(v < 0.0 or v > 1.0) for v in v_full],
            }
        )

    if budget > BUDGET_LEVELS:
        raise SystemExit(
            f"input-quantization error budget exceeded: {budget:.4f} levels > {BUDGET_LEVELS} "
            f"(worst patch {budget_patch}); shrink the low-T patch transmittances or widen the "
            "calibration spans"
        )

    doc = {
        "description": "NegPy expected values for the Phase 2 host patch fixture "
        "(VAL-HOST-005): NormalizationProcessor(config).process on the full-precision "
        "patch transmittances and on the 16-bit codes the committed TIFF stores",
        "negpyPin": revision,
        "negpyFile": str(Path(negpy.__file__).resolve().relative_to(REPO)),
        "calibration": "host-calibration.json",
        "calibrationSha256": _sha256(HOST / "host-calibration.json"),
        "fixtureTiff": patches_doc["tiff"],
        "fixtureSha256": _sha256(HOST / patches_doc["tiff"]),
        "patchesSha256": _sha256(HOST / "patches.json"),
        "config": json.loads(json.dumps(dataclasses.asdict(config))),
        "levels": LEVELS,
        "budgetLevels": BUDGET_LEVELS,
        "budgetMeasuredLevels": round(budget, 6),
        "budgetWorstPatch": budget_patch,
        "noAnalysisRan": True,
        "patches": patch_records,
    }

    if capture:
        (HOST / "expected.json").write_text(json.dumps(doc, indent=2) + "\n")
        lines = []
        for name in (patches_doc["tiff"], "patches.json", "expected.json"):
            lines.append(f"{_sha256(HOST / name)}  {name}")
        (HOST / "SHA256SUMS").write_text("\n".join(lines) + "\n")
        print(
            json.dumps(
                {
                    "captured": str(HOST / "expected.json"),
                    "patches": len(patch_records),
                    "budgetLevels": round(budget, 6),
                    "budgetWorstPatch": budget_patch,
                    "outOfRangePatches": sum(
                        1 for p in patch_records if any(p["outOfRange"])
                    ),
                    "negativePatches": sum(
                        1 for p in patch_records if any(v < 0 for v in p["expected"])
                    ),
                    "aboveOnePatches": sum(
                        1 for p in patch_records if any(v > 1 for v in p["expected"])
                    ),
                }
            )
        )
        return 0

    # --check: recompute and byte-compare against the committed file.
    committed = json.loads((HOST / "expected.json").read_text())
    if committed == doc:
        print(
            json.dumps(
                {
                    "check": "ok",
                    "patches": len(patch_records),
                    "budgetLevels": round(budget, 6),
                    "sha256": _sha256(HOST / "expected.json"),
                }
            )
        )
        return 0
    diff_keys = sorted(
        k for k in set(committed) | set(doc) if committed.get(k) != doc.get(k)
    )
    raise SystemExit(f"expected.json drifted from a fresh NegPy run; differing keys: {diff_keys}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("source", type=Path, help="pinned NegPy checkout")
    group = ap.add_mutually_exclusive_group(required=True)
    group.add_argument("--capture", action="store_true", help="write expected.json")
    group.add_argument("--check", action="store_true", help="recompute and compare; never writes")
    args = ap.parse_args()
    return run(args.source.resolve(), args.capture)


if __name__ == "__main__":
    sys.exit(main())
