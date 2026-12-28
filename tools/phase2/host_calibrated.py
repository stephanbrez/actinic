#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy>=2", "tifffile>=2024"]
# ///
"""Calibrated host harness for Actinic Develop (VAL-HOST-002/003/004/006).

Extends the Phase 2 host harness (tools/phase2/host_harness.py, VAL-HOST-001)
with calibrated runs against the user-made .drp template
(cache/phase2-host/template.drp, made once by drp_template_helper.py create
and verified by verify_template.py). GUI mode only — AGENTS.md records that
-nogui does not connect on this host. Resolve is always quit; only the
instance this script launched is ever stopped.

Preflight (no Resolve; run standalone with --check-only):
  - host fixture SHA256SUMS check;
  - template staleness refusal (verify_template.refuse_stale_template: .drp
    sha256, build id, calibration/fixture shas, param schema, .drp parse);
  - expected.json cross-check: its calibration/fixture sha256 must match the
    template manifest and the committed files; the measured input-quantization
    error budget must stay within the declared budget;
  - fresh NegPy regeneration check: host_expected.py --check on the pinned
    venv (expected values come from the NegPy generator only, never
    hand-written);
  - stale-refusal demos: harness --check-only runs against a doctored
    manifest fixture sha and a doctored expected.json calibration sha must
    exit non-zero with a clear message.

Session 1 (VAL-HOST-002 + 003): imports the template
(ProjectManager.ImportProject + LoadProject), reads the template settings
back, exports the no-plugin still (identity vs fixture <= 0.5 levels), exports
the calibrated native still --repeats times (byte-identical required), switches
the timeline resolution to 2x/0.5x with Project.SetSettings (the method the
VAL-HOST-005 probe recorded as working) with settings readback and export
dimensions check, compares every patch interior (margin >= 8 px on the native
fixture grid, scaled with the export) to the NegPy expected values (<= 1.0
level in-range, exact 0/1023 clamps out-of-range), and parses the plugin
render log (build id, paramSchema, provSha256, render scale/window; renders
attributed per export by log-offset counting; sub-window (tiled) renders
recorded, absence recorded as characterization). VAL-HOST-003 requires a
non-unit render scale: when no observed render has scale != 1 (this host
renders every timeline resolution at scale 1.0; superScale and the timeline
proxy settings were exercised too) the target is reported BLOCKED, not passed.

Session 2 (VAL-HOST-004): moves the calibration JSON away, re-imports the
template in a fresh Resolve process, exports the calibrated still, requires
byte-identity with the session-1 native export, and restores the JSON
(always, via finally).

Session 3 (VAL-HOST-006): imports a fresh copy of the template, exports one
unmanaged calibrated still, switches colorScienceMode to DaVinci YRGB Color
Managed by script with readback, exports the calibrated and a no-plugin
still, compares patch levels managed vs unmanaged and no-plugin managed vs
fixture, and writes a finding summary. Blocked (not failed) when the switch
cannot be scripted.

Exit codes: 0 all targets pass; 1 any target failed; 2 preflight refusal
(stale template/expected); 3 any target blocked (VAL-HOST-003 render scale,
VAL-HOST-006 color science).

Usage:
  uv run tools/phase2/host_calibrated.py [--out DIR] [--drp PATH]
      [--manifest PATH] [--expected PATH] [--repeats N] [--check-only]
      [--keep-resolve]

Writes (default docs/phase2/evidence/host-calibrated-<UTC stamp>/):
  result.json, stdout.txt, frames/, plugin-log-s{1,2,3}.json,
  resolve-s{1,2,3}-launch.log.txt, stale-demo-*.json
"""

from __future__ import annotations

import argparse
import copy
import json
import traceback
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "phase1"))
sys.path.insert(0, str(Path(__file__).resolve().parent))  # phase2 harness modules first

import numpy as np  # noqa: E402

import frame_check  # noqa: E402  (Phase 1 numeric oracle, reused unmodified)
from frameio import read_frame  # noqa: E402
from host_harness import (  # noqa: E402
    BUILT_OFX,
    HOST_DIR,
    INSTALLED_OFX,
    PLUGIN_ID,
    _export,
    _export_n,
    build_id_from_ofx,
    log_line,
    no_other_resolve,
    verify_fixture,
)
from resolve_smoke import (  # noqa: E402
    PLUGIN_LOG,
    connect,
    export_frame,
    launch_resolve,
    ofx_log_lines,
    resolve_env,
    sha256_of,
    stop_resolve,
    write_result,
)
from verify_template import refuse_stale_template  # noqa: E402

CALIBRATION = HOST_DIR / "host-calibration.json"
FIXTURE = HOST_DIR / "host-fixture-640x512-16bit.tif"
PATCHES_DOC = HOST_DIR / "patches.json"
DEFAULT_DRP = REPO / "cache" / "phase2-host" / "template.drp"
NEGPY_SOURCE = REPO / "cache" / "phase0" / "negpy"
NEGPY_PY = NEGPY_SOURCE / ".venv" / "bin" / "python"

NATIVE_W, NATIVE_H = 640, 512
IDENTITY_TOL_LEVELS = 0.5  # fixture vs no-plugin export (decode rounding)
PATCH_TOL_LEVELS = 1.0  # contract tolerance for in-range patches
EXPORT_INSET_NATIVE_PX = 8  # patch-interior margin on the native fixture grid
RES_KEYS = ("timelineResolutionWidth", "timelineResolutionHeight")
SCALES = (("native", NATIVE_W, NATIVE_H), ("2x", 1280, 1024), ("0.5x", 320, 256))
MANAGED_CANDIDATES = ("davinciYRGBColorManaged", "davinciYRGBColorManagedv2")
MANAGED_EXTRA_KEYS = (
    "isAutoColorManage",
    "rcmPresetMode",
    "separateColorSpaceAndGamma",
    "videoDataLevels",
)


def _refuse(reason: str) -> None:
    print(f"REFUSED: {reason}", file=sys.stderr)
    raise SystemExit(2)


def _same(value: Any, requested: Any) -> bool:
    if str(value) == str(requested):
        return True
    try:
        return float(value) == float(requested)  # type: ignore[arg-type]
    except (TypeError, ValueError):
        return False


