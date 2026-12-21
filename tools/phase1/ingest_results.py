#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "tifffile", "pyyaml"]
# ///
"""Validate a filled manual-protocol results file (VAL-DOC-003).

Checks a results.yaml against the protocol's assertion list:
- completeness: every expected assertion id present with a final status
  (pass / fail / not_applicable) and the required fields (timestamp,
  build id, evidence, per-id extras such as Analyze presses or stats);
- build id: run-level and per-entry build ids must equal the build id
  embedded in the installed .ofx (VAL-HOST-005);
- evidence: every listed evidence file must exist inside the manual
  evidence directory;
- ORACLE-001: every frames entry {base, ref, calibration?} is checked with
  tools/phase1/frame_check.py (pass-through or documented transform).

Read-only: the results file is never modified. Exit 0 only when every
assertion is ready (evidence complete, build ids match, frame checks pass);
otherwise exit 1 with one flag line per problem.

Usage:
  uv run tools/phase1/ingest_results.py [RESULTS.yaml] [--json OUT] [--ofx PATH]

RESULTS.yaml defaults to docs/phase1/evidence/manual/results.yaml; evidence
and frame paths resolve relative to that file's directory. A synthetic
dry-run input lives at tools/phase1/ingest_selftest/synthetic-results.yaml
(never a real results file).
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from datetime import datetime
from pathlib import Path
from typing import Any

import yaml
from resolve_smoke import build_id_from_ofx

REPO = Path(__file__).resolve().parents[2]
INSTALLED_OFX = Path(
    "/usr/OFX/Plugins/ActinicDevelopSpike.ofx.bundle/"
    "Contents/Linux-x86-64/ActinicDevelopSpike.ofx"
)
DEFAULT_RESULTS = REPO / "docs" / "phase1" / "evidence" / "manual" / "results.yaml"

EXPECTED_IDS = [
    "VAL-HOST-002",
    "VAL-HOST-003",
    "VAL-HOST-004",
    "VAL-HOST-005",
    "VAL-IMPORT-001",
    "VAL-IMPORT-002",
    "VAL-IMPORT-003",
    "VAL-PERSIST-001",
    "VAL-PERSIST-002",
    "VAL-PERSIST-003",
    "VAL-PERSIST-004",
    "VAL-PERSIST-005",
    "VAL-PERSIST-006",
    "VAL-PERSIST-007",
    "VAL-ANALYZE-001",
    "VAL-ANALYZE-002",
    "VAL-ANALYZE-003",
    "VAL-ANALYZE-004",
    "VAL-RENDER-001",
    "VAL-RENDER-002",
    "VAL-RENDER-003",
]
STATUSES = ("pass", "fail", "not_applicable", "pending")


def parse_ts(text: Any) -> datetime | None:
    if not isinstance(text, str) or not text.strip():
        return None
    try:
        return datetime.fromisoformat(text.strip().replace("Z", "+00:00"))
    except ValueError:
        return None


def entry_flags(entry: dict[str, Any], installed: str | None, base: Path) -> list[str]:
    """Flags for one assertion entry (excluding frame checks)."""
    flags: list[str] = []
    status = entry.get("status")
    if status is None:
        flags.append("missing-field: status")
    elif status not in STATUSES:
        flags.append(f"bad-status: {status!r}")
    elif status == "pending":
        flags.append("pending")
    if status in ("pass", "fail", "not_applicable"):
        ts = parse_ts(entry.get("timestamp"))
        if ts is None:
            flags.append("missing-or-bad-field: timestamp")
        build = entry.get("build_id")
        if not build:
            flags.append("missing-field: build_id")
        elif build != installed:
            flags.append(f"build-id-mismatch: entry={build} installed={installed}")
        evidence = entry.get("evidence") or []
        if status in ("pass", "fail") and not evidence:
            flags.append("evidence-empty")
        else:
            for ev in evidence:
                if not isinstance(ev, str) or not ev.strip():
                    flags.append("bad-evidence-entry")
                    continue
                path = (base / ev).resolve()
                if not path.exists():
                    flags.append(f"evidence-missing: {ev}")
        if status == "not_applicable" and not str(entry.get("notes") or "").strip():
            flags.append("not_applicable-needs-notes")
    return flags


def press_flags(entry: dict[str, Any]) -> list[str]:
    """VAL-ANALYZE-001: >=5 presses, >=2 stills, one after restart."""
    presses = entry.get("presses")
    if not isinstance(presses, list) or len(presses) < 5:
        return ["presses-missing-or-fewer-than-5"]
    done = [p for p in presses if str(p.get("outcome") or "").strip()]
    if len(done) < 5:
        return [f"presses-outcome-recorded={len(done)} (need >=5)"]
    stills = {str(p.get("still")) for p in done}
    if len(stills) < 2:
        return [f"presses-stills={len(stills)} (need >=2)"]
    if not any("restart" in str(p.get("when", "")).lower() for p in done):
        return ["presses-no-after-restart"]
    return []


def stats_flags(entry: dict[str, Any]) -> list[str]:
    """VAL-ANALYZE-002: recorded in-Resolve statistics."""
    stats = entry.get("stats")
    if not isinstance(stats, dict):
        return ["stats-missing"]
    for key in ("min", "max", "mean"):
        vals = stats.get(key)
        if not isinstance(vals, list) or len(vals) != 3 or not all(
            isinstance(v, (int, float)) for v in vals
        ):
            return [f"stats.{key}-missing-or-not-3-numbers"]
    if not isinstance(stats.get("pixels"), int):
        return ["stats.pixels-missing"]
    return []


EXTRAS = {
    "VAL-ANALYZE-001": press_flags,
    "VAL-ANALYZE-002": stats_flags,
    "VAL-ANALYZE-004": lambda e: (
        []
        if isinstance(e.get("scenarios"), list)
        and sum(1 for s in e["scenarios"] if str(s.get("observed") or "").strip()) >= 5
        else ["scenarios-observed<5 (baseline, crop, flip, upstream, levels, managed)"]
    ),
}


def run_frame_checks(entries: dict[str, dict[str, Any]], base: Path) -> list[dict[str, Any]]:
    """ORACLE-001 checks for every frames entry across all assertions."""
    import frame_check

    reports: list[dict[str, Any]] = []
    for aid, entry in entries.items():
        frames = entry.get("frames") or []
        if not isinstance(frames, list):
            continue
        for i, spec in enumerate(frames):
            rec: dict[str, Any] = {"assertion": aid, "index": i}
            if not isinstance(spec, dict) or not spec.get("base") or not spec.get("ref"):
                rec.update(fail=True, reason="frame-entry-missing-base-or-ref")
                reports.append(rec)
                continue
            cal_name = spec.get("calibration")
            bpath, rpath = base / spec["base"], base / spec["ref"]
            if not bpath.exists() or not rpath.exists():
                missing = spec["base"] if not bpath.exists() else spec["ref"]
                rec.update(fail=True, reason=f"frame-file-missing: {missing}")
                reports.append(rec)
                continue
            try:
                cal = frame_check.Calibration.from_json(base / cal_name) if cal_name else None
                tol = (
                    frame_check.PASS_TOL_LEVELS
                    if cal is None
                    else max(
                        frame_check.PASS_TOL_LEVELS,
                        math.ceil(2 * (0.5 * cal.max_gain + 0.5)) / 2,
                    )
                )
                rep = frame_check.compare_frames(
                    frame_check.read_frame(bpath), frame_check.read_frame(rpath), cal, tol
                )
                rec.update(
                    fail=not rep.get("pass", False),
                    reason=None if rep.get("pass") else "frame-check-FAIL",
                    maxAbsErrorLevels=rep.get("maxAbsErrorLevels"),
                    maxAbsErrorCodes=rep.get("maxAbsErrorCodes"),
                    toleranceLevels=tol,
                )
            except Exception as exc:
                rec.update(fail=True, reason=f"frame-check-error: {exc!r}")
            reports.append(rec)
    return reports


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("results", nargs="?", type=Path, default=DEFAULT_RESULTS)
    ap.add_argument("--json", type=Path, default=None, help="write the report as JSON")
    ap.add_argument(
        "--ofx", type=Path, default=INSTALLED_OFX, help="installed .ofx to compare build ids against"
    )
    args = ap.parse_args()
    results_path = args.results
    if not results_path.exists():
        sys.exit(f"results file not found: {results_path}")
    base = results_path.parent
    data = yaml.safe_load(results_path.read_text())
    if not isinstance(data, dict) or not isinstance(data.get("assertions"), list):
        sys.exit("results file must be a mapping with an 'assertions' list")

    installed = build_id_from_ofx(args.ofx)
    rows: list[dict[str, Any]] = []
    entries: dict[str, dict[str, Any]] = {}

    run = data.get("run") or {}
    run_flags: list[str] = []
    for field in ("build_id", "resolve_build", "started", "finished"):
        if not str(run.get(field) or "").strip():
            run_flags.append(f"run.{field}-missing")
    if parse_ts(run.get("started")) is None:
        run_flags.append("run.started-bad-timestamp")
    if run.get("build_id") and run["build_id"] != installed:
        run_flags.append(f"run.build-id-mismatch: {run['build_id']} != {installed}")

    for entry in data["assertions"]:
        aid = entry.get("id")
        if aid not in EXPECTED_IDS:
            rows.append({"id": str(aid), "status": "?", "ready": False,
                         "flags": ["unknown-assertion-id"]})
            continue
        entries[aid] = entry
        flags = entry_flags(entry, installed, base)
        if aid in EXTRAS and entry.get("status") in ("pass", "fail"):
            flags += EXTRAS[aid](entry)
        rows.append({"id": aid, "status": entry.get("status"),
                     "ready": not flags, "flags": flags})
    for aid in EXPECTED_IDS:
        if aid not in entries:
            rows.append({"id": aid, "status": None, "ready": False,
                         "flags": ["missing-entry"]})

    checks = run_frame_checks(entries, base)
    if run_flags:
        rows.insert(0, {"id": "(run header)", "status": "?", "ready": False,
                        "flags": run_flags})

    width = max(len(r["id"]) for r in rows)
    for r in rows:
        state = "READY  " if r["ready"] else "FLAGGED"
        print(f"{r['id']:<{width}}  {r['status']!s:<15} {state} {'; '.join(r['flags'])}")
    for c in checks:
        tag = "FAIL" if c["fail"] else "PASS"
        detail = c.get("reason") or (
            f"maxErr={c.get('maxAbsErrorLevels')} levels "
            f"(tol {c.get('toleranceLevels')})"
        )
        print(f"frame-check {c['assertion']}[{c['index']}]: {tag} {detail}")
    n_assertions = sum(1 for r in rows if r["id"] != "(run header)")
    n_ready = sum(1 for r in rows if r["ready"])
    n_checks_bad = sum(1 for c in checks if c["fail"])
    ok = n_ready == len(rows) and n_checks_bad == 0
    print(f"\nsummary: {n_ready}/{n_assertions} assertions ready, "
          f"{len(checks) - n_checks_bad}/{len(checks)} frame checks pass")
    print("RESULT:", "READY" if ok else "NOT READY")
    if args.json:
        args.json.write_text(
            json.dumps(
                {"ready": ok, "installedBuildId": installed,
                 "rows": rows, "frameChecks": checks}, indent=2)
            + "\n"
        )
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
