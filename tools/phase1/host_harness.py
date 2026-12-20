#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy>=2", "tifffile>=2024"]
# ///
"""Automated Resolve host harness (VAL-HOST-001/002 pre-run, VAL-ORACLE-001).

Launches Resolve (-nogui first — verified end to end on this host; GUI on
DISPLAY=:0 as fallback), creates an `actinic-p1-harness-*` project
with fixed settings (unmanaged YRGB, Full data levels, timeline at fixture
resolution), imports the synthetic fixture, exports stills with and without
the plugin via ExportFrame, probes the real export format/bit depth per file
extension, checks pass-through numerically with the frame oracle, and records
plugin-log thread ids for host concurrency observation. Always Quits Resolve.

Usage:
  uv run tools/phase1/host_harness.py [--out DIR] [--stills N]
                                      [--skip-headless] [--keep-resolve]

Note: ExportFrame needs absolute file paths; the default evidence dir is
repo-absolute for that reason.
Writes (default docs/phase1/evidence/host-harness-<UTC stamp>/):
  result.json, settings in result, frames/, probe/, plugin-log.json,
  ofx-cache-excerpt.txt, resolve-log-excerpt.txt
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

import frame_check
from frameio import read_frame
from make_fixtures import EXR_NAME, FIXTURES, TIFF_NAME, HEIGHT, WIDTH
from resolve_smoke import (
    PLUGIN_LOG,
    build_id_from_ofx,
    connect,
    excerpt_cache,
    excerpt_resolve_log,
    export_frame,
    find_effect,
    launch_resolve,
    ofx_log_lines,
    resolve_env,
    sha256_of,
    stop_resolve,
    write_result,
)

REPO = Path(__file__).resolve().parents[2]
FIXTURES_DIR = FIXTURES
INSTALLED_OFX = Path(
    "/usr/OFX/Plugins/ActinicDevelopSpike.ofx.bundle/"
    "Contents/Linux-x86-64/ActinicDevelopSpike.ofx"
)
PROBE_EXTS = ("tif", "tiff", "png", "exr")
SETTINGS = {
    "timelineResolutionWidth": str(WIDTH),
    "timelineResolutionHeight": str(HEIGHT),
    "timelineFrameRate": "24",
    "colorScienceMode": "davinciYRGB",  # unmanaged YRGB
    "videoDataLevels": "Full",
    "timelineOutputResMatchTimelineRes": "1",
    "superScale": "1",
}
SETTING_KEYS = sorted(SETTINGS)
CLIP_PROPS = (
    "Format",
    "Resolution",
    "Data Level",
    "Bit Depth",
    "FPS",
    "Pixel Aspect Ratio",
    "Duration",
)


def verify_fixtures() -> dict[str, str]:
    """Check fixture files against fixtures/phase1/SHA256SUMS.

    Returns
    -------
    dict[str, str]
        Name -> sha256 for both fixture images.

    Raises
    ------
    SystemExit
        When a fixture file is missing or its hash differs.
    """
    sums = {}
    for line in (FIXTURES_DIR / "SHA256SUMS").read_text().splitlines():
        digest, name = line.split()
        sums[name] = digest
    for name, digest in sums.items():
        path = FIXTURES_DIR / name
        if not path.exists():
            raise SystemExit(f"missing fixture {path}; run make_fixtures.py")
        got = hashlib.sha256(path.read_bytes()).hexdigest()
        if got != digest:
            raise SystemExit(f"fixture hash mismatch for {name}: {got}")
    return sums


def no_other_resolve() -> None:
    """Abort when a Resolve instance we did not start is already running."""
    out = subprocess.run(
        ["pgrep", "-af", "/opt/resolve/bin/resolve"], capture_output=True, text=True
    )
    lines = [
        ln for ln in out.stdout.splitlines() if ln.strip() and "reportCrash" not in ln
    ]
    if lines:
        raise SystemExit(
            "a Resolve instance is already running; aborting to "
            "avoid touching the user's session:\n" + "\n".join(lines)
        )


def rotate_plugin_log(stamp: str) -> None:
    if PLUGIN_LOG.exists():
        shutil.move(str(PLUGIN_LOG), str(PLUGIN_LOG) + f".{stamp}")


def _record_frame(path: Path) -> dict[str, Any]:
    """Parse an exported frame file; dims/bits/format + sha256."""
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
        if path.suffix.lower() in (".tif", ".tiff"):
            import tifffile

            with tifffile.TiffFile(path) as tif:
                page = tif.pages[0]
                info["tiff"] = {
                    "compression": str(page.compression),
                    "photometric": str(page.photometric),
                    "sampleformat": str(page.sampleformat),
                }
    except Exception as exc:  # record but keep the harness running
        info["parseError"] = repr(exc)
    return info


def _export(item: Any, path: Path) -> dict[str, Any]:
    res = export_frame(item, path)
    res["frame"] = _record_frame(path)
    return res


def _export_n(
    item: Any, out_dir: Path, prefix: str, ext: str, n: int
) -> list[dict[str, Any]]:
    out_dir.mkdir(parents=True, exist_ok=True)
    exports = []
    for i in range(n):
        started = time.time()
        rec = _export(item, out_dir / f"{prefix}-{i}.{ext}")
        rec["seconds"] = round(time.time() - started, 3)
        exports.append(rec)
    return exports


def _all_same_sha(exports: list[dict[str, Any]]) -> bool:
    shas = {e["frame"].get("sha256") for e in exports if "frame" in e}
    return len(shas) == 1 and None not in shas


def _settings_snapshot(project: Any) -> dict[str, Any]:
    return {k: project.GetSetting(k) for k in SETTING_KEYS}


def _same(value: Any, requested: str) -> bool:
    """Compare a returned setting with the requested string, numerically
    when both sides are numeric (GetSetting returns 24.0 for '24')."""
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
        # superScale is typed int in the API; retry as int.
        project.SetSettings({"superScale": 1})
        after = _settings_snapshot(project)
    steps["settings"] = {
        "set": applied,
        "before": before,
        "after": after,
        "requested": SETTINGS,
    }
    mismatches = {
        k: after.get(k) for k in SETTING_KEYS if not _same(after.get(k), SETTINGS[k])
    }
    steps["settings"]["mismatches"] = mismatches
    return not mismatches


def _import_media(resolve: Any, project: Any, path: Path) -> tuple[list[Any], str]:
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
    return (list(imported) if imported else []), "MediaStorage"


def run_session(
    resolve: Any, out: Path, stills: int, mode: str
) -> tuple[bool, dict[str, Any]]:
    """One full harness session on a connected Resolve.

    Returns
    -------
    (ok, steps) : tuple of bool and dict
        ok is True when the session reached the numeric checks.
    """
    steps: dict[str, Any] = {}
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    try:
        steps["resolve"] = {
            "version": resolve.GetVersionString(),
            "productName": resolve.GetProductName(),
            "isStudio": resolve.IsStudio(),
        }
        pm = resolve.GetProjectManager()
        name = f"actinic-p1-harness-{stamp}-{mode}"
        project = pm.CreateProject(name)
        steps["project"] = {"create": "ok" if project else "refused", "name": name}
        if project is None:
            return False, steps
        _apply_settings(project, steps)

        fixture_tiff = FIXTURES_DIR / TIFF_NAME
        imported, via = _import_media(resolve, project, fixture_tiff)
        steps["importFixture"] = {
            "count": len(imported),
            "via": via,
            "path": str(fixture_tiff),
        }
        if not imported:
            return False, steps
        clip = imported[0]
        steps["clipProperties"] = {k: clip.GetClipProperty(k) for k in CLIP_PROPS}
        steps["clipProperties"]["setDataLevelFull"] = bool(
            clip.SetClipProperty("Data Level", "Full")
        )

        pool = project.GetMediaPool()
        timeline = pool.CreateEmptyTimeline("harness-tl")
        items = pool.AppendToTimeline([{"mediaPoolItem": clip, "mediaType": 1}])
        steps["timeline"] = {
            "create": bool(timeline),
            "appended": len(items) if items else 0,
        }
        if not timeline or not items:
            return False, steps
        item = items[0]

        # Real export format/bit depth per extension (VAL-ORACLE-001 input).
        probe_dir = out / "probe"
        probe_dir.mkdir(parents=True, exist_ok=True)
        probe = {}
        for ext in PROBE_EXTS:
            rec = _export(item, probe_dir / f"frame.{ext}")
            probe[ext] = rec
        steps["exportProbe"] = probe

        base = _export_n(item, out / "frames", "base", "tif", stills)
        steps["baseStills"] = {"exports": base, "allIdentical": _all_same_sha(base)}
        if not base or "sha256" not in base[0].get("frame", {}):
            return False, steps

        # Identity: fixture content vs no-plugin export at these settings
        # (level space, so the host's 10-bit export grid cancels exactly).
        identity = frame_check.compare_frames(
            read_frame(fixture_tiff),
            read_frame(Path(base[0]["frame"]["path"])),
            None,
            frame_check.PASS_TOL_LEVELS,
        )
        steps["identityCheck"] = identity

        resolve.OpenPage("edit")
        time.sleep(2)
        effect = find_effect(resolve.GetEffectsList())
        steps["effectsList"] = dict(effect) if effect else None
        if effect is None:
            steps["addEffect"] = {
                "applied": False,
                "reason": "plugin not in GetEffectsList",
            }
            return False, steps
        add = item.AddEffect("ofx", effect["id"])
        steps["addEffect"] = {
            "call": f"AddEffect('ofx', '{effect['id']}')",
            "applied": add is not None,
        }

        plugin = _export_n(item, out / "frames", "plugin", "tif", stills)
        steps["pluginStills"] = {
            "exports": plugin,
            "allIdentical": _all_same_sha(plugin),
        }
        pass_through: dict[str, Any] = {"error": "no plugin frames"}
        if plugin and "sha256" in plugin[0].get("frame", {}):
            pass_through = frame_check.compare_frames(
                read_frame(Path(base[0]["frame"]["path"])),
                read_frame(Path(plugin[0]["frame"]["path"])),
                None,
                frame_check.PASS_TOL_LEVELS,
            )
        steps["passThrough"] = pass_through

        # Float EXR import probe (fixture 2: only kept if Resolve imports it).
        exr_path = FIXTURES_DIR / EXR_NAME
        exr_imported, exr_via = _import_media(resolve, project, exr_path)
        steps["exrImport"] = {
            "count": len(exr_imported),
            "via": exr_via,
            "path": str(exr_path),
        }
        if exr_imported:
            exr_clip = exr_imported[0]
            exr_clip.SetClipProperty("Data Level", "Full")
            steps["exrClipProperties"] = {
                k: exr_clip.GetClipProperty(k) for k in CLIP_PROPS
            }
            exr_items = pool.AppendToTimeline(
                [{"mediaPoolItem": exr_clip, "mediaType": 1}]
            )
            steps["exrTimeline"] = {"appended": len(exr_items) if exr_items else 0}
            if exr_items:
                exr_item = exr_items[0]
                # ExportFrame cannot write .exr (extension rejected on this
                # host); EXR-clip stills are exported as 16-bit TIFF instead.
                steps["exrBaseStills"] = {
                    "exports": _export_n(exr_item, out / "frames", "base-exr", "tif", 1)
                }
                exr_add = None
                try:
                    exr_add = exr_item.AddEffect("ofx", effect["id"])
                except Exception as exc:
                    exr_add = {"exception": repr(exc)}
                steps["exrAddEffect"] = {
                    "applied": exr_add is not None and not isinstance(exr_add, dict)
                }
                steps["exrPluginStills"] = {
                    "exports": _export_n(
                        exr_item, out / "frames", "plugin-exr", "tif", 1
                    )
                }
                exr_base = steps["exrBaseStills"]["exports"]
                exr_plug = steps["exrPluginStills"]["exports"]
                if (
                    exr_base
                    and exr_plug
                    and "sha256" in exr_base[0].get("frame", {})
                    and "sha256" in exr_plug[0].get("frame", {})
                ):
                    steps["exrPassThrough"] = frame_check.compare_frames(
                        read_frame(Path(exr_base[0]["frame"]["path"])),
                        read_frame(Path(exr_plug[0]["frame"]["path"])),
                        None,
                        frame_check.PASS_TOL_LEVELS,
                    )
                    steps["exrIdentityCheck"] = frame_check.compare_frames(
                        read_frame(exr_path),
                        read_frame(Path(exr_base[0]["frame"]["path"])),
                        None,
                        frame_check.PASS_TOL_LEVELS,
                    )

        # Host concurrency observation: plugin-log thread ids of the renders.
        lines = ofx_log_lines()
        renders = [ln for ln in lines if ln.get("action") == "render"]
        steps["pluginLog"] = {
            "path": str(PLUGIN_LOG),
            "renderCount": len(renders),
            "threadIds": [ln.get("tid") for ln in renders],
            "distinctThreadIds": sorted({str(ln.get("tid")) for ln in renders}),
            "builds": sorted({str(ln.get("build")) for ln in lines}),
            "actions": sorted({str(ln.get("action")) for ln in lines}),
        }
        (out / "plugin-log.json").write_text(json.dumps(lines, indent=2) + "\n")
        return True, steps
    except Exception as exc:  # keep evidence of how far we got
        steps["error"] = repr(exc)
        return False, steps


def summarize(steps: dict[str, Any]) -> tuple[str, list[str]]:
    """Verdict + unmet requirements for the active session."""
    unmet: list[str] = []
    if steps.get("settings", {}).get("mismatches"):
        unmet.append(
            "settings not applied: " + json.dumps(steps["settings"]["mismatches"])
        )
    probe = steps.get("exportProbe", {})
    formats = {ext: rec.get("frame", {}) for ext, rec in probe.items()}
    usable = {
        ext: f
        for ext, f in formats.items()
        if f.get("bits", 0) >= 16 or f.get("isFloat")
    }
    if not usable:
        unmet.append("no >=16-bit or float export format found in probe")
    ident = steps.get("identityCheck", {})
    if not ident:
        unmet.append("identity check missing")
    elif not ident.get("pass"):
        unmet.append(f"identity check maxErr={ident.get('maxAbsErrorCodes')}")
    if not steps.get("addEffect", {}).get("applied"):
        unmet.append("AddEffect not applied")
    pt = steps.get("passThrough", {})
    if not pt.get("pass"):
        unmet.append(f"pass-through failed: {pt.get('failure', pt)}")
    renders = steps.get("pluginLog", {}).get("renderCount", 0)
    if renders < 1:
        unmet.append("no plugin render log lines observed")
    verdict = "PASS: harness completed" if not unmet else "PARTIAL: " + "; ".join(unmet)
    return verdict, unmet


def _stop(proc: subprocess.Popen, keep: bool) -> None:
    if not keep:
        stop_resolve(proc)


def run(out: Path, stills: int, skip_headless: bool, keep: bool) -> int:
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    out.mkdir(parents=True, exist_ok=True)
    fixtures = verify_fixtures()
    no_other_resolve()
    rotate_plugin_log(stamp)
    result: dict[str, Any] = {
        "pluginId": "org.actinic.DevelopSpike",
        "startedUtc": stamp,
        "stills": stills,
        "fixtures": fixtures,
        "steps": {},
        "attempts": {},
    }
    installed_id = build_id_from_ofx(INSTALLED_OFX)
    result["buildId"] = {
        "installedOfx": installed_id,
        "installedPath": str(INSTALLED_OFX),
        "installedSha256": sha256_of(INSTALLED_OFX),
    }
    if installed_id is None:
        result["verdict"] = "FAIL: plugin not installed (run ofx/install.sh)"
        write_result(out, result)
        return 1

    os.environ.update(resolve_env())
    active: tuple[str, dict[str, Any]] | None = None
    modes = ([] if skip_headless else [("nogui", 90.0)]) + [("gui", 240.0)]
    for mode, deadline in modes:
        log_path = out / f"resolve-{mode}-launch.log.txt"
        proc = launch_resolve(mode, log_path)
        resolve, status = connect(deadline)
        attempt: dict[str, Any] = {
            "pid": proc.pid,
            "connect": status,
            "log": str(log_path),
        }
        result["attempts"][mode] = attempt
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
                _stop(proc, keep)
                break
            try:
                resolve.Quit()
                time.sleep(3)
            except Exception:
                pass
        _stop(proc, keep)
    else:
        result["verdict"] = "FAIL: no Resolve mode produced a session"
    if active:
        mode, steps = active
        result["active"] = mode
        excerpt_cache(out)
        excerpt_resolve_log(out)
        # Plugin-log build ids must match the installed binary (VAL-HOST-005).
        builds = steps.get("pluginLog", {}).get("builds", [])
        result["buildId"]["logBuilds"] = builds
        result["buildId"]["match"] = bool(builds) and all(
            b == installed_id for b in builds
        )
    write_result(out, result)
    return 0 if result["verdict"].startswith("PASS") else 1


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument(
        "--out",
        type=Path,
        default=None,
        help="evidence directory (default: docs/phase1/evidence/"
        "host-harness-<UTC stamp>)",
    )
    ap.add_argument(
        "--stills",
        type=int,
        default=4,
        help="stills exported with and without the plugin",
    )
    ap.add_argument(
        "--skip-headless",
        action="store_true",
        help="skip the -nogui attempt and start the GUI directly",
    )
    ap.add_argument(
        "--keep-resolve",
        action="store_true",
        help="leave Resolve running after the run (debugging)",
    )
    args = ap.parse_args()
    # Absolute: Resolve resolves relative ExportFrame paths against its own
    # cwd and fails with "filePath is not accessible".
    out = args.out or (
        REPO
        / "docs"
        / "phase1"
        / "evidence"
        / f"host-harness-{time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())}"
    )
    return run(out, args.stills, args.skip_headless, args.keep_resolve)


if __name__ == "__main__":
    sys.exit(main())