# ------------------------------------------------------------------ preflight
def preflight(
    out: Path,
    drp: Path,
    manifest: dict[str, Any],
    manifest_path: Path,
    expected: dict[str, Any],
    expected_path: Path,
    demos: bool,
) -> dict[str, Any]:
    rec: dict[str, Any] = {
        "fixtureSums": verify_fixture(),
        "drp": str(drp),
        "manifest": str(manifest_path),
    }
    rec["template"] = refuse_stale_template(manifest_path, manifest)  # exits 2 when stale
    installed, built = build_id_from_ofx(INSTALLED_OFX), build_id_from_ofx(BUILT_OFX)
    # The template binds the INSTALLED bundle (verify_template refuses a
    # build-id mismatch); a rebuilt ofx/ tree alone is not template staleness
    # (concurrent workers rebuild it), so record it, do not refuse on it.
    rec["buildId"] = {
        "installed": installed,
        "built": built,
        "installedEqualsBuilt": installed is not None and installed == built,
        "note": "the render-log binding (session renderLogBinding) proves the "
        "renders ran on the installed bundle the template binds",
    }
    if installed is None:
        _refuse(f"plugin not installed at {INSTALLED_OFX}")
    cal_sha, fixture_sha = sha256_of(CALIBRATION), sha256_of(FIXTURE)
    rec["expected"] = {
        "path": str(expected_path),
        "negpyPin": expected.get("negpyPin"),
        "generator": "tools/phase2/host_expected.py (pinned-venv NegPy "
        "NormalizationProcessor on the fixture; no math re-implemented)",
        "levels": expected.get("levels"),
        "patches": len(expected.get("patches", [])),
        "calibrationSha256": expected.get("calibrationSha256"),
        "fixtureSha256": expected.get("fixtureSha256"),
    }
    if expected.get("calibrationSha256") != manifest.get("calibration", {}).get("sha256"):
        _refuse(
            f"expected.json calibration sha256 {expected.get('calibrationSha256')} != "
            f"template manifest {manifest.get('calibration', {}).get('sha256')}; "
            "stale expected values or stale template"
        )
    if expected.get("calibrationSha256") != cal_sha:
        _refuse(
            f"expected.json calibration sha256 {expected.get('calibrationSha256')} != "
            f"committed calibration file {cal_sha}"
        )
    if expected.get("fixtureSha256") not in (
        manifest.get("fixture", {}).get("sha256"),
        fixture_sha,
    ) or expected.get("fixtureSha256") != fixture_sha:
        _refuse(
            f"expected.json fixture sha256 {expected.get('fixtureSha256')} does not "
            f"match the template manifest / committed fixture "
            f"({manifest.get('fixture', {}).get('sha256')} / {fixture_sha})"
        )
    budget = float(expected.get("budgetMeasuredLevels", 0.0))
    declared = float(expected.get("budgetLevels", 0.25))
    rec["errorBudget"] = {
        "measuredLevels": budget,
        "declaredLevels": declared,
        "worstPatch": expected.get("budgetWorstPatch"),
        "definition": "input decode precision x max |d normalized / dT| over the "
        "declared T range, measured by host_expected.py as max |expected_full - "
        "expected_stored| in 10-bit levels over the compared patch interiors",
        "pass": budget <= declared,
    }
    if not rec["errorBudget"]["pass"]:
        _refuse(
            f"input-quantization error budget {budget} levels > declared {declared}"
        )
    # Fresh NegPy regeneration check: the generator itself must accept its
    # committed expected.json right now (pin guard + byte-compare inside).
    scratch = tempfile.mkdtemp(prefix="negpy-user-cal-")
    cmd = [str(NEGPY_PY), str(REPO / "tools/phase2/host_expected.py"), str(NEGPY_SOURCE), "--check"]
    res = subprocess.run(  # noqa: S603
        cmd, cwd=REPO, env=dict(os.environ, NEGPY_USER_DIR=scratch),
        capture_output=True, text=True, timeout=900,
    )
    shutil.rmtree(scratch, ignore_errors=True)
    rec["expectedCheck"] = {
        "command": f"NEGPY_USER_DIR=<scratch> {' '.join(cmd)}",
        "rc": res.returncode,
        "stdout": res.stdout.strip(),
        "stderrTail": res.stderr.strip()[-1500:],
    }
    if res.returncode != 0:
        _refuse(f"host_expected.py --check failed rc {res.returncode}")
    if demos:
        rec["staleRefusal"] = stale_refusal_demos(out, drp, manifest_path, expected_path)
    return rec


def _check_only(drp: Path, manifest: Path, expected: Path) -> dict[str, Any]:
    cmd = [
        "uv", "run", str(Path(__file__).resolve()),
        "--drp", str(drp), "--manifest", str(manifest), "--expected", str(expected),
        "--check-only", "--no-demos",
    ]
    res = subprocess.run(cmd, cwd=REPO, capture_output=True, text=True, timeout=900)  # noqa: S603
    return {
        "command": "uv run tools/phase2/host_calibrated.py --drp <drp> "
        "--manifest <manifest> --expected <expected> --check-only",
        "rc": res.returncode,
        "stderr": res.stderr.strip()[-800:],
        "refused": res.returncode != 0,
    }


def stale_refusal_demos(
    out: Path, drp: Path, manifest_path: Path, expected_path: Path
) -> dict[str, Any]:
    """Deliberately mismatched shas must make the harness refuse (exit != 0)."""
    bad_fixture = copy.deepcopy(json.loads(manifest_path.read_text()))
    bad_fixture["fixture"]["sha256"] = "0" * 64
    p1 = out / "stale-demo-fixture-sha.manifest.json"
    p1.write_text(json.dumps(bad_fixture, indent=2) + "\n")
    bad_expected = copy.deepcopy(json.loads(expected_path.read_text()))
    bad_expected["calibrationSha256"] = "1" * 64
    p2 = out / "stale-demo-expected-calsha.json"
    p2.write_text(json.dumps(bad_expected, indent=2) + "\n")
    return {
        "fixtureShaMismatch": _check_only(drp, p1, expected_path),
        "expectedCalibrationShaMismatch": _check_only(drp, manifest_path, p2),
    }


# ------------------------------------------------------------------- plumbing
def rotate_plugin_log(out: Path, tag: str) -> None:
    if PLUGIN_LOG.exists():
        shutil.move(str(PLUGIN_LOG), str(out / f"plugin-log-{tag}-prior.json"))


