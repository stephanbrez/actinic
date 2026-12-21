#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = []
# ///
"""One-command .drp template helper (VAL-HOST-005 part 3).

`create` is the user-facing command: it launches Resolve (GUI), builds the
template project (fixed unmanaged settings, the Phase 2 host fixture clip,
Actinic Develop attached, layout from the resolution probe), saves it, prints
the exact committed calibration path plus the <= 6 GUI steps, waits until the
user pressed Import (detected through the plugin log), exports one preview
frame to bind the render-logged param-schema version and calibration sha256,
exports the project to cache/phase2-host/<name>.drp, records the template
manifest, and quits the Resolve instance it launched.

`dry-run` performs the identical scripted setup headlessly (-nogui, GUI
fallback), does NOT perform any user GUI step, exports the uncalibrated
project to cache/phase2-host/<name>-dryrun.drp (the verify-command refusal
demo target) and quits.

Usage:
  uv run tools/phase2/drp_template_helper.py create [--name NAME] [--connect]
  uv run tools/phase2/drp_template_helper.py dry-run [--name NAME]
                                                     [--skip-headless]
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "phase1"))

from resolve_smoke import (  # noqa: E402
    connect,
    export_frame,
    launch_resolve,
    ofx_log_lines,
    resolve_env,
    stop_resolve,
)

PLUGIN_ID = "org.actinic.Develop"
PLUGIN_LABEL = "Actinic Develop"
INSTALLED_OFX = Path(
    "/usr/OFX/Plugins/ActinicDevelop.ofx.bundle/Contents/Linux-x86-64/ActinicDevelop.ofx"
)
HOST_DIR = REPO / "fixtures" / "phase2" / "host"
FIXTURE = HOST_DIR / "host-fixture-640x512-16bit.tif"
CALIBRATION = HOST_DIR / "host-calibration.json"
OUT_DIR = REPO / "cache" / "phase2-host"
EVIDENCE = REPO / "docs" / "phase2" / "evidence"
SETTINGS = {
    "timelineResolutionWidth": "640",
    "timelineResolutionHeight": "512",
    "timelineFrameRate": "24",
    "colorScienceMode": "davinciYRGB",  # unmanaged YRGB
    "videoDataLevels": "Full",
    "timelineOutputResMatchTimelineRes": "1",
    "superScale": "1",
}
TIMELINE = "main"
POLL_SECONDS = 2
POLL_TIMEOUT_S = 30 * 60


def sha256_of(path: Path) -> str:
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


def no_other_resolve() -> None:
    out = subprocess.run(  # noqa: S603
        ["pgrep", "-af", "/opt/resolve/bin/resolve"], capture_output=True, text=True
    )
    lines = [
        ln for ln in out.stdout.splitlines() if ln.strip() and "pgrep" not in ln and "reportCrash" not in ln
    ]
    if lines:
        raise SystemExit(
            "a Resolve instance is already running; close it first or use --connect:\n"
            + "\n".join(lines)
        )


def connect_or_launch(args: argparse.Namespace, log_path: Path) -> tuple[Any, Any, str]:
    """Connect to a running Resolve (--connect) or launch GUI Resolve."""
    if args.connect:
        return connect(30.0)[0], None, "connected-to-running"
    no_other_resolve()
    os.environ.update(resolve_env())
    log_path.parent.mkdir(parents=True, exist_ok=True)
    proc = launch_resolve("gui", log_path)
    resolve, status = connect(240.0)
    if resolve is None:
        stop_resolve(proc)
        raise SystemExit(f"Resolve GUI did not become scriptable ({status}); see {log_path}")
    return resolve, proc, "launched-gui"


def latest_probe_layout() -> dict[str, Any]:
    """Layout decision from the newest resolution-probe JSON (VAL-HOST-005)."""
    probes = sorted(EVIDENCE.glob("probe-*/probe.json"))
    if not probes:
        return {"layout": "single-timeline", "probe": None, "note": "no probe JSON found; default single-timeline"}
    doc = json.loads(probes[-1].read_text())
    return {
        "layout": doc.get("layoutFollows", "single-timeline"),
        "probe": str(probes[-1]),
        "probeVerdict": doc.get("verdict"),
    }


def setup_project(resolve: Any, project_name: str, layout: str) -> dict[str, Any]:
    """Create the template project: settings, fixture clip, timeline, plugin."""
    pm = resolve.GetProjectManager()
    project = pm.CreateProject(project_name)
    if project is None:
        # A previous aborted run left the project behind: replace it wholesale
        # (reusing it could double-attach the effect).
        pm.DeleteProject(project_name)
        project = pm.CreateProject(project_name)
    if project is None:
        raise SystemExit(
            f"CreateProject({project_name!r}) refused even after delete; close Resolve and retry"
        )
    project.SetSettings(SETTINGS)
    readback = {k: project.GetSetting(k) for k in SETTINGS}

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
        raise SystemExit(f"media import failed for {FIXTURE}")
    clip = imported[0]
    clip.SetClipProperty("Data Level", "Full")

    if layout != "single-timeline":
        # One timeline per resolution with the calibrated grade propagated by
        # scripted grade copy is the documented fallback (probe outcome
        # "scripted change does not work"); the probe currently decides.
        raise SystemExit(f"layout {layout!r} not implemented yet; see the probe JSON")

    timeline = pool.CreateEmptyTimeline(TIMELINE)
    items = pool.AppendToTimeline([{"mediaPoolItem": clip, "mediaType": 1}])
    if not timeline or not items:
        raise SystemExit("timeline creation/append failed")
    item = items[0]

    resolve.OpenPage("edit")
    time.sleep(2)
    effect = None
    for e in resolve.GetEffectsList() or []:
        if e.get("id") == PLUGIN_ID or e.get("name") == PLUGIN_LABEL:
            effect = dict(e)
            break
    if effect is None:
        raise SystemExit("org.actinic.Develop not found in GetEffectsList (plugin installed?)")
    add = item.AddEffect("ofx", effect.get("id", PLUGIN_ID))
    if not add:
        raise SystemExit(f"AddEffect('ofx', '{effect.get('id', PLUGIN_ID)}') refused")

    # No Project.SaveProject on 21.2.2 (attribute is None); ExportProject
    # persists the project (Phase 1 PERSIST-006).
    return {
        "project": project,
        "projectName": project_name,
        "timeline": timeline,
        "item": item,
        "settingsReadback": readback,
        "effect": effect,
    }


def gui_steps(cal_path: Path) -> str:
    return "\n".join(
        [
            "GUI steps (5 of <= 6; the helper does everything else):",
            f"  1. Select the fixture clip on the '{TIMELINE}' timeline (click it).",
            "  2. Open the Inspector (top-left 'Inspector' button), 'Effects' section.",
            "  3. Click into the 'Calibration JSON' field of 'Actinic Develop' and paste:",
            f"       {cal_path}",
            "  4. Click the 'Import' button.",
            "  5. Check the plugin 'Status' reads 'Calibrated: Fixed, Color Negative (imported from ...)'.",
            "The helper detects the import and exports the .drp automatically.",
        ]
    )


def poll_import(cal_path: Path, cal_sha: str, log_path: Path) -> dict[str, Any]:
    """Wait for the plugin-log import line for the committed calibration."""
    deadline = time.time() + POLL_TIMEOUT_S
    seen_reject = 0
    print(f"waiting for Import (polls {log_path}, up to {POLL_TIMEOUT_S // 60} min)...", flush=True)
    while time.time() < deadline:
        for ln in ofx_log_lines():
            if ln.get("action") != "import":
                continue
            if str(ln.get("path", "")) != str(cal_path):
                continue
            if ln.get("status") == "ok":
                if ln.get("sha256") != cal_sha:
                    raise SystemExit(
                        f"imported calibration sha256 {ln.get('sha256')} != committed {cal_sha}; "
                        "the template must use the committed calibration"
                    )
                return ln
            if ln.get("status") == "rejected":
                seen_reject += 1
                print(
                    f"import rejected: {ln.get('detail')}\n"
                    "  fix the path in the Inspector and press Import again.",
                    flush=True,
                )
        time.sleep(POLL_SECONDS)
    raise SystemExit(
        "timed out waiting for Import; Resolve was left quit — re-run the command"
    )


def last_render_line() -> dict[str, Any]:
    renders = [ln for ln in ofx_log_lines() if ln.get("action") == "render" and ln.get("status") == "ok"]
    if not renders:
        raise SystemExit("no plugin render log line after the preview export")
    return renders[-1]


def write_manifest(path: Path, manifest: dict[str, Any]) -> None:
    path.write_text(json.dumps(manifest, indent=2) + "\n")


def finish_and_export(
    setup: dict[str, Any], name: str, drp_path: Path, manifest_extra: dict[str, Any]
) -> dict[str, Any]:
    ok = setup["pm"].ExportProject(setup["projectName"], str(drp_path), True)
    if not ok or not drp_path.exists():
        raise SystemExit(f"ExportProject returned {ok!r}")
    manifest = {
        "template": name,
        "drp": str(drp_path),
        "drpSha256": sha256_of(drp_path),
        "buildId": build_id_from_ofx(INSTALLED_OFX),
        "installedOfx": str(INSTALLED_OFX),
        "fixture": {"path": str(FIXTURE), "sha256": sha256_of(FIXTURE)},
        "calibration": manifest_extra.get("calibration"),
        "paramSchemaVersion": manifest_extra.get("paramSchemaVersion"),
        "renderLog": manifest_extra.get("renderLog"),
        "calibrated": manifest_extra.get("calibrated"),
        "layout": manifest_extra.get("layout"),
        "probe": manifest_extra.get("probe"),
        "settings": SETTINGS,
        "createdUtc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
    }
    write_manifest(drp_path.with_name(drp_path.stem + ".manifest.json"), manifest)
    return manifest


def cmd_create(args: argparse.Namespace) -> int:
    name = args.name
    drp_path = OUT_DIR / f"{name}.drp"
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    if not CALIBRATION.exists() or not FIXTURE.exists():
        raise SystemExit("committed host fixture/calibration missing (fixtures/phase2/host/)")
    cal_sha = sha256_of(CALIBRATION)
    layout_info = latest_probe_layout()
    print(f"calibration path to paste: {CALIBRATION}")
    print(f"layout: {layout_info['layout']} (probe: {layout_info.get('probe')})")

    log_path = EVIDENCE / f"template-{name}-gui-launch.log.txt"
    resolve, proc, how = connect_or_launch(args, log_path)
    print(f"resolve: {how}")
    try:
        setup = setup_project(resolve, f"actinic-p2-template-{name}", layout_info["layout"])
        setup["pm"] = resolve.GetProjectManager()
        print(gui_steps(CALIBRATION))
        import_line = poll_import(CALIBRATION, cal_sha, log_path)
        print(f"import detected: sha256={import_line.get('sha256')}")

        preview = OUT_DIR / f"{name}-preview.tif"
        res = export_frame(setup["item"], preview)
        if not preview.exists():
            raise SystemExit(f"preview export failed: {res}")
        render = last_render_line()
        if render.get("provSha256") != cal_sha:
            raise SystemExit(
                f"render-logged provSha256 {render.get('provSha256')} != committed calibration sha {cal_sha}"
            )
        if render.get("calibrated") is not True:
            raise SystemExit("render log says calibrated=false after Import; template unusable")
        print(
            f"render binding: build={render.get('build')} paramSchema={render.get('paramSchema')} "
            f"provSha256={render.get('provSha256')}"
        )

        manifest = finish_and_export(
            setup,
            name,
            drp_path,
            {
                "calibration": {"path": str(CALIBRATION), "sha256": cal_sha},
                "paramSchemaVersion": render.get("paramSchema"),
                "renderLog": render,
                "calibrated": True,
                "layout": layout_info["layout"],
                "probe": layout_info.get("probe"),
            },
        )
        print(f"template ready: {drp_path}")
        print(f"manifest: {manifest['drp'].replace('.drp', '.manifest.json')}")
        print(f"next: uv run tools/phase2/verify_template.py {drp_path}")
        return 0
    finally:
        try:
            resolve.Quit()
            time.sleep(3)
        except Exception:
            pass
        if proc is not None:
            stop_resolve(proc)


def cmd_dry_run(args: argparse.Namespace) -> int:
    name = args.name
    drp_path = OUT_DIR / f"{name}-dryrun.drp"
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    layout_info = latest_probe_layout()
    modes = ([] if args.skip_headless else [("nogui", 120.0)]) + [("gui", 240.0)]
    for mode, deadline in modes:
        no_other_resolve()
        os.environ.update(resolve_env())
        log_path = OUT_DIR / f"{name}-dryrun-{mode}-launch.log.txt"
        proc = launch_resolve(mode, log_path)
        resolve, status = connect(deadline)
        try:
            if resolve is None:
                print(f"[{mode}] connect failed ({status}); trying next mode")
                continue
            print(f"[{mode}] connected")
            setup = setup_project(resolve, f"actinic-p2-template-{name}-dryrun", layout_info["layout"])
            setup["pm"] = resolve.GetProjectManager()
            print("dry-run: scripted setup complete; the GUI steps below are NOT performed")
            print(gui_steps(CALIBRATION))
            preview = OUT_DIR / f"{name}-dryrun-preview.tif"
            res = export_frame(setup["item"], preview)
            if not preview.exists():
                raise SystemExit(f"dry-run preview export failed: {res}")
            render = last_render_line()
            manifest = finish_and_export(
                setup,
                f"{name}-dryrun",
                drp_path,
                {
                    "calibration": None,  # dry-run: no Import, plugin left Uncalibrated
                    "paramSchemaVersion": render.get("paramSchema"),
                    "renderLog": render,
                    "calibrated": False,
                    "layout": layout_info["layout"],
                    "probe": layout_info.get("probe"),
                },
            )
            print(f"dry-run export: {drp_path} (sha256 {manifest['drpSha256'][:16]}...)")
            print(
                "dry-run verify (must refuse): "
                f"uv run tools/phase2/verify_template.py {drp_path}"
            )
            return 0
        finally:
            try:
                if resolve is not None:
                    resolve.Quit()
                    time.sleep(3)
            except Exception:
                pass
            stop_resolve(proc)
    raise SystemExit("dry-run: no Resolve mode completed the setup")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    for cmd_name in ("create", "dry-run"):
        p = sub.add_parser(cmd_name)
        p.add_argument("--name", default="template", help="template name (file cache/phase2-host/<name>.drp)")
        if cmd_name == "create":
            p.add_argument(
                "--connect",
                action="store_true",
                help="attach to an already-running GUI Resolve instead of launching one",
            )
        else:
            p.add_argument("--skip-headless", action="store_true", help="start the GUI directly")
        p.set_defaults(func=cmd_create if cmd_name == "create" else cmd_dry_run)
    args = ap.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
