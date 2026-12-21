#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy>=2", "tifffile>=2024"]
# ///
"""Scripted timeline-resolution probe (VAL-HOST-005 part 2).

Runs headless before any user GUI step: creates a probe project, imports the
Phase 2 host fixture, and for each target resolution (native 640x512, 2x
1280x1024, 0.5x 320x256) applies the timeline resolution through the scripting
API (Timeline.SetSetting first, Project.SetSettings as fallback), reads the
setting back, exports a frame, and checks the exported dimensions. The outcome
— "scripted change works" / "scripted change does not work" — is recorded in
probe.json and decides the .drp template layout (single timeline vs one
timeline per resolution; docs/phase2/drp-template-protocol.md).

Resolve is always quit. Run:
  uv run tools/phase2/resolution_probe.py [--out DIR]
"""

from __future__ import annotations

import argparse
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
    resolve_env,
    stop_resolve,
)

HOST_DIR = REPO / "fixtures" / "phase2" / "host"
WIDTH, HEIGHT = 640, 512
TARGETS = [
    ("native", WIDTH, HEIGHT),
    ("2x", WIDTH * 2, HEIGHT * 2),
    ("0.5x", WIDTH // 2, HEIGHT // 2),
]
RES_KEYS = ("timelineResolutionWidth", "timelineResolutionHeight")
SETTINGS = {
    "timelineResolutionWidth": str(WIDTH),
    "timelineResolutionHeight": str(HEIGHT),
    "timelineFrameRate": "24",
    "colorScienceMode": "davinciYRGB",
    "videoDataLevels": "Full",
    "timelineOutputResMatchTimelineRes": "1",
    "superScale": "1",
}


def no_other_resolve() -> None:
    out = subprocess.run(  # noqa: S603
        ["pgrep", "-af", "/opt/resolve/bin/resolve"], capture_output=True, text=True
    )
    lines = [
        ln for ln in out.stdout.splitlines() if ln.strip() and "pgrep" not in ln and "reportCrash" not in ln
    ]
    if lines:
        raise SystemExit(
            "a Resolve instance is already running; aborting to avoid touching the user's session:\n"
            + "\n".join(lines)
        )


def _same(value: Any, requested: str) -> bool:
    if str(value) == requested:
        return True
    try:
        return float(value) == float(requested)  # type: ignore[arg-type]
    except (TypeError, ValueError):
        return False


def _frame_dims(path: Path) -> list[int] | None:
    if not path.exists():
        return None
    import tifffile

    raw = tifffile.imread(path)
    return [int(raw.shape[1]), int(raw.shape[0])]


def _set_resolution(timeline: Any, project: Any, w: int, h: int) -> dict[str, Any]:
    """Apply the resolution via Timeline.SetSetting; fall back to the project."""
    rec: dict[str, Any] = {"requested": [w, h]}
    try:
        applied = bool(timeline.SetSetting(RES_KEYS[0], str(w))) and bool(
            timeline.SetSetting(RES_KEYS[1], str(h))
        )
        readback = {k: timeline.GetSetting(k) for k in RES_KEYS}
        rec["timelineAttempt"] = {"api": "timeline", "applied": applied, "readback": readback}
    except Exception as exc:
        rec["timelineAttempt"] = {"api": "timeline", "error": repr(exc)}
        applied = False
        readback = {}
    if applied and all(_same(readback.get(k), str(v)) for k, v in zip(RES_KEYS, (w, h))):
        rec["api"] = "timeline"
        rec["applied"] = True
        rec["readback"] = readback
        rec["readbackMatch"] = True
        return rec
    project.SetSettings({RES_KEYS[0]: str(w), RES_KEYS[1]: str(h)})
    readback = {k: project.GetSetting(k) for k in RES_KEYS}
    rec["api"] = "project"
    rec["applied"] = True
    rec["readback"] = readback
    rec["readbackMatch"] = all(
        _same(readback.get(k), str(v)) for k, v in zip(RES_KEYS, (w, h))
    )
    return rec


def run(out: Path, keep: bool) -> int:
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    out.mkdir(parents=True, exist_ok=True)
    no_other_resolve()
    result: dict[str, Any] = {"startedUtc": stamp, "fixture": str(HOST_DIR / "host-fixture-640x512-16bit.tif"), "targets": {}}

    os.environ.update(resolve_env())
    fixture = HOST_DIR / "host-fixture-640x512-16bit.tif"
    if not fixture.exists():
        raise SystemExit(f"missing fixture {fixture}")

    for mode, deadline in [("nogui", 120.0), ("gui", 240.0)]:
        log_path = out / f"resolve-{mode}-launch.log.txt"
        proc = launch_resolve(mode, log_path)
        resolve, status = connect(deadline)
        result[f"launch-{mode}"] = {"pid": proc.pid, "connect": status, "log": str(log_path)}
        try:
            if resolve is None:
                continue
            # (verdict set below; failures fall through to the next mode)
            pm = resolve.GetProjectManager()
            name = f"actinic-p2-probe-{stamp}-{mode}"
            project = pm.CreateProject(name)
            result["project"] = {"name": name, "create": "ok" if project else "refused"}
            if project is None:
                continue
            project.SetSettings(SETTINGS)
            result["settingsReadback"] = {k: project.GetSetting(k) for k in SETTINGS}

            resolve.OpenPage("media")
            time.sleep(2)
            pool = project.GetMediaPool()
            pool.SetCurrentFolder(pool.GetRootFolder())
            imported = None
            storage = resolve.GetMediaStorage()
            for _ in range(6):
                imported = storage.AddItemListToMediaPool([{"media": str(fixture)}])
                if imported:
                    break
                time.sleep(2)
            result["import"] = {"count": len(imported) if imported else 0}
            if not imported:
                continue
            timeline = pool.CreateEmptyTimeline("probe-tl")
            items = pool.AppendToTimeline([{"mediaPoolItem": imported[0], "mediaType": 1}])
            result["timeline"] = {"create": bool(timeline), "appended": len(items) if items else 0}
            if not timeline or not items:
                continue
            item = items[0]

            all_ok = True
            for label, w, h in TARGETS:
                started = time.time()
                rec = _set_resolution(timeline, project, w, h)
                path = out / "frames" / f"{label}.tif"
                path.parent.mkdir(parents=True, exist_ok=True)
                res = export_frame(item, path)
                rec["export"] = res
                dims = _frame_dims(path)
                rec["exportDims"] = dims
                rec["dimsMatch"] = dims == [w, h]
                rec["seconds"] = round(time.time() - started, 3)
                result["targets"][label] = rec
                all_ok = all_ok and bool(rec["readbackMatch"] and rec["dimsMatch"])
            result["verdict"] = (
                "scripted change works" if all_ok else "scripted change does not work"
            )
            result["layoutFollows"] = (
                "single-timeline" if all_ok else "one-timeline-per-resolution"
            )
            break
        finally:
            try:
                if resolve is not None:
                    resolve.Quit()
                    time.sleep(3)
            except Exception:
                pass
            if not keep:
                stop_resolve(proc)
    if "verdict" not in result:
        result["verdict"] = "FAIL: no Resolve mode completed the probe"
    result["finishedUtc"] = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    # The contract names this artifact "probe JSON".
    (out / "probe.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps({"verdict": result["verdict"], "evidence": str(out)}, indent=2))
    return 0 if result["verdict"] == "scripted change works" or result["verdict"] == "scripted change does not work" else 1


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument(
        "--out",
        type=Path,
        default=None,
        help="evidence directory (default: docs/phase2/evidence/probe-<UTC stamp>)",
    )
    ap.add_argument("--keep-resolve", action="store_true", help="leave Resolve running (debugging)")
    args = ap.parse_args()
    out = args.out or (
        REPO / "docs" / "phase2" / "evidence" / f"probe-{time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())}"
    )
    return run(out, args.keep_resolve)


if __name__ == "__main__":
    sys.exit(main())