def save_plugin_log(out: Path, tag: str) -> list[dict[str, Any]]:
    lines = ofx_log_lines()
    (out / f"plugin-log-{tag}.json").write_text(json.dumps(lines, indent=2) + "\n")
    return lines


def render_ok_lines(lines: list[dict[str, Any]]) -> list[dict[str, Any]]:
    return [ln for ln in lines if ln.get("action") == "render" and ln.get("status") == "ok"]


def _kill_crash_orphans() -> None:
    """Orphan `resolve -reportCrash` helpers left by our own launches only."""
    subprocess.run(  # noqa: S603
        ["pkill", "-KILL", "-f", "bin/resolve -reportCrash"], capture_output=True
    )


def launch_session(out: Path, tag: str):
    no_other_resolve()
    rotate_plugin_log(out, tag)
    os.environ.update(resolve_env())
    log_path = out / f"resolve-{tag}-launch.log.txt"
    proc = launch_resolve("gui", log_path)
    resolve, status = connect(240.0)
    return resolve, proc, status, log_path


def finish_session(resolve: Any, proc: Any, keep: bool) -> None:
    try:
        if resolve is not None:
            resolve.Quit()
            time.sleep(3)
    except Exception:
        pass
    if proc is not None and not keep:
        stop_resolve(proc)
    _kill_crash_orphans()


def import_template(resolve: Any, drp: Path, name: str) -> Any:
    pm = resolve.GetProjectManager()
    ok = bool(pm.ImportProject(str(drp), name))
    if not ok:  # leftover project from an aborted run: replace it wholesale
        pm.DeleteProject(name)
        ok = bool(pm.ImportProject(str(drp), name))
    return pm.LoadProject(name) if ok else None


def timeline_by_name(project: Any, name: str) -> Any:
    for idx in range(1, 33):
        tl = project.GetTimelineByIndex(idx)
        if tl is None:
            break
        if tl.GetName() == name:
            return tl
    return None


def first_video_item(timeline: Any) -> Any:
    items = timeline.GetItemListInTrack("video", 1)
    return items[0] if items else None


def read_settings(project: Any, keys: tuple[str, ...] | list[str]) -> dict[str, Any]:
    return {k: project.GetSetting(k) for k in keys}


def settings_mismatches(readback: dict[str, Any], requested: dict[str, Any]) -> dict[str, Any]:
    return {
        k: [readback.get(k), requested[k]]
        for k in requested
        if not _same(readback.get(k), requested[k])
    }


def set_resolution(project: Any, w: int, h: int) -> dict[str, Any]:
    """Project.SetSettings — the method the VAL-HOST-005 probe recorded as
    working on this host (Timeline.SetSetting returns False on 21.2.2)."""
    applied = bool(project.SetSettings({RES_KEYS[0]: str(w), RES_KEYS[1]: str(h)}))
    readback = {k: project.GetSetting(k) for k in RES_KEYS}
    return {
        "api": "project",
        "requested": [w, h],
        "set": applied,
        "readback": readback,
        "readbackMatch": all(
            _same(readback.get(k), str(v)) for k, v in zip(RES_KEYS, (w, h))
        ),
    }


# ------------------------------------------------------------ patch comparisons
def _levels(frame: Any) -> np.ndarray:
    """Frame data (code/65535) -> 10-bit export levels (code/64, exact)."""
    return np.round(frame.data.astype(np.float64) * 65535.0) / 64.0


def patch_compare(
    frame: Any, patches: list[dict[str, Any]], patch_size: int,
    sx: float, sy: float, label: str, inset_px: int | None = None,
) -> dict[str, Any]:
    """Patch-interior comparison against the NegPy expected values.

    Interior margin: EXPORT_INSET_NATIVE_PX on the native fixture grid, scaled
    with the export ("margin >= 8 px at that scale" in native-grid terms); a
    fixed exported-pixel margin can be forced with inset_px. In-range
    channels: max |observed - expected| <= 1.0 level; out-of-range channels
    must export as the exact clamps 0/1023.
    """
    inset = inset_px if inset_px is not None else max(1, round(EXPORT_INSET_NATIVE_PX * sx))
    data = frame.data.astype(np.float64)
    recs: list[dict[str, Any]] = []
    per_channel = [0.0, 0.0, 0.0]
    max_in, max_in_patch = 0.0, None
    clamp_bad: list[str] = []
    for p in patches:
        x0, y0 = round(p["x"] * sx), round(p["y"] * sy)
        pw, ph = max(1, round(patch_size * sx)), max(1, round(patch_size * sy))
        inner = data[y0 + inset : y0 + ph - inset, x0 + inset : x0 + pw - inset]
        levels = np.round(inner * 65535.0) / 64.0
        expected_levels = np.asarray([v * 1023.0 for v in p["expected"]])
        errs = np.abs(levels - expected_levels).reshape(-1, 3).max(axis=0)
        obs = levels.reshape(-1, 3).mean(axis=0)
        spread = float((levels.max(axis=(0, 1)) - levels.min(axis=(0, 1))).max())
        in_range = [0.0 <= v <= 1.0 for v in p["expected"]]
        clamp_ok: list[Any] = []
        for c, e in enumerate(p["expected"]):
            if in_range[c]:
                clamp_ok.append(None)
                per_channel[c] = max(per_channel[c], float(errs[c]))
                if float(errs[c]) > max_in:
                    max_in, max_in_patch = float(errs[c]), p["name"]
            elif e < 0.0:
                clamp_ok.append(bool(float(obs[c]) == 0.0))
                if not clamp_ok[-1]:
                    clamp_bad.append(
                        f"{p['name']} ch{c} expected<0 observed {float(obs[c]):.3f} levels"
                    )
            else:
                clamp_ok.append(bool(float(obs[c]) == 1023.0))
                if not clamp_ok[-1]:
                    clamp_bad.append(
                        f"{p['name']} ch{c} expected>1 observed {float(obs[c]):.3f} levels"
                    )
        recs.append(
            {
                "name": p["name"],
                "x": p["x"],
                "y": p["y"],
                "interiorPx": [int(inner.shape[1]), int(inner.shape[0])],
                "expectedLevels": [round(float(v), 4) for v in expected_levels],
                "observedLevels": [round(float(v), 4) for v in obs],
                "maxErrLevels": [round(float(v), 4) for v in errs],
                "spreadLevels": round(spread, 4),
                "inRange": in_range,
                "clampOk": clamp_ok,
            }
        )
    return {
        "label": label,
        "exportDims": [frame.width, frame.height],
        "scaleFactors": [sx, sy],
        "insetNativePx": EXPORT_INSET_NATIVE_PX,
        "insetExportedPx": inset,
        "expectedSource": "full-precision NegPy expected values (expected.json 'expected')",
        "toleranceLevels": PATCH_TOL_LEVELS,
        "patchCount": len(recs),
        "patches": recs,
        "maxErrLevelsPerChannel": [round(v, 4) for v in per_channel],
        "maxInPatch": max_in_patch,
        "clampViolations": clamp_bad,
        "pass": bool(max_in <= PATCH_TOL_LEVELS and not clamp_bad),
    }


