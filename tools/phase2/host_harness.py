#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy>=2", "tifffile>=2024"]
# ///
"""Headless Resolve host harness for Actinic Develop (VAL-HOST-001).

Launches Resolve Studio 21.2.2 (-nogui first, GUI on DISPLAY=:0 as fallback),
verifies the installed bundle's build id equals the built artifact, creates an
unmanaged-YRGB/Full project with fixed settings, imports the Phase 2 host
patch fixture, exports stills without the plugin, finds `org.actinic.Develop`
in GetEffectsList, attaches it at default params (Uncalibrated), exports
stills again, and proves the plugin export is identical (0 levels difference)
to the no-plugin export. Plugin-log render lines must carry the installed
build id. Resolve is always quit.

Usage:
  uv run tools/phase2/host_harness.py [--out DIR] [--stills N]
                                      [--skip-headless] [--keep-resolve]

Writes (default docs/phase2/evidence/host-harness-<UTC stamp>/):
  result.json, stdout.txt, frames/, plugin-log.json,
  resolve-<mode>-launch.log.txt, ofx-cache-excerpt.txt, resolve-log-excerpt.txt
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "phase1"))

import frame_check  # noqa: E402  (Phase 1 numeric oracle, reused unmodified)
from frameio import read_frame  # noqa: E402
from resolve_smoke import (  # noqa: E402
    OFX_CACHE,
    PLUGIN_LOG,
    ROLLING_LOG,
    connect,
    export_frame,
    launch_resolve,
    ofx_log_lines,
    resolve_env,
    sha256_of,
    stop_resolve,
    write_result,
)

PLUGIN_ID = "org.actinic.Develop"
PLUGIN_LABEL = "Actinic Develop"
INSTALLED_OFX = Path(
    "/usr/OFX/Plugins/ActinicDevelop.ofx.bundle/Contents/Linux-x86-64/ActinicDevelop.ofx"
)
BUILT_OFX = REPO / "ofx/build/ActinicDevelop.ofx.bundle/Contents/Linux-x86-64/ActinicDevelop.ofx"
BUILD_PREFIX = "actinic-p2-"

HOST_DIR = REPO / "fixtures" / "phase2" / "host"
PASS_TOL_LEVELS = 0.5  # fixture-vs-no-plugin-export identity (decode rounding)
PASSTHROUGH_TOL_LEVELS = 0.0  # contract: identical at defaults
SETTINGS = {
    "timelineResolutionWidth": "640",
    "timelineResolutionHeight": "512",
    "timelineFrameRate": "24",
    "colorScienceMode": "davinciYRGB",  # unmanaged YRGB
    "videoDataLevels": "Full",
    "timelineOutputResMatchTimelineRes": "1",
    "superScale": "1",
}
SETTING_KEYS = sorted(SETTINGS)
CLIP_PROPS = ("Format", "Resolution", "Data Level", "Bit Depth", "FPS", "Duration")


def log_line(out: Path, msg: str) -> None:
    print(msg, flush=True)
    with (out / "stdout.txt").open("a") as fh:
        fh.write(msg + "\n")


def verify_fixture() -> dict[str, str]:
    """Check the committed host fixture against fixtures/phase2/host/SHA256SUMS."""
    sums: dict[str, str] = {}
    for line in (HOST_DIR / "SHA256SUMS").read_text().splitlines():
        digest, name = line.split()
        sums[name] = digest
    for name in ("host-fixture-640x512-16bit.tif", "patches.json"):
        path = HOST_DIR / name
        if not path.exists():
            raise SystemExit(f"missing host fixture {path}")
        got = hashlib.sha256(path.read_bytes()).hexdigest()
        if got != sums.get(name):
            raise SystemExit(f"host fixture hash mismatch for {name}: {got}")
    return sums


def no_other_resolve() -> None:
    """Abort when a Resolve instance we did not start is already running."""
    out = subprocess.run(  # noqa: S603
        ["pgrep", "-af", "/opt/resolve/bin/resolve"], capture_output=True, text=True
    )
    lines = [
        ln
        for ln in out.stdout.splitlines()
        if ln.strip() and "pgrep" not in ln and "reportCrash" not in ln
    ]
    if lines:
        raise SystemExit(
            "a Resolve instance is already running; aborting to avoid touching "
            "the user's session:\n" + "\n".join(lines)
        )


def build_id_from_ofx(path: Path) -> str | None:
    """Extract the actinic-p2-<git8>+<srcsha8> build id from a .ofx binary."""
    try:
        blob = path.read_bytes()
    except OSError:
        return None
    marker = BUILD_PREFIX.encode()
    idx = blob.find(marker)
    while idx != -1:
        end = idx
        while end < len(blob) and blob[end : end + 1] in b"0123456789abcdefactinic-p2-+":
            end += 1
        cand = blob[idx:end].decode("ascii", "ignore")
        if len(cand) > len(BUILD_PREFIX):
            return cand
        idx = blob.find(marker, idx + 1)
    return None


def rotate_plugin_log(stamp: str) -> None:
    if PLUGIN_LOG.exists():
        shutil.move(str(PLUGIN_LOG), str(PLUGIN_LOG) + f".{stamp}")


def _record_frame(path: Path) -> dict[str, Any]:
    if not path.exists():
        return {"path": str(path), "error": "file not created"}
    info: dict[str, Any] = {
        "path": str(path),
        "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
        "sizeBytes": path.stat().st_size,
    }
    try:
        frame = read_frame(path)
        info.update(
            {
                "fmt": frame.fmt,
                "bits": frame.bits,
                "isFloat": frame.is_float,
                "samples": frame.samples,
                "dims": [frame.width, frame.height],
            }
        )
    except Exception as exc:  # record but keep the harness running
        info["parseError"] = repr(exc)
    return info


def _export(item: Any, path: Path) -> dict[str, Any]:
    res = export_frame(item, path)
    res["frame"] = _record_frame(path)
    return res


def _export_n(item: Any, out_dir: Path, prefix: str, n: int) -> list[dict[str, Any]]:
    out_dir.mkdir(parents=True, exist_ok=True)
    exports = []
    for i in range(n):
        started = time.time()
        rec = _export(item, out_dir / f"{prefix}-{i}.tif")
        rec["seconds"] = round(time.time() - started, 3)
        exports.append(rec)
    return exports


def _settings_snapshot(project: Any) -> dict[str, Any]:
    return {k: project.GetSetting(k) for k in SETTING_KEYS}


def _same(value: Any, requested: str) -> bool:
    if str(value) == requested:
        return True
    try:
        return float(value) == float(requested)  # type: ignore[arg-type]
    except (TypeError, ValueError):
        return False


def _apply_settings(project: Any, steps: dict[str, Any]) -> bool:
    before = _settings_snapshot(project)
    applied = bool(project.SetSettings(SETTINGS))
    after = _settings_snapshot(project)
    if after.get("superScale") != SETTINGS["superScale"]:
        project.SetSettings({"superScale": 1})
        after = _settings_snapshot(project)
    steps["settings"] = {"set": applied, "before": before, "after": after, "requested": SETTINGS}
    mismatches = {k: after.get(k) for k in SETTING_KEYS if not _same(after.get(k), SETTINGS[k])}
    steps["settings"]["mismatches"] = mismatches
    return not mismatches


def _import_media(resolve: Any, project: Any, path: Path) -> list[Any]:
    """Import via MediaStorage (the path that works on 21.2.2)."""
    resolve.OpenPage("media")
    time.sleep(2)
    pool = project.GetMediaPool()
    pool.SetCurrentFolder(pool.GetRootFolder())
    storage = resolve.GetMediaStorage()
    imported = None
    for _ in range(6):
        imported = storage.AddItemListToMediaPool([{"media": str(path)}])
        if imported:
            break
        time.sleep(2)
    return list(imported) if imported else []


def run_session(resolve: Any, out: Path, stills: int, mode: str) -> tuple[bool, dict[str, Any]]:
    steps: dict[str, Any] = {}
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    try:
        steps["resolve"] = {
            "version": resolve.GetVersionString(),
            "productName": resolve.GetProductName(),
            "isStudio": resolve.IsStudio(),
        }
        pm = resolve.GetProjectManager()
        name = f"actinic-p2-harness-{stamp}-{mode}"
        project = pm.CreateProject(name)
        steps["project"] = {"create": "ok" if project else "refused", "name": name}
        if project is None:
            return False, steps
        if not _apply_settings(project, steps):
            return False, steps

        fixture_tiff = HOST_DIR / "host-fixture-640x512-16bit.tif"
        imported = _import_media(resolve, project, fixture_tiff)
        steps["importFixture"] = {"count": len(imported), "path": str(fixture_tiff)}
        if not imported:
            return False, steps
        clip = imported[0]
        steps["clipProperties"] = {k: clip.GetClipProperty(k) for k in CLIP_PROPS}
        steps["clipProperties"]["setDataLevelFull"] = bool(clip.SetClipProperty("Data Level", "Full"))

        pool = project.GetMediaPool()
        timeline = pool.CreateEmptyTimeline("harness-tl")
        items = pool.AppendToTimeline([{"mediaPoolItem": clip, "mediaType": 1}])
        steps["timeline"] = {"create": bool(timeline), "appended": len(items) if items else 0}
        if not timeline or not items:
            return False, steps
        item = items[0]

        base = _export_n(item, out / "frames", "base", stills)
        steps["baseStills"] = {"exports": base, "allIdenticalSha": len({e["frame"].get("sha256") for e in base}) == 1}
        if not base or "sha256" not in base[0].get("frame", {}):
            return False, steps

        # Identity: fixture content vs no-plugin export (decode rounding only).
        steps["identityCheck"] = frame_check.compare_frames(
            read_frame(fixture_tiff), read_frame(Path(base[0]["frame"]["path"])), None, PASS_TOL_LEVELS
        )

        resolve.OpenPage("edit")
        time.sleep(2)
        effect = None
        for e in resolve.GetEffectsList() or []:
            if e.get("id") == PLUGIN_ID or e.get("name") == PLUGIN_LABEL:
                effect = dict(e)
                break
        steps["effectsList"] = effect
        if effect is None:
            steps["addEffect"] = {"applied": False, "reason": "plugin not in GetEffectsList"}
            return False, steps
        add = item.AddEffect("ofx", effect.get("id", PLUGIN_ID))
        steps["addEffect"] = {
            "call": f"AddEffect('ofx', '{effect.get('id', PLUGIN_ID)}')",
            "applied": add is not None,
        }

        plugin = _export_n(item, out / "frames", "plugin", stills)
        steps["pluginStills"] = {
            "exports": plugin,
            "allIdenticalSha": len({e["frame"].get("sha256") for e in plugin}) == 1,
        }
        if not plugin or "sha256" not in plugin[0].get("frame", {}):
            return False, steps

        # Contract: identical (0 levels difference) to the no-plugin export.
        passthrough = frame_check.compare_frames(
            read_frame(Path(base[0]["frame"]["path"])),
            read_frame(Path(plugin[0]["frame"]["path"])),
            None,
            PASSTHROUGH_TOL_LEVELS,
        )
        passthrough["shaIdentical"] = (
            base[0]["frame"]["sha256"] == plugin[0]["frame"]["sha256"]
        )
        passthrough["pass"] = bool(
            passthrough.get("pass") and passthrough["shaIdentical"]
        )
        steps["passThrough"] = passthrough

        lines = ofx_log_lines()
        renders = [ln for ln in lines if ln.get("action") == "render" and ln.get("status") == "ok"]
        steps["pluginLog"] = {
            "path": str(PLUGIN_LOG),
            "renderCount": len(renders),
            "builds": sorted({str(ln.get("build")) for ln in lines if ln.get("build")}),
            "paramSchemas": sorted({str(ln.get("paramSchema")) for ln in renders}),
            "calibrated": sorted({str(ln.get("calibrated")) for ln in renders}),
            "provSha256": sorted({str(ln.get("provSha256")) for ln in renders}),
            "scales": sorted({str(ln.get("scale")) for ln in renders}),
            "windows": sorted({str(ln.get("window")) for ln in renders}),
        }
        (out / "plugin-log.json").write_text(json.dumps(lines, indent=2) + "\n")
        return True, steps
    except Exception as exc:  # keep evidence of how far we got
        steps["error"] = repr(exc)
        return False, steps


def summarize(steps: dict[str, Any]) -> tuple[str, list[str]]:
    unmet: list[str] = []
    if steps.get("settings", {}).get("mismatches"):
        unmet.append("settings not applied: " + json.dumps(steps["settings"]["mismatches"]))
    ident = steps.get("identityCheck", {})
    if not ident.get("pass"):
        unmet.append(f"identity check failed: {ident.get('failure', ident)}")
    if not steps.get("addEffect", {}).get("applied"):
        unmet.append("AddEffect not applied")
    pt = steps.get("passThrough", {})
    if not pt:
        unmet.append("pass-through check missing")
    elif not pt.get("pass"):
        unmet.append(
            f"pass-through not identical: maxLevels={pt.get('maxAbsErrorLevels')} "
            f"shaIdentical={pt.get('shaIdentical')}"
        )
    log = steps.get("pluginLog", {})
    if log.get("renderCount", 0) < 1:
        unmet.append("no plugin render log lines observed")
    if not log.get("calibrated") == ["False"]:
        unmet.append(f"render log calibrated flags: {log.get('calibrated')}")
    if log.get("provSha256") not in (["none"], None, []):
        unmet.append(f"render log provSha256: {log.get('provSha256')}")
    verdict = "PASS: harness completed" if not unmet else "PARTIAL: " + "; ".join(unmet)
    return verdict, unmet


def run(out: Path, stills: int, skip_headless: bool, keep: bool) -> int:
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    out.mkdir(parents=True, exist_ok=True)
    fixtures = verify_fixture()
    no_other_resolve()
    rotate_plugin_log(stamp)
    result: dict[str, Any] = {
        "pluginId": PLUGIN_ID,
        "startedUtc": stamp,
        "stills": stills,
        "fixtures": fixtures,
        "steps": {},
        "attempts": {},
    }

    installed_id = build_id_from_ofx(INSTALLED_OFX)
    built_id = build_id_from_ofx(BUILT_OFX)
    result["buildId"] = {
        "installedOfx": installed_id,
        "installedPath": str(INSTALLED_OFX),
        "installedSha256": sha256_of(INSTALLED_OFX),
        "builtOfx": built_id,
        "builtPath": str(BUILT_OFX),
        "builtSha256": sha256_of(BUILT_OFX),
        "installedEqualsBuilt": installed_id is not None and installed_id == built_id,
    }
    if installed_id is None:
        result["verdict"] = "FAIL: plugin not installed (run ofx/install.sh)"
        result["exitCode"] = 1
        write_result(out, result)
        return 1
    if not result["buildId"]["installedEqualsBuilt"]:
        result["verdict"] = (
            f"FAIL: installed build id {installed_id} != built artifact {built_id}; "
            "rebuild and run ofx/install.sh"
        )
        result["exitCode"] = 1
        write_result(out, result)
        return 1

    os.environ.update(resolve_env())
    active: tuple[str, dict[str, Any]] | None = None
    modes = ([] if skip_headless else [("nogui", 120.0)]) + [("gui", 240.0)]
    for mode, deadline in modes:
        log_path = out / f"resolve-{mode}-launch.log.txt"
        proc = launch_resolve(mode, log_path)
        resolve, status = connect(deadline)
        result["attempts"][mode] = {"pid": proc.pid, "connect": status, "log": str(log_path)}
        log_line(out, f"[{mode}] connect: {status}")
        if resolve is not None:
            ok, steps = run_session(resolve, out, stills, mode)
            result["steps"][mode] = steps
            if ok:
                verdict, unmet = summarize(steps)
                result["verdict"] = verdict
                result["unmet"] = unmet
                active = (mode, steps)
                try:
                    resolve.Quit()
                    time.sleep(3)
                except Exception:
                    pass
                if not keep:
                    stop_resolve(proc)
                break
            try:
                resolve.Quit()
                time.sleep(3)
            except Exception:
                pass
        if not keep:
            stop_resolve(proc)
    else:
        result["verdict"] = "FAIL: no Resolve mode produced a session"
    if active:
        mode, steps = active
        result["active"] = mode
        builds = steps.get("pluginLog", {}).get("builds", [])
        result["buildId"]["logBuilds"] = builds
        result["buildId"]["logMatchesInstalled"] = bool(builds) and all(
            b == installed_id for b in builds
        )
        if not result["buildId"]["logMatchesInstalled"]:
            result["verdict"] = "FAIL: plugin-log build ids do not match the installed bundle"
            result["unmet"] = result.get("unmet", []) + ["build-id binding failed"]
    if OFX_CACHE.exists():
        text = OFX_CACHE.read_text(errors="replace")
        idx = text.find(PLUGIN_ID)
        (out / "ofx-cache-excerpt.txt").write_text(
            f"# {OFX_CACHE}\n# plugin id at byte {idx}\n"
            + (text[max(0, idx - 300) : idx + 500] if idx != -1 else "(id not found)") + "\n"
        )
    for name in (ROLLING_LOG, Path.home() / ".local/share/DaVinciResolve/logs/rollinglog.txt"):
        if not name.exists():
            continue
        lines = name.read_text(errors="replace").splitlines()
        keep_lines = [ln for ln in lines if "ofx" in ln.lower() or "Resolve" in ln][:200]
        (out / "resolve-log-excerpt.txt").write_text(
            f"# {name} (last {len(keep_lines)} relevant of {len(lines)})\n" + "\n".join(keep_lines) + "\n"
        )
        break
    rc = 0 if str(result.get("verdict", "")).startswith("PASS") else 1
    result["exitCode"] = rc
    write_result(out, result)
    log_line(out, f"verdict: {result.get('verdict')}")
    log_line(out, f"exit: {rc}")
    return rc


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument(
        "--out",
        type=Path,
        default=None,
        help="evidence directory (default: docs/phase2/evidence/host-harness-<UTC stamp>)",
    )
    ap.add_argument("--stills", type=int, default=4, help="stills exported with and without the plugin")
    ap.add_argument("--skip-headless", action="store_true", help="skip the -nogui attempt")
    ap.add_argument("--keep-resolve", action="store_true", help="leave Resolve running (debugging)")
    args = ap.parse_args()
    out = args.out or (
        REPO / "docs" / "phase2" / "evidence" / f"host-harness-{time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())}"
    )
    out.mkdir(parents=True, exist_ok=True)
    return run(out, args.stills, args.skip_headless, args.keep_resolve)


if __name__ == "__main__":
    sys.exit(main())
