#!/usr/bin/env python3
"""Write schema-v2 calibration JSON from each recorded NegPy golden config.

Independent of the C++ code: reads fixtures/phase2/index.json (captured by
reference.py from the pinned NegPy) and emits one calibration file per case into
fixtures/phase2/calibrations/. The cross-check runner (ofx/tools/cross_check.cpp)
feeds each file through the plugin's real parser -> param mapping -> render path
and compares against the NegPy normalized goldens (VAL-CROSS-001).

Deliberately NOT copied from the config: the baked `crosstalk_matrix` (the
schema carries the profile NAME; the plugin resolves it from its compiled table,
so a table/extract mismatch fails the cross check) and every ProcessConfig field
the normalization render does not read.

Usage:
  uv run tools/phase2/convert_goldens.py fixtures/phase2 --capture
  uv run tools/phase2/convert_goldens.py fixtures/phase2 --check   # never writes
"""

import argparse
import json
import sys
from pathlib import Path


def calibration_for(name: str, record: dict, negpy_commit: str) -> dict:
    config = record["config"]
    bounds = {
        "floors": config["local_floors"],
        "ceils": config["local_ceils"],
    }
    if config["manual_dmax"] is not None:
        bounds["manual_dmax"] = config["manual_dmax"]
    if config["manual_dmin"] is not None:
        bounds["manual_dmin"] = config["manual_dmin"]
    cal = {
        "schema_version": 2,
        "process_mode": config["process_mode"],
        "bounds": bounds,
        "white_point_offset": config["white_point_offset"],
        "black_point_offset": config["black_point_offset"],
        "white_point_trim": [
            config["white_point_trim_red"],
            config["white_point_trim_green"],
            config["white_point_trim_blue"],
        ],
        "black_point_trim": [
            config["black_point_trim_red"],
            config["black_point_trim_green"],
            config["black_point_trim_blue"],
        ],
        "crosstalk": {
            "profile": config["crosstalk_profile"],
            "strength": config["crosstalk_strength"],
        },
        "metrics": {
            "pre_trim_floors": record["pre_trim_floors"],
            "pre_trim_ceils": record["pre_trim_ceils"],
        },
        "provenance": {
            "source": f"tools/phase2/convert_goldens.py from fixtures/phase2/index.json (case {name})",
            "negpy_commit": negpy_commit,
        },
    }
    return cal


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("fixtures", type=Path, help="golden fixture directory (fixtures/phase2)")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--capture", action="store_true", help="write fixtures/phase2/calibrations/")
    group.add_argument("--check", action="store_true", help="compare to the committed files")
    args = parser.parse_args()

    index = json.loads((args.fixtures / "index.json").read_text())
    cal_dir = args.fixtures / "calibrations"
    written = 0
    mismatches = []
    for name, record in index["cases"].items():
        text = json.dumps(calibration_for(name, record, index["negpy_commit"]), indent=2) + "\n"
        path = cal_dir / f"{name}.json"
        if args.capture:
            cal_dir.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        else:
            if not path.exists():
                mismatches.append(f"{name}: missing {path}")
                continue
            if json.loads(path.read_text()) != json.loads(text):
                mismatches.append(f"{name}: committed {path.name} differs from the converter")
        written += 1

    if mismatches:
        print(json.dumps({"status": "failed", "failures": mismatches}, indent=2))
        return 1
    print(json.dumps({
        "status": "captured" if args.capture else "passed",
        "calibrations": written,
        "directory": str(cal_dir),
    }))
    return 0


if __name__ == "__main__":
    sys.exit(main())