def patch_means(
    frame: Any, patches: list[dict[str, Any]], patch_size: int, sx: float, sy: float
) -> dict[str, list[float]]:
    inset = max(1, round(EXPORT_INSET_NATIVE_PX * sx))
    data = frame.data.astype(np.float64)
    means: dict[str, list[float]] = {}
    for p in patches:
        x0, y0 = round(p["x"] * sx), round(p["y"] * sy)
        pw, ph = max(1, round(patch_size * sx)), max(1, round(patch_size * sy))
        inner = data[y0 + inset : y0 + ph - inset, x0 + inset : x0 + pw - inset]
        levels = np.round(inner * 65535.0) / 64.0
        obs = levels.reshape(-1, 3).mean(axis=0)
        means[p["name"]] = [round(float(v), 4) for v in obs]
    return means


# ------------------------------------------------------------------- sessions
def _export_frame(item: Any, out: Path, name: str) -> dict[str, Any]:
    """ExportFrame does not create parent dirs; the frames dir must exist."""
    path = out / "frames" / name
    path.parent.mkdir(parents=True, exist_ok=True)
    return _export(item, path)


def attributed_export(item: Any, out: Path, name: str) -> tuple[dict[str, Any], list[dict[str, Any]]]:
    """Export a frame and attribute the render lines it produced: the plugin
    log is append-only, so the lines added between the call and its return
    belong to this export (GUI viewer renders in the same window are included
    and stay distinguishable by their ts)."""
    before = len(ofx_log_lines())
    rec = _export_frame(item, out, name)
    lines = ofx_log_lines()
    renders = [
        ln for ln in lines[before:] if ln.get("action") == "render" and ln.get("status") == "ok"
    ]
    return rec, renders


def _open_template(
    resolve: Any, stamp: str, drp: Path, suffix: str, manifest: dict[str, Any], steps: dict[str, Any],
) -> tuple[Any, Any, Any]:
    """Import + load the template, read settings back, return (project,
    timeline, item); progress and errors land in `steps` as they happen."""
    name = f"actinic-p2-cal-{stamp}-{suffix}"
    steps["import"] = {"project": name}
    try:
        project = import_template(resolve, drp, name)
    except Exception as exc:
        steps["import"].update({"ok": False, "error": repr(exc), "traceback": traceback.format_exc()})
        return None, None, None
    steps["import"]["ok"] = project is not None
    if project is None:
        return None, None, None
    try:
        readback = read_settings(project, sorted(manifest["settings"]))
        mism = settings_mismatches(readback, manifest["settings"])
    except Exception as exc:
        steps["settings"] = {"error": repr(exc), "traceback": traceback.format_exc()}
        return project, None, None
    steps["settings"] = {
        "requested": manifest["settings"],
        "readback": readback,
        "mismatches": mism,
        "match": not mism,
    }
    if mism:
        return project, None, None
    try:
        resolve.OpenPage("edit")
        time.sleep(2)
        timeline = timeline_by_name(project, "main")
        item = first_video_item(timeline) if timeline else None
    except Exception as exc:
        steps["templateTimeline"] = {"error": repr(exc), "traceback": traceback.format_exc()}
        return project, None, None
    steps["templateTimeline"] = {
        "name": timeline.GetName() if timeline else None,
        "items": len(timeline.GetItemListInTrack("video", 1) or []) if timeline else 0,
    }
    if timeline is not None:
        try:
            project.SetCurrentTimeline(timeline)
        except Exception:
            pass
    return project, timeline, item


