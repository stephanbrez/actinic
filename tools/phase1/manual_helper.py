#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "tifffile"]
# ///
"""Helper commands for the user-run manual GUI protocol (VAL-DOC-003).

Connects to a RUNNING Resolve GUI (the user launches Resolve first). All
state that is tedious or error-prone by hand is scripted here: project
setup with the fixed oracle settings, base-frame exports, frame exports,
.drp export/import, photo-album setup/export, plugin-log excerpts. The
GUI-only assertions (add effect, press Import/Analyze, menus, screenshots)
stay manual — see docs/phase1/manual-protocol.md.

Usage: uv run tools/phase1/manual_helper.py <command> ...
Commands:
  check-env                 verify installed .ofx, fixtures, evidence dirs
  build-id                  print the installed .ofx build id (for results.yaml)
  setup                     create project actinic-p1-manual-<stamp>, timeline
                            A..G, base frames, calibration copies (Resolve GUI
                            must be running)
  status                    print project, still map, build ids, log tail
  export STILL TAG [N]      export still A..G current frame xN to
                            frames/<STILL>-<TAG>[.N].tif
  burst                     export A..G once each (RENDER-003 observation)
  open [NAME]               load the manual project (default: from run.json)
  drp-export                export the manual project .drp (PERSIST-006)
  drp-import                import the .drp as a new project and export
                            stills A and D
  photo-setup               create photo album + photo, export photo base
  photo-export TAG          export the photo as frames/photo-<TAG>.tif
  log-tail [N]              print last N plugin-log lines (default 15)
  log-copy TAG [N]          save last N plugin-log lines to logs/<TAG>-plugin-log.txt
  quit                      ask Resolve to quit
"""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

from resolve_smoke import PLUGIN_LOG, build_id_from_ofx, export_frame

REPO = Path(__file__).resolve().parents[2]
MANUAL = REPO / "docs" / "phase1" / "evidence" / "manual"
FRAMES = MANUAL / "frames"
SHOTS = MANUAL / "screenshots"
LOGS = MANUAL / "logs"
RUN_JSON = MANUAL / "run.json"
FIXTURES = REPO / "fixtures" / "phase1"
CAL_DIR = Path.home() / "actinic-p1-manual"
INSTALLED_OFX = Path(
    "/usr/OFX/Plugins/ActinicDevelopSpike.ofx.bundle/"
    "Contents/Linux-x86-64/ActinicDevelopSpike.ofx"
)
STILLS = "ABCDEFG"
# Which media pool item feeds which still: main tif (A,B,F,G), D tif copy,
# E tif copy, EXR (C). Copies give D and E their own clip attributes
# (Data Level scenarios must not touch the other stills).
MEDIA_SOURCES = {
    "main": FIXTURES / "actinic-fixture-16bit.tif",
    "D": FIXTURES / "actinic-fixture-16bit.tif",
    "E": FIXTURES / "actinic-fixture-16bit.tif",
    "C": FIXTURES / "actinic-float.exr",
}
STILL_MEDIA = {"A": "main", "B": "main", "C": "C", "D": "D", "E": "E", "F": "main", "G": "main"}
CAL_FILES = (
    "calibration-valid.json",
    "calibration-valid-2.json",
    "calibration-malformed.json",
    "calibration-wrong-version.json",
)
SETTINGS = {
    "timelineResolutionWidth": "320",
    "timelineResolutionHeight": "256",
    "timelineFrameRate": "24",
    "colorScienceMode": "davinciYRGB",  # unmanaged YRGB
    "videoDataLevels": "Full",
    "timelineOutputResMatchTimelineRes": "1",
    "superScale": "1",
}


def connect() -> Any:
    """Connect to the running Resolve GUI (user-launched)."""
    api = "/opt/resolve/Developer/Scripting"
    os.environ.setdefault("RESOLVE_SCRIPT_API", api)
    os.environ.setdefault(
        "RESOLVE_SCRIPT_LIB", "/opt/resolve/libs/Fusion/fusionscript.so"
    )
    sys.path.append(api + "/Modules")
    import DaVinciResolveScript

    resolve = DaVinciResolveScript.scriptapp("Resolve")
    if resolve is None:
        sys.exit(
            "could not connect to Resolve; launch Resolve (GUI) first, "
            "then retry this command"
        )
    return resolve


