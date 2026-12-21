#!/usr/bin/env python3
"""Compare the port's crosstalk-matrix resolution against NegPy's (VAL-PORT-004).

Runs the pinned NegPy's own `effective_crosstalk_matrix` (negpy/features/exposure/
normalization.py:168-205) for every bundled profile x process mode {C41, BW} x
strength {0, 0.25, 0.5, 1.0 (NegPy's slider max, desktop/view/sidebar/sensor.py:
119-120)}, and compares to the port's resolution emitted by:

    actinic_port_diff --matrix-sweep

The port resolves from its compiled table (ofx/src/crosstalk_table.gen.h); this
tool never reads that table -- the comparison is NegPy's math vs the port's math.

Run with the pinned venv:

  NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python \
      tools/phase2/matrix_sweep.py cache/phase0/negpy ofx/build/actinic_port_diff \
      [--report matrix_sweep.json]
"""

import argparse
import json
import subprocess
import sys
from pathlib import Path

PIN = "95003af8f82a1f9e2fc284b3456f0b4cbff2e667"
TOLERANCE = 1e-12  # VAL-PORT-004: any mismatch > 1e-12 in the f64 resolve fails
STRENGTHS = (0.0, 0.25, 0.5, 1.0)


def _pin_guard(source: Path) -> str:
    revision = subprocess.check_output(
        ["git", "-C", str(source), "rev-parse", "HEAD"], text=True
    ).strip()
    if revision != PIN or subprocess.check_output(
        ["git", "-C", str(source), "status", "--porcelain", "--untracked-files=no"]
    ):
        raise SystemExit("Expected an unmodified pinned NegPy checkout")
    return revision


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("source", type=Path, help="pinned NegPy checkout")
    parser.add_argument("port_binary", type=Path, help="built actinic_port_diff")
    parser.add_argument("--report", type=Path, help="also write the JSON report here")
    args = parser.parse_args()

    revision = _pin_guard(args.source.resolve())
    sys.path.insert(0, str(args.source.resolve()))

    from negpy.features.exposure.normalization import effective_crosstalk_matrix
    from negpy.features.process.models import ProcessConfig, ProcessMode
    from negpy.services.assets.crosstalk import DEFAULT_NAME, CrosstalkProfiles

    profiles = {DEFAULT_NAME: None, **CrosstalkProfiles.scan_bundled()}

    expected = {}
    for name, matrix in profiles.items():
        for mode in (ProcessMode.C41, ProcessMode.BW):
            for strength in STRENGTHS:
                config = ProcessConfig(
                    crosstalk_strength=strength,
                    crosstalk_matrix=None if matrix is None else tuple(float(v) for v in matrix),
                    crosstalk_process=CrosstalkProfiles.get_process(name),
                )
                unmix = effective_crosstalk_matrix(config, mode)
                key = f"{name}|{str(mode)}|{strength:.17g}"
                expected[key] = (
                    None if unmix is None else [[float(v) for v in row] for row in unmix]
                )

    proc = subprocess.run(
        [str(args.port_binary), "--matrix-sweep"], capture_output=True, text=True
    )
    if proc.returncode != 0:
        raise SystemExit(f"port --matrix-sweep failed: rc={proc.returncode} {proc.stderr}")
    port = json.loads(proc.stdout)["sweep"]

    missing = sorted(set(expected) - set(port))
    extra = sorted(set(port) - set(expected))
    entries = {}
    failures = []
    worst = 0.0
    for key in sorted(expected):
        exp = expected[key]
        got = port.get(key)
        if exp is None or got is None:
            ok = exp is None and got is None
            diff = 0.0 if ok else float("inf")
        else:
            flat_e = [v for row in exp for v in row]
            diff = max(abs(a - b) for a, b in zip(flat_e, got)) if len(flat_e) == len(got) else float("inf")
            ok = diff <= TOLERANCE
        worst = max(worst, diff)
        entries[key] = {"max_abs": diff, "pass": ok}
        if not ok:
            failures.append(key)

    report = {
        "tool": "tools/phase2/matrix_sweep.py",
        "negpy_commit": revision,
        "port_binary": str(args.port_binary),
        "tolerance_abs": TOLERANCE,
        "profiles": len(profiles),
        "process_modes": ["Color Negative", "B&W Negative"],
        "strengths": list(STRENGTHS),
        "entries": len(entries),
        "max_abs": worst,
        "pass": not failures and not missing and not extra,
        "missing_keys": missing,
        "extra_keys": extra,
        "failures": failures,
        "results": entries,
    }
    text = json.dumps(report, indent=2) + "\n"
    if args.report:
        args.report.write_text(text)
    print(text)
    return 0 if report["pass"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