def session_main(
    resolve: Any, out: Path, stamp: str, drp: Path,
    manifest: dict[str, Any], expected: dict[str, Any], repeats: int, steps: dict[str, Any],
) -> bool:
    project, timeline, item = _open_template(resolve, stamp, drp, "main", manifest, steps)
    if project is None or timeline is None or item is None or not steps["settings"]["match"]:
        return False
    patches_doc = json.loads(PATCHES_DOC.read_text())
    patch_size = int(patches_doc["patchSize"])

    # No-plugin still: same clip, fresh timeline, no effect.
    clip = item.GetMediaPoolItem()
    steps["mediaPoolItem"] = {"found": clip is not None}
    if clip is None:
        resolve.OpenPage("media")
        time.sleep(2)
        pool = project.GetMediaPool()
        pool.SetCurrentFolder(pool.GetRootFolder())
        imported = None
        storage = resolve.GetMediaStorage()
        for _ in range(6):
            imported = storage.AddItemListToMediaPool([{"media": str(FIXTURE)}])
            if imported:
                break
            time.sleep(2)
        if not imported:
            steps["error"] = "media pool item unavailable and fixture re-import failed"
            return False
        clip = imported[0]
    pool = project.GetMediaPool()
    nptl = pool.CreateEmptyTimeline("noplugin")
    nitems = pool.AppendToTimeline([{"mediaPoolItem": clip, "mediaType": 1}])
    steps["noPluginTimeline"] = {"create": bool(nptl), "appended": len(nitems) if nitems else 0}
    if not nptl or not nitems:
        return False
    try:
        project.SetCurrentTimeline(nptl)
    except Exception:
        pass
    no_plugin, no_plugin_renders = attributed_export(nitems[0], out, "noplugin-native.tif")
    steps["noPluginExport"] = no_plugin
    steps["noPluginRenders"] = no_plugin_renders
    steps["identityCheck"] = frame_check.compare_frames(
        read_frame(FIXTURE), read_frame(Path(no_plugin["frame"]["path"])), None, IDENTITY_TOL_LEVELS
    )

    # Calibrated native repeats (VAL-HOST-003a), each with its render lines
    # attributed by log-offset counting (GUI viewer renders interleave).
    project.SetCurrentTimeline(timeline)
    (out / "frames").mkdir(parents=True, exist_ok=True)
    native = []
    native_renders: list[dict[str, Any]] = []
    for i in range(repeats):
        rec, renders = attributed_export(item, out, f"native-{i}.tif")
        native.append(rec)
        native_renders.extend(renders)
    shas = [e["frame"].get("sha256") for e in native] if native else []
    steps["nativeRepeats"] = {
        "count": len(native),
        "exports": native,
        "sha256": shas,
        "byteIdentical": len(native) >= 3 and len({s for s in shas if s}) == 1 and shas[0] is not None,
    }
    if not shas or shas[0] is None:
        return False


    # Render scale != 1 attempts at native resolution, before the resolution
    # sweep: superScale and the timeline proxy settings (VAL-HOST-003 scale
    # requirement).
    steps["scaleVariants"] = {}
    ss_before = project.GetSetting("superScale")
    ss_set = bool(project.SetSettings({"superScale": 2}))
    ss_rb = project.GetSetting("superScale")
    if ss_set and str(ss_rb) == "2":
        exp_rec, ss_renders = attributed_export(item, out, "res-superscale2.tif")
        steps["scaleVariants"]["superScale2"] = {
            "set": ss_set,
            "readback": ss_rb,
            "export": exp_rec,
            "exportDims": exp_rec["frame"].get("dims"),
            "renders": ss_renders,
        }
    project.SetSettings({"superScale": ss_before})
    proxy = {}
    for key, val in (("perfProxyMediaMode", "1"), ("perfProxyResolutionRatio", "1/2")):
        before = project.GetSetting(key)
        set_ok = bool(project.SetSettings({key: val}))
        proxy[key] = {"before": before, "set": set_ok, "readback": project.GetSetting(key)}
        if set_ok:
            project.SetSettings({key: before})
    steps["scaleVariants"]["proxySettings"] = proxy

    # 2x / 0.5x via the probe-recorded Project.SetSettings method (after the
    # scale variants, so those ran at native resolution).
    resolutions: dict[str, Any] = {}
    for label, w, h in SCALES[1:]:
        rec = set_resolution(project, w, h)
        rec["export"], rec["renders"] = attributed_export(item, out, f"res-{label}.tif")
        dims = rec["export"]["frame"].get("dims")
        rec["exportDims"] = dims
        rec["dimsMatch"] = dims == [w, h]
        resolutions[label] = rec
    steps["resolutions"] = resolutions

    # Patch interiors vs NegPy expected. The margin is 8 px on the NATIVE
    # fixture grid (compareInset semantics of VAL-HOST-005), i.e. scaled with
    # the export: 8 native px = 16 exported px at 2x. A fixed 8-exported-px
    # margin sits inside the 2x scaler's ringing (measured 215 levels worst on
    # low-chroma-3 vs 0.5 at the native-grid margin) and is recorded too.
    native_frame = read_frame(Path(native[0]["frame"]["path"]))
    sx, sy = native_frame.width / NATIVE_W, native_frame.height / NATIVE_H
    steps["patchCompareNative"] = patch_compare(
        native_frame, expected["patches"], patch_size, sx, sy, "native"
    )
    for label in ("2x", "0.5x"):
        frame = read_frame(Path(resolutions[label]["export"]["frame"]["path"]))
        sx, sy = frame.width / NATIVE_W, frame.height / NATIVE_H
        steps[f"patchCompare{label}"] = patch_compare(
            frame, expected["patches"], patch_size, sx, sy, label
        )
        if label == "2x":
            steps["patchCompare2xMinExportedInset"] = patch_compare(
                frame, expected["patches"], patch_size, sx, sy, "2x-8-exported-px", inset_px=8
            )

    lines = save_plugin_log(out, "s1")
    renders = render_ok_lines(lines)
    steps["renderLog"] = {
        "renderCount": len(renders),
        "builds": sorted({str(ln.get("build")) for ln in renders}),
        "paramSchemas": sorted({str(ln.get("paramSchema")) for ln in renders}),
        "provSha256": sorted({str(ln.get("provSha256")) for ln in renders}),
        "calibrated": sorted({str(ln.get("calibrated")) for ln in renders}),
        "scales": sorted({str(ln.get("scale")) for ln in renders}),
        "windows": sorted({str(ln.get("window")) for ln in renders}),
    }
    binding = {
        "buildMatches": steps["renderLog"]["builds"] == [manifest["buildId"]],
        "paramSchemaMatches": steps["renderLog"]["paramSchemas"] == [str(manifest["paramSchemaVersion"])],
        "provShaMatches": steps["renderLog"]["provSha256"] == [manifest["calibration"]["sha256"]],
        "calibratedTrue": steps["renderLog"]["calibrated"] == ["True"],
    }
    steps["renderLogBinding"] = {**binding, "pass": all(binding.values())}

    # Render scale/window summary (VAL-HOST-003): renders attributed to their
    # exports by log-offset counting (see attributed_export); every render
    # line stays in plugin-log-s1.json.
    attributed = [
        {"label": "noplugin-native", "renders": no_plugin_renders},
        {"label": "native-repeats", "renders": native_renders},
    ]
    for label in ("2x", "0.5x"):
        attributed.append(
            {"label": label, "renders": resolutions[label].get("renders", []), "exportDims": resolutions[label].get("exportDims")}
        )
    for variant, rec in (steps.get("scaleVariants") or {}).items():
        if isinstance(rec, dict) and "renders" in rec:
            attributed.append({"label": f"scaleVariant-{variant}", "renders": rec["renders"]})

    def covers(win: Any, sc: Any, dims: Any) -> bool | None:
        if not (dims and isinstance(win, list) and len(win) == 4 and isinstance(sc, list) and len(sc) == 2):
            return None
        return (
            win[0] == 0
            and win[1] == 0
            and round((win[2] - win[0]) * float(sc[0])) == int(dims[0])
            and round((win[3] - win[1]) * float(sc[1])) == int(dims[1])
        )

    all_attributed = [r for a in attributed for r in a["renders"]]
    scales = [ln.get("scale") for ln in all_attributed]
    scale_not_one = any(
        isinstance(s, list) and len(s) == 2
        and (abs(float(s[0]) - 1.0) > 1e-9 or abs(float(s[1]) - 1.0) > 1e-9)
        for s in scales
    )
    steps["renderScaleWindow"] = {
        "attributedRenders": attributed,
        "scales": scales,
        "windows": sorted({str(ln.get("window")) for ln in all_attributed}),
        "scaleNotOneObserved": scale_not_one,
        "attribution": "renders attributed to exports by plugin-log offset counting; "
        "unattributed viewer renders stay in plugin-log-s1.json",
        "subWindowObserved": any(
            covers(ln.get("window"), ln.get("scale"), a.get("exportDims")) is False
            for a in attributed
            if "exportDims" in a
            for ln in a["renders"]
        ),
        "tilingCharacterization": "recorded from the plugin render log; tile invariance is proven offline (VAL-PORT-007)",
        "scaleVariantsNote": "superScale=2 and the timeline proxy settings were also exercised "
        "(scaleVariants); render scale stayed [1.0, 1.0] in every observed render",
    }
    return True