def _same(value: Any, requested: str) -> bool:
    if str(value) == requested:
        return True
    try:
        return float(value) == float(requested)  # type: ignore[arg-type]
    except (TypeError, ValueError):
        return False


def sha256_of(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def load_run() -> dict[str, Any]:
    if not RUN_JSON.exists():
        sys.exit(f"{RUN_JSON} missing; run: uv run tools/phase1/manual_helper.py setup")
    return json.loads(RUN_JSON.read_text())


def project_of(resolve: Any, run: dict[str, Any]) -> Any:
    pm = resolve.GetProjectManager()
    project = pm.GetCurrentProject()
    name = run["project"]
    if project is None or project.GetName() != name:
        sys.exit(
            f"the open project is {project.GetName() if project else None!r}; "
            f"open {name!r} first (menu File > Project Manager, or: "
            "uv run tools/phase1/manual_helper.py open)"
        )
    return project


def timeline_of(project: Any) -> Any:
    for idx in range(1, 33):
        tl = project.GetTimelineByIndex(idx)
        if tl is None:
            break
        if tl.GetName() == "main":
            return tl
    sys.exit('timeline "main" not found in the manual project')


def item_of(project: Any, run: dict[str, Any], still: str) -> Any:
    if still not in STILLS:
        sys.exit(f"unknown still {still!r}; use one of A..G")
    start = run["starts"][still]
    for item in timeline_of(project).GetItemListInTrack("video", 1):
        if int(item.GetStart()) == start:
            return item
    sys.exit(f"no timeline item at start {start} for still {still}")


def do_export(item: Any, path: Path) -> dict[str, Any]:
    res = export_frame(item, path)
    if not path.exists():
        sys.exit(f"export failed: {res}")
    return res


def cmd_build_id() -> None:
    bid = build_id_from_ofx(INSTALLED_OFX)
    if not bid:
        sys.exit(f"no build id found in {INSTALLED_OFX}; run ofx/install.sh")
    print(bid)


def cmd_check_env() -> None:
    bid = build_id_from_ofx(INSTALLED_OFX)
    print(f"installed .ofx : {INSTALLED_OFX}")
    print(f"  exists       : {INSTALLED_OFX.exists()}")
    print(f"  build id     : {bid or 'NOT FOUND — reinstall (ofx/install.sh)'}")
    print(f"plugin log     : {PLUGIN_LOG} (exists: {PLUGIN_LOG.exists()})")
    for name in (*CAL_FILES, "actinic-fixture-16bit.tif", "actinic-float.exr"):
        path = FIXTURES / name
        print(f"fixture {name}: exists={path.exists()} sha256={sha256_of(path)[:16]}…")
    for sub in (FRAMES, SHOTS, LOGS):
        sub.mkdir(parents=True, exist_ok=True)
        print(f"evidence dir   : {sub}")
    if not bid:
        sys.exit(1)


def cmd_setup() -> None:
    resolve = connect()
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    pm = resolve.GetProjectManager()
    name = f"actinic-p1-manual-{stamp}"
    project = pm.CreateProject(name)
    if project is None:
        sys.exit(f"CreateProject({name!r}) refused; is a project open? Save/quit first")
    # SetSettings' return value is unreliable in the GUI session; trust the
    # GetSetting readback instead.
    project.SetSettings(SETTINGS)
    after = {k: project.GetSetting(k) for k in SETTINGS}
    if after.get("superScale") != SETTINGS["superScale"]:
        project.SetSettings({"superScale": 1})
        after = {k: project.GetSetting(k) for k in SETTINGS}
    bad = {k: after[k] for k in SETTINGS if not _same(after[k], SETTINGS[k])}
    if bad:
        pm.DeleteProject(name)
        sys.exit(f"settings not applied: {bad}; aborted, project {name} deleted")

    # Rotate the plugin log so the protocol session has its own file.
    if PLUGIN_LOG.exists():
        shutil.move(str(PLUGIN_LOG), str(PLUGIN_LOG) + f".{stamp}")

    # Calibration copies the protocol edits (fixtures/ stays pristine).
    CAL_DIR.mkdir(parents=True, exist_ok=True)
    for cal in CAL_FILES:
        shutil.copy2(FIXTURES / cal, CAL_DIR / cal)
    shutil.copy2(FIXTURES / "calibration-valid.json", CAL_DIR / "calibration-p7.json")
    uni = CAL_DIR / "path with spaces"
    uni.mkdir(exist_ok=True)
    shutil.copy2(FIXTURES / "calibration-valid.json", uni / "ünïcode.json")

    # Media: copies give D and E independent clip attributes.
    media: dict[str, Any] = {}
    resolve.OpenPage("media")
    time.sleep(2)
    pool = project.GetMediaPool()
    pool.SetCurrentFolder(pool.GetRootFolder())
    storage = resolve.GetMediaStorage()
    for key, src in MEDIA_SOURCES.items():
        if key == "C":
            path = src
        else:
            path = CAL_DIR / f"still-{key}.tif"
            shutil.copy2(src, path)
        imported = None
        for _ in range(6):
            imported = storage.AddItemListToMediaPool([{"media": str(path)}])
            if imported:
                break
            time.sleep(2)
        if not imported:
            sys.exit(f"media import failed for {path}")
        media[key] = imported[0]
        media[key].SetClipProperty("Data Level", "Full")

    timeline = pool.CreateEmptyTimeline("main")
    if not timeline:
        sys.exit('CreateEmptyTimeline("main") refused')
    starts: dict[str, int] = {}
    for still in STILLS:
        items = pool.AppendToTimeline(
            [{"mediaPoolItem": media[STILL_MEDIA[still]], "mediaType": 1}]
        )
        if not items:
            sys.exit(f"AppendToTimeline failed for still {still}")
        starts[still] = int(items[0].GetStart())

    FRAMES.mkdir(parents=True, exist_ok=True)
    SHOTS.mkdir(parents=True, exist_ok=True)
    LOGS.mkdir(parents=True, exist_ok=True)
    base: dict[str, str] = {}
    for still in STILLS:
        path = FRAMES / f"base-{still}.tif"
        do_export(item_of_for_setup(timeline, starts[still]), path)
        base[still] = sha256_of(path)

    build_id = build_id_from_ofx(INSTALLED_OFX)
    run = {
        "project": name,
        "stamp": stamp,
        "buildId": build_id,
        "resolveBuild": resolve.GetVersionString(),
        "starts": starts,
        "baseSha256": base,
        "calDir": str(CAL_DIR),
    }
    RUN_JSON.write_text(json.dumps(run, indent=2) + "\n")
    print(json.dumps(run, indent=2))
    print(f"\nOK. Project {name!r} created; base frames for A..G exported.")
    print(f"Build id for results.yaml: {build_id}")
    print("Next: docs/phase1/manual-protocol.md step 1.1 (Color page).")


def item_of_for_setup(timeline: Any, start: int) -> Any:
    for item in timeline.GetItemListInTrack("video", 1):
        if int(item.GetStart()) == start:
            return item
    sys.exit(f"no item at start {start}")


def cmd_status() -> None:
    run = load_run()
    resolve = connect()
    pm = resolve.GetProjectManager()
    project = pm.GetCurrentProject()
    print(f"project        : {project.GetName() if project else None} (want {run['project']})")
    print(f"build id       : {run['buildId']} (installed {build_id_from_ofx(INSTALLED_OFX)})")
    print(f"resolve build  : {run['resolveBuild']} / now {resolve.GetVersionString()}")
    if project and project.GetName() == run["project"]:
        for still in STILLS:
            item = item_of(project, run, still)
            print(f"  still {still}: start={item.GetStart()} name={item.GetName()}")
    tail = 5
    if PLUGIN_LOG.exists():
        lines = PLUGIN_LOG.read_text(errors="replace").splitlines()
        print(f"plugin log     : {PLUGIN_LOG} ({len(lines)} lines), last {tail}:")
        for ln in lines[-tail:]:
            print("  " + ln)


def cmd_export(still: str, tag: str, count: int = 1) -> None:
    run = load_run()
    resolve = connect()
    project = project_of(resolve, run)
    item = item_of(project, run, still)
    for i in range(1, count + 1):
        suffix = "" if count == 1 else f"-{i}"
        path = FRAMES / f"{still}-{tag}{suffix}.tif"
        do_export(item, path)
        print(f"exported {path} sha256={sha256_of(path)[:16]}…")


def cmd_burst() -> None:
    run = load_run()
    resolve = connect()
    project = project_of(resolve, run)
    for still in STILLS:
        path = FRAMES / f"burst-{still}.tif"
        do_export(item_of(project, run, still), path)
        print(f"exported {path}")


def cmd_open(name: str | None = None) -> None:
    run = load_run()
    resolve = connect()
    pm = resolve.GetProjectManager()
    target = name or run["project"]
    project = pm.LoadProject(target)
    if project is None:
        sys.exit(f"LoadProject({target!r}) returned None")
    print(f"opened project {target}")


def cmd_drp_export() -> None:
    run = load_run()
    resolve = connect()
    project_of(resolve, run)  # aborts when the manual project is not open
    out = MANUAL / "persist006"
    out.mkdir(parents=True, exist_ok=True)
    path = out / "project.drp"
    # ExportProject lives on the ProjectManager (21.2.2).
    ok = resolve.GetProjectManager().ExportProject(run["project"], str(path), True)
    if not ok or not path.exists():
        sys.exit(f"ExportProject returned {ok}")
    info = (
        f"project: {run['project']}\n"
        f"drp: {path}\n"
        f"size: {path.stat().st_size} bytes\n"
        f"sha256: {sha256_of(path)}\n"
        f"withStillsAndLUTs: True\n"
    )
    (out / "drp-info.txt").write_text(info)
    print(info.rstrip())


def cmd_drp_import() -> None:
    run = load_run()
    resolve = connect()
    pm = resolve.GetProjectManager()
    src = MANUAL / "persist006" / "project.drp"
    if not src.exists():
        sys.exit(f"{src} missing; run drp-export first")
    target = run["project"] + "-import"
    if not pm.ImportProject(str(src), target):
        sys.exit(f"ImportProject({src}, {target!r}) refused")
    if pm.LoadProject(target) is None:
        sys.exit(f"LoadProject({target!r}) returned None")
    project = pm.GetCurrentProject()
    timeline = None
    for idx in range(1, 33):
        tl = project.GetTimelineByIndex(idx)
        if tl is None:
            break
        if tl.GetName() == "main":
            timeline = tl
    if timeline is None:
        sys.exit('imported project has no timeline "main"')
    starts = run["starts"]
    for still in ("A", "D"):
        for item in timeline.GetItemListInTrack("video", 1):
            if int(item.GetStart()) == starts[still]:
                path = FRAMES / f"{still}-persist006.tif"
                do_export(item, path)
                print(f"exported {path}")
                break
    print("Exported. Check the param panels (PERSIST-006), then run: "
          "uv run tools/phase1/manual_helper.py open")


def _find_pool_item(project: Any, tail: str) -> Any:
    root = project.GetMediaPool().GetRootFolder()
    for clip in root.GetClipList():
        path = clip.GetClipProperty("File Path")
        if path and str(path).endswith(tail):
            return clip
    sys.exit(f"no media pool item with file path ending in {tail!r}")


def cmd_photo_setup() -> None:
    run = load_run()
    resolve = connect()
    project = project_of(resolve, run)
    clip = _find_pool_item(project, "still-main.tif")
    album = None
    for idx in range(1, 65):
        a = project.GetPhotoAlbumByIndex(idx)
        if a is None:
            break
        if a.GetName() == "actinic-p1-manual":
            album = a
    pool = project.GetMediaPool()
    if album is None:
        # Photo album creation lives on the MediaPool (21.2.2).
        album = pool.CreatePhotoAlbumFromPhotos("actinic-p1-manual", [clip])
    if album is None:
        album = pool.CreateEmptyPhotoAlbum("actinic-p1-manual")
        if album is not None:
            added = pool.AddToPhotoAlbum([clip])
            if not added:
                album = None
    if album is None:
        sys.exit("photo album creation refused; create it by hand in the "
                 "Photo page and run photo-export anyway")
    photos = album.GetPhotoList()
    if not photos:
        sys.exit("photo album is empty")
    photo = photos[0]
    path = FRAMES / "photo-base.tif"
    res = photo.ExportFrame(
        {"outputType": "file", "filePath": str(path)}
    )
    if not path.exists():
        sys.exit(f"photo ExportFrame failed: {res}")
    print(f"photo base exported: {path} result={res}")
    probe = _probe(path)
    print(f"format probe: {probe}")
    print("Next: protocol step 9.2 (add the plugin to the photo in the Photo page).")


def cmd_photo_export(tag: str) -> None:
    run = load_run()
    resolve = connect()
    project = project_of(resolve, run)
    album = None
    for idx in range(1, 65):
        a = project.GetPhotoAlbumByIndex(idx)
        if a is None:
            break
        if a.GetName() == "actinic-p1-manual":
            album = a
    if album is None:
        sys.exit('photo album "actinic-p1-manual" not found')
    photos = album.GetPhotoList()
    if not photos:
        sys.exit("photo album is empty")
    path = FRAMES / f"photo-{tag}.tif"
    res = photos[0].ExportFrame({"outputType": "file", "filePath": str(path)})
    if not path.exists():
        sys.exit(f"photo ExportFrame failed: {res}")
    print(f"exported {path} result={res}")
    print(f"format probe: {_probe(path)}")


def _probe(path: Path) -> dict[str, Any]:
    try:
        import frame_check

        frame = frame_check.read_frame(path)
        return {
            "dims": [frame.width, frame.height],
            "bits": frame.bits,
            "isFloat": frame.is_float,
            "fmt": frame.fmt,
        }
    except Exception as exc:  # probe only; never block the protocol
        return {"parseError": repr(exc)}


def cmd_log_tail(n: int = 15) -> None:
    if not PLUGIN_LOG.exists():
        sys.exit(f"{PLUGIN_LOG} does not exist")
    lines = PLUGIN_LOG.read_text(errors="replace").splitlines()
    for ln in lines[-n:]:
        print(ln)


def cmd_log_copy(tag: str, n: int = 400) -> None:
    if not PLUGIN_LOG.exists():
        sys.exit(f"{PLUGIN_LOG} does not exist")
    LOGS.mkdir(parents=True, exist_ok=True)
    lines = PLUGIN_LOG.read_text(errors="replace").splitlines()
    out = LOGS / f"{tag}-plugin-log.txt"
    out.write_text(
        f"# last {min(n, len(lines))} of {len(lines)} lines from {PLUGIN_LOG}\n"
        + "\n".join(lines[-n:])
        + "\n"
    )
    print(f"wrote {out}")


def cmd_quit() -> None:
    resolve = connect()
    resolve.Quit()
    time.sleep(3)
    out = subprocess.run(
        ["pgrep", "-x", "resolve"], check=False, capture_output=True, text=True
    )
    print("resolve still running" if out.stdout.strip() else "resolve quit")


def main() -> int:
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return 2
    cmd, rest = args[0], args[1:]
    if cmd == "check-env":
        cmd_check_env()
    elif cmd == "build-id":
        cmd_build_id()
    elif cmd == "setup":
        cmd_setup()
    elif cmd == "status":
        cmd_status()
    elif cmd == "export":
        cmd_export(rest[0], rest[1], int(rest[2]) if len(rest) > 2 else 1)
    elif cmd == "burst":
        cmd_burst()
    elif cmd == "open":
        cmd_open(rest[0] if rest else None)
    elif cmd == "drp-export":
        cmd_drp_export()
    elif cmd == "drp-import":
        cmd_drp_import()
    elif cmd == "photo-setup":
        cmd_photo_setup()
    elif cmd == "photo-export":
        cmd_photo_export(rest[0])
    elif cmd == "log-tail":
        cmd_log_tail(int(rest[0]) if rest else 15)
    elif cmd == "log-copy":
        cmd_log_copy(rest[0], int(rest[1]) if len(rest) > 1 else 400)
    elif cmd == "quit":
        cmd_quit()
    else:
        print(f"unknown command {cmd!r}", file=sys.stderr)
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
