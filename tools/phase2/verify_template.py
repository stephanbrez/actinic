#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = []
# ///
"""Verify a .drp template made by drp_template_helper.py (VAL-HOST-005 part 4).

Records the template binding (drp sha256, plugin build id, render-logged
param-schema version, calibration sha256, fixture sha256) and refuses with a
non-zero exit and a clear message when the template is stale or uncalibrated:

  - the .drp file no longer matches the manifest's recorded sha256;
  - the installed plugin build id differs from the one the template was made
    with (any ofx source change -> new build id -> regenerate the template);
  - the committed calibration JSON or host fixture changed (sha256 differs);
  - the template is uncalibrated (no Import happened, e.g. a helper dry-run);
  - values parsed from the .drp itself (when the format is readable) disagree
    with the manifest or the committed files.

The W-HOST-B calibrated harness imports the same check (import
`verify_template` and call `refuse_stale_template`) before rendering with a
template; render-logged param-schema/calibration mismatches fail there too.

Usage:
  uv run tools/phase2/verify_template.py cache/phase2-host/<name>.drp
                                           [--manifest PATH]

Writes cache/phase2-host/<name>.verified.json (the recorded binding) and
prints it. Exit 0 = template current; exit 2 = refusal (stale/uncalibrated).
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import sys
import zipfile
from pathlib import Path
from typing import Any

REPO = Path(__file__).resolve().parents[2]
INSTALLED_OFX = Path(
    "/usr/OFX/Plugins/ActinicDevelop.ofx.bundle/Contents/Linux-x86-64/ActinicDevelop.ofx"
)
OUT_DIR = REPO / "cache" / "phase2-host"


def sha256_of(path: Path) -> str | None:
    if not path.exists():
        return None
    return hashlib.sha256(path.read_bytes()).hexdigest()


def build_id_from_ofx(path: Path) -> str | None:
    try:
        blob = path.read_bytes()
    except OSError:
        return None
    marker = b"actinic-p2-"
    idx = blob.find(marker)
    while idx != -1:
        end = idx
        while end < len(blob) and blob[end : end + 1] in b"0123456789abcdefactinic-p2-+":
            end += 1
        cand = blob[idx:end].decode("ascii", "ignore")
        if len(cand) > len(marker):
            return cand
        idx = blob.find(marker, idx + 1)
    return None


def scan_drp(path: Path) -> dict[str, Any]:
    """Opportunistic parse of the .drp: param-schema version + provenance sha.

    The .drp layout is a Resolve-internal archive; when its members are
    text-readable the recorded param values can be read back directly. When
    not readable the verify falls back to the manifest (recorded at creation
    from the render log) and says so.
    """
    found: dict[str, Any] = {"source": None, "paramSchemaVersion": None, "provContentSha256": None}
    patterns = {
        "paramSchemaVersion": re.compile(r"paramSchemaVersion[^0-9]{0,8}([0-9]+)"),
        "provContentSha256": re.compile(r"provContentSha256[^0-9a-f]{0,8}([0-9a-f]{64})"),
    }

    def scan_text(text: str, source: str) -> bool:
        hit = False
        for key, rx in patterns.items():
            if found[key] is None:
                m = rx.search(text)
                if m:
                    found[key] = m.group(1)
                    found["source"] = source
                    hit = True
        return hit

    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as zf:
            for info in zf.infolist():
                if info.file_size > 256 * 1024 * 1024:
                    continue
                with zf.open(info) as fh:
                    text = fh.read().decode("utf-8", errors="ignore")
                if scan_text(text, f"zip:{info.filename}"):
                    # Keep scanning: later members may carry the other field.
                    pass
        found["format"] = "zip"
        return found
    try:
        text = path.read_text(errors="ignore")
    except OSError as exc:
        found["format"] = f"unreadable: {exc}"
        return found
    if scan_text(text, "raw"):
        found["format"] = "raw-text"
    else:
        found["format"] = "unparsed (no readable param fields; manifest is the record)"
    return found


def refuse(reason: str) -> None:
    print(f"REFUSED: {reason}", file=sys.stderr)
    raise SystemExit(2)


def refuse_stale_template(manifest_path: Path, manifest: dict[str, Any]) -> dict[str, Any]:
    """Shared staleness check (also used by the calibrated host harness)."""
    drp_path = Path(manifest["drp"])
    if not drp_path.exists():
        refuse(f"template .drp missing: {drp_path}")
    got = sha256_of(drp_path)
    if got != manifest.get("drpSha256"):
        refuse(
            f".drp sha256 changed since the template was exported "
            f"({got} != {manifest.get('drpSha256')}); re-export or remake the template"
        )

    installed = build_id_from_ofx(INSTALLED_OFX)
    if installed is None:
        refuse(f"plugin not installed at {INSTALLED_OFX}")
    if installed != manifest.get("buildId"):
        refuse(
            f"plugin build id changed since template creation "
            f"({installed} != {manifest.get('buildId')}); the template binds old param ids - "
            "remake it with drp_template_helper.py"
        )

    cal = manifest.get("calibration")
    if not cal or not manifest.get("calibrated"):
        refuse(
            "template is uncalibrated (no calibration was imported when it was "
            "exported; helper dry-run?); run drp_template_helper.py create and "
            "press Import, then re-verify"
        )
    cal_path = Path(cal["path"])
    if not cal_path.exists():
        refuse(f"recorded calibration file missing: {cal_path}")
    cal_now = sha256_of(cal_path)
    if cal_now != cal.get("sha256"):
        refuse(
            f"committed calibration changed since template creation "
            f"({cal_now} != {cal.get('sha256')}); remake the template"
        )

    fixture = manifest.get("fixture") or {}
    fixture_path = Path(fixture.get("path", ""))
    if not fixture_path.exists():
        refuse(f"recorded fixture file missing: {fixture_path}")
    fixture_now = sha256_of(fixture_path)
    if fixture_now != fixture.get("sha256"):
        refuse(
            f"host fixture changed since template creation "
            f"({fixture_now} != {fixture.get('sha256')}); remake the template"
        )

    render = manifest.get("renderLog") or {}
    param_schema = manifest.get("paramSchemaVersion")
    if not param_schema or render.get("paramSchema") != param_schema:
        refuse(
            f"manifest param-schema version inconsistent "
            f"(recorded {param_schema!r}, render log {render.get('paramSchema')!r})"
        )

    parsed = scan_drp(drp_path)
    if parsed.get("provContentSha256") and parsed["provContentSha256"] != cal.get("sha256"):
        refuse(
            f".drp carries calibration sha256 {parsed['provContentSha256']} but the committed "
            f"calibration is {cal.get('sha256')}; stale or wrong template - remake it"
        )
    if parsed.get("paramSchemaVersion") and parsed["paramSchemaVersion"] != param_schema:
        refuse(
            f".drp carries param-schema version {parsed['paramSchemaVersion']} but the template "
            f"was recorded with {param_schema}; remake it"
        )
    return {
        "drpSha256": got,
        "buildId": installed,
        "paramSchemaVersion": param_schema,
        "calibrationSha256": cal.get("sha256"),
        "fixtureSha256": fixture.get("sha256"),
        "drpParse": parsed,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("drp", type=Path, help="template .drp (cache/phase2-host/<name>.drp)")
    ap.add_argument("--manifest", type=Path, default=None, help="manifest (default: <drp stem>.manifest.json)")
    args = ap.parse_args()
    drp_path = args.drp
    if not drp_path.exists():
        print(f"REFUSED: {drp_path} does not exist", file=sys.stderr)
        return 2
    manifest_path = args.manifest or drp_path.with_name(drp_path.stem + ".manifest.json")
    if not manifest_path.exists():
        print(
            f"REFUSED: manifest {manifest_path} missing; the template was not made by "
            "drp_template_helper.py",
            file=sys.stderr,
        )
        return 2
    try:
        manifest = json.loads(manifest_path.read_text())
    except json.JSONDecodeError as exc:
        print(f"REFUSED: manifest {manifest_path} is not valid JSON: {exc}", file=sys.stderr)
        return 2

    record = refuse_stale_template(manifest_path, manifest)
    record.update(
        {
            "template": manifest.get("template"),
            "drp": str(drp_path),
            "manifest": str(manifest_path),
            "calibration": manifest.get("calibration", {}).get("path"),
            "fixture": manifest.get("fixture", {}).get("path"),
            "verifiedUtc": __import__("time").strftime("%Y-%m-%dT%H:%M:%SZ", __import__("time").gmtime()),
        }
    )
    out_path = drp_path.with_name(drp_path.stem + ".verified.json")
    out_path.write_text(json.dumps(record, indent=2) + "\n")
    print(json.dumps(record, indent=2))
    print(f"verified: {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