def session_persist(
    out: Path, stamp: str, drp: Path, manifest: dict[str, Any], native_sha: str, keep: bool,
    steps: dict[str, Any],
) -> None:
    original_sha = sha256_of(CALIBRATION)
    moved = out / "host-calibration-moved-away.json"
    steps["calibrationMove"] = {
        "from": str(CALIBRATION),
        "to": str(moved),
        "shaBefore": original_sha,
    }
    shutil.move(str(CALIBRATION), str(moved))
    steps["calibrationMove"]["moved"] = moved.exists() and not CALIBRATION.exists()
    resolve = proc = None
    try:
        resolve, proc, status, log_path = launch_session(out, "s2")
        steps["launch"] = {
            "pid": proc.pid if proc else None,
            "connect": status,
            "log": str(log_path),
        }
        if resolve is None:
            steps["error"] = f"Resolve did not connect: {status}"
            return
        project, timeline, item = _open_template(resolve, stamp, drp, "persist", manifest, steps)
        if timeline is None or item is None:
            steps["error"] = "imported template has no main timeline/item"
            return
        exp = _export_frame(item, out, "persist-native.tif")
        steps["export"] = exp
        sha = exp["frame"].get("sha256")
        steps["exportSha256"] = sha
        steps["matchesValHost002Native"] = sha == native_sha
        lines = save_plugin_log(out, "s2")
        renders = render_ok_lines(lines)
        steps["renderLog"] = {
            "renderCount": len(renders),
            "builds": sorted({str(ln.get("build")) for ln in renders}),
            "calibrated": sorted({str(ln.get("calibrated")) for ln in renders}),
            "provSha256": sorted({str(ln.get("provSha256")) for ln in renders}),
        }
    finally:
        finish_session(resolve, proc, keep)
        if moved.exists():  # restore even when the session failed
            shutil.move(str(moved), str(CALIBRATION))
            steps["calibrationMove"]["restored"] = True
            steps["calibrationMove"]["restoredSha256"] = sha256_of(CALIBRATION)
            steps["calibrationMove"]["restoreMatchesOriginal"] = (
                sha256_of(CALIBRATION) == original_sha
            )


def session_managed(
    out: Path, stamp: str, drp: Path, manifest: dict[str, Any],
    expected: dict[str, Any], keep: bool, steps: dict[str, Any],
) -> str:
    """Returns status pass | blocked | fail; progress lands in `steps`."""
    resolve = proc = None
    try:
        resolve, proc, status, log_path = launch_session(out, "s3")
        steps["launch"] = {
            "pid": proc.pid if proc else None,
            "connect": status,
            "log": str(log_path),
        }
        if resolve is None:
            steps["error"] = f"Resolve did not connect: {status}"
            return "fail"
        project, timeline, item = _open_template(resolve, stamp, drp, "managed", manifest, steps)
        if timeline is None or item is None or not steps["settings"]["match"]:
            steps["error"] = "template import/settings failed"
            return "fail"
        patches_doc = json.loads(PATCHES_DOC.read_text())
        patch_size = int(patches_doc["patchSize"])

        # Unmanaged baseline inside the same session (fresh import = the copy).
        baseline = _export_frame(item, out, "managed-session-unmanaged.tif")
        steps["unmanagedBaseline"] = baseline
        baseline_frame = read_frame(Path(baseline["frame"]["path"]))
        sx, sy = baseline_frame.width / NATIVE_W, baseline_frame.height / NATIVE_H
        baseline_means = patch_means(baseline_frame, expected["patches"], patch_size, sx, sy)

        keys = sorted(set(manifest["settings"]) | {"colorScienceMode"})
        steps["settingsBefore"] = read_settings(project, keys)
        attempts = []
        applied_mode = None
        for cand in MANAGED_CANDIDATES:
            set_ok = bool(project.SetSettings({"colorScienceMode": cand}))
            got = project.GetSetting("colorScienceMode")
            attempts.append({"candidate": cand, "set": set_ok, "readback": got})
            if set_ok and str(got) == cand:
                applied_mode = cand
                break
        steps["colorScienceSwitch"] = {"attempts": attempts, "appliedMode": applied_mode}
        if applied_mode is None:
            steps["blockedReason"] = (
                "colorScienceMode could not be switched by script; readbacks: "
                + json.dumps([a["readback"] for a in attempts])
            )
            return "blocked"
        steps["settingsAfter"] = read_settings(project, sorted(set(keys) | set(MANAGED_EXTRA_KEYS)))

        managed = _export_frame(item, out, "managed-calibrated.tif")
        steps["managedExport"] = managed
        managed_frame = read_frame(Path(managed["frame"]["path"]))
        sx, sy = managed_frame.width / NATIVE_W, managed_frame.height / NATIVE_H
        managed_means = patch_means(managed_frame, expected["patches"], patch_size, sx, sy)
        diffs = [
            abs(managed_means[p["name"]][c] - baseline_means[p["name"]][c])
            for p in expected["patches"]
            for c in range(3)
        ]
        steps["managedVsUnmanaged"] = {
            "unmanagedMeans": baseline_means,
            "managedMeans": managed_means,
            "maxAbsDiffLevels": round(max(diffs), 4),
            "differingPatches": sum(
                1 for p in expected["patches"]
                if managed_means[p["name"]] != baseline_means[p["name"]]
            ),
        }

        clip = item.GetMediaPoolItem()
        if clip is None:
            steps["error"] = "media pool item unavailable for the no-plugin managed timeline"
            return "fail"
        pool = project.GetMediaPool()
        nptl = pool.CreateEmptyTimeline("noplugin-managed")
        nitems = pool.AppendToTimeline([{"mediaPoolItem": clip, "mediaType": 1}])
        steps["noPluginManagedTimeline"] = {"create": bool(nptl), "appended": len(nitems) if nitems else 0}
        if not nptl or not nitems:
            return "fail"
        managed_noplugin = _export_frame(nitems[0], out, "managed-noplugin.tif")
        steps["managedNoPluginExport"] = managed_noplugin
        noplugin_vs_fixture = frame_check.compare_frames(
            read_frame(FIXTURE), read_frame(Path(managed_noplugin["frame"]["path"])), None, IDENTITY_TOL_LEVELS
        )
        steps["managedNoPluginVsFixture"] = noplugin_vs_fixture

        lines = save_plugin_log(out, "s3")
        renders = render_ok_lines(lines)
        steps["renderLog"] = {
            "renderCount": len(renders),
            "builds": sorted({str(ln.get("build")) for ln in renders}),
            "calibrated": sorted({str(ln.get("calibrated")) for ln in renders}),
            "provSha256": sorted({str(ln.get("provSha256")) for ln in renders}),
            "scales": sorted({str(ln.get("scale")) for ln in renders}),
        }
        steps["finding"] = (
            f"Color science switched to {applied_mode} by script (Project.SetSettings) with "
            f"readback on a fresh import of the template (copy '{steps['import']['project']}'); "
            f"isAutoColorManage={steps['settingsAfter'].get('isAutoColorManage')!r}, "
            f"videoDataLevels={steps['settingsAfter'].get('videoDataLevels')!r}. Calibrated patch "
            f"levels differ from the unmanaged run in the same session by up to "
            f"{max(diffs):.3f} levels (max per channel over {len(expected['patches'])} patches, "
            f"{steps['managedVsUnmanaged']['differingPatches']} of {len(expected['patches'])} "
            f"patches differ); the no-plugin managed export differs from the fixture by up to "
            f"{noplugin_vs_fixture.get('maxAbsErrorLevels')} levels (identity tolerance "
            f"{IDENTITY_TOL_LEVELS}). Managed color science reinterprets input/output color, so "
            "normalized-density transport is only supported in the unmanaged fixed project "
            "(docs/phase2/density-interface.md owns the supported-mode statement)."
        )
        return "pass"
    finally:
        finish_session(resolve, proc, keep)


# ------------------------------------------------------------------ assembling
def assemble(
    result: dict[str, Any], pre: dict[str, Any], s1: dict[str, Any],
    s2: dict[str, Any], s3: tuple[str, dict[str, Any]],
    native_sha: str | None,
) -> None:
    v2 = {
        "template": pre.get("template"),
        "expected": pre.get("expected"),
        "errorBudget": pre.get("errorBudget"),
        "expectedCheck": pre.get("expectedCheck"),
        "staleRefusal": pre.get("staleRefusal"),
        "settings": s1.get("settings"),
        "identityCheck": s1.get("identityCheck"),
        "patchesNative": s1.get("patchCompareNative"),
        "renderLog": s1.get("renderLog"),
        "renderLogBinding": s1.get("renderLogBinding"),
    }
    v2_pass = bool(
        (v2["settings"] or {}).get("match")
        and (v2["identityCheck"] or {}).get("pass")
        and (v2["patchesNative"] or {}).get("pass")
        and (v2["renderLogBinding"] or {}).get("pass")
        and (v2["errorBudget"] or {}).get("pass")
        and all(d.get("refused") for d in (v2["staleRefusal"] or {}).values())
    )
    result["valHost002"] = {**v2, "status": "pass" if v2_pass else "fail"}

    resolutions = s1.get("resolutions") or {}
    v3 = {
        "repeats": s1.get("nativeRepeats"),
        "resolutions": resolutions,
        "patchCompareNative": s1.get("patchCompareNative"),
        "patchCompare2x": s1.get("patchCompare2x"),
        "patchCompare2xMinExportedInset": s1.get("patchCompare2xMinExportedInset"),
        "patchCompare05x": s1.get("patchCompare0.5x"),
        "scaleVariants": s1.get("scaleVariants"),
        "renderScaleWindow": s1.get("renderScaleWindow"),
    }
    dims_ok = bool(resolutions) and all(
        r.get("readbackMatch") and r.get("dimsMatch") for r in resolutions.values()
    )
    rsw = v3.get("renderScaleWindow") or {}
    checks = bool(
        (v3["repeats"] or {}).get("byteIdentical")
        and dims_ok
        and (v3["patchCompare2x"] or {}).get("pass")
        and (v3["patchCompare05x"] or {}).get("pass")
    )
    if checks and not rsw.get("scaleNotOneObserved"):
        # Contract: "no non-unit render scale observed" -> blocked and surfaced.
        v3["blockedReason"] = (
            "render scale stayed [1.0, 1.0] in every observed render: timeline "
            "resolutions native/2x/0.5x change the render window (full frame at "
            "each resolution) but never the render scale; superScale=2 and the "
            "timeline proxy settings were exercised with no effect. No scripted "
            "method produces a non-unit render scale on this host/build."
        )
        result["valHost003"] = {**v3, "status": "blocked"}
    else:
        result["valHost003"] = {
            **v3,
            "status": "pass" if (checks and rsw.get("scaleNotOneObserved")) else "fail",
        }

    v4 = dict(s2)
    v4_pass = bool(
        native_sha
        and v4.get("matchesValHost002Native")
        and (v4.get("calibrationMove") or {}).get("restoreMatchesOriginal")
        and (v4.get("renderLog") or {}).get("calibrated") == ["True"]
        and (v4.get("renderLog") or {}).get("provSha256")
        == [pre.get("template", {}).get("calibrationSha256")]
    )
    result["valHost004"] = {**v4, "status": "pass" if v4_pass else "fail"}

    s3_status, s3_steps = s3
    result["valHost006"] = {**s3_steps, "status": s3_status}


# ------------------------------------------------------------------------ run
def run(
    out: Path, drp: Path, manifest_path: Path, expected_path: Path,
    repeats: int, check_only: bool, keep: bool, no_demos: bool = False,
) -> int:
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    out.mkdir(parents=True, exist_ok=True)
    result: dict[str, Any] = {
        "assignment": "VAL-HOST-002/003/004/006 (calibrated host runs on the user-made .drp template)",
        "pluginId": PLUGIN_ID,
        "startedUtc": stamp,
        "drp": str(drp),
        "manifest": str(manifest_path),
        "expected": str(expected_path),
        "launchMode": "gui (AGENTS.md: -nogui does not connect on this host)",
    }
    try:
        manifest = json.loads(manifest_path.read_text())
        expected = json.loads(expected_path.read_text())
        pre = preflight(out, drp, manifest, manifest_path, expected, expected_path,
                        demos=not no_demos)
        result["preflight"] = pre
        log_line(out, "preflight: ok")
        if check_only:
            result["verdict"] = "PASS: preflight (template + expected values + stale refusals verified)"
            result["exitCode"] = 0
            write_result(out, result)
            return 0

        patches_doc = json.loads(PATCHES_DOC.read_text())
        result["sessions"] = {}
        native_sha: str | None = None

        # Session 1: VAL-HOST-002 + 003.
        resolve, proc, status, log_path = launch_session(out, "s1")
        result["sessions"]["s1"] = {"pid": proc.pid if proc else None, "connect": status, "log": str(log_path)}
        log_line(out, f"[s1] connect: {status}")
        s1: dict[str, Any] = {}
        s1_connected = False
        try:
            if resolve is not None:
                s1_connected = True
                session_main(resolve, out, stamp, drp, manifest, expected, repeats, s1)
            else:
                s1["error"] = f"Resolve did not connect: {status}"
        except Exception as exc:  # keep partial evidence
            s1["error"] = repr(exc)
            s1["traceback"] = traceback.format_exc()
        finally:
            finish_session(resolve, proc, keep)
        result["stepsS1"] = s1
        sha_list = (s1.get("nativeRepeats") or {}).get("sha256") or []
        native_sha = sha_list[0] if sha_list else None

        # Session 2: VAL-HOST-004 (needs the native sha to compare against).
        s2: dict[str, Any] = {}
        if s1_connected and native_sha:
            log_line(out, "[s2] persistence run (calibration JSON moved away)")
            try:
                session_persist(out, stamp, drp, manifest, native_sha, keep, s2)
            except Exception as exc:
                s2["error"] = repr(exc)
                s2["traceback"] = traceback.format_exc()
        else:
            s2["skipped"] = "session 1 did not produce a native export sha"
        result["stepsS2"] = s2

        # Session 3: VAL-HOST-006 (independent of the other sessions).
        s3: tuple[str, dict[str, Any]] = ("fail", {"skipped": "session 1 did not connect"})
        if s1_connected:
            log_line(out, "[s3] managed-mode characterization (fresh template copy)")
            s3_steps: dict[str, Any] = {}
            try:
                s3_status = session_managed(out, stamp, drp, manifest, expected, keep, s3_steps)
                s3 = (s3_status, s3_steps)
            except Exception as exc:
                s3 = ("fail", {**s3_steps, "error": repr(exc), "traceback": traceback.format_exc()})
        result["stepsS3"] = s3[1]

        assemble(result, pre, s1, s2, s3, native_sha)
        statuses = {
            tid: result.get(f"valHost{tid[-3:]}", {}).get("status")
            for tid in ("VAL-HOST-002", "VAL-HOST-003", "VAL-HOST-004", "VAL-HOST-006")
        }
        result["verdicts"] = statuses
        failed = [t for t, s in statuses.items() if s == "fail"]
        blocked = [t for t, s in statuses.items() if s == "blocked"]
        if failed:
            result["verdict"] = f"FAIL: {', '.join(failed)} failed"
            rc = 1
        elif blocked:
            result["verdict"] = f"BLOCKED: {', '.join(blocked)} blocked (others pass)"
            rc = 3
        else:
            result["verdict"] = "PASS: all calibrated host targets verified"
            rc = 0
    except SystemExit as exc:
        result["verdict"] = f"REFUSED: {exc}"
        result["exitCode"] = 2
        write_result(out, result)
        log_line(out, f"verdict: {result['verdict']}")
        return 2
    except Exception as exc:  # keep evidence of how far we got
        result["error"] = repr(exc)
        result["traceback"] = traceback.format_exc()
        result["verdict"] = f"FAIL: harness error: {exc!r}"
        rc = 1
    result["exitCode"] = rc
    write_result(out, result)
    log_line(out, f"verdict: {result.get('verdict')}")
    log_line(out, f"exit: {rc}")
    return rc


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", type=Path, default=None,
                    help="evidence directory (default: docs/phase2/evidence/host-calibrated-<UTC stamp>)")
    ap.add_argument("--drp", type=Path, default=DEFAULT_DRP, help="template .drp")
    ap.add_argument("--manifest", type=Path, default=None,
                    help="template manifest (default: <drp stem>.manifest.json)")
    ap.add_argument("--expected", type=Path, default=HOST_DIR / "expected.json",
                    help="NegPy expected values (default: fixtures/phase2/host/expected.json)")
    ap.add_argument("--repeats", type=int, default=3, help="native repeat exports (contract: >= 3)")
    ap.add_argument("--check-only", action="store_true",
                    help="preflight only (template/expected checks + stale-refusal demos), no Resolve")
    ap.add_argument("--no-demos", action="store_true",
                    help="skip the stale-refusal demos (used by the demos' own subprocesses)")
    ap.add_argument("--keep-resolve", action="store_true", help="leave Resolve running (debugging)")
    args = ap.parse_args()
    # Resolve's ExportFrame resolves filePath against its own cwd: absolute only.
    for name in ("out", "drp", "manifest", "expected"):
        value = getattr(args, name)
        if value is not None:
            setattr(args, name, value.resolve())
    manifest = args.manifest or args.drp.with_name(args.drp.stem + ".manifest.json")
    out = args.out or (
        REPO / "docs" / "phase2" / "evidence"
        / f"host-calibrated-{time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())}"
    )
    return run(out, args.drp, manifest, args.expected, args.repeats, args.check_only,
               args.keep_resolve, no_demos=args.no_demos)


if __name__ == "__main__":
    sys.exit(main())
