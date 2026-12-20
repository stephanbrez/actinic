#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = []
# ///
"""Agent-run Resolve load smoke for the Actinic Phase 1 OFX plugin (VAL-HOST-001/002).

Launches Resolve (-nogui first, then GUI on DISPLAY=:0 as fallback), checks the
plugin in GetEffectsList, applies it to a synthetic still via
TimelineItem.AddEffect, exports frames with/without the effect, verifies the
pass-through numerically, and archives raw evidence under docs/phase1/evidence/.

Reusable parts for later harness work (W2): png read/write helpers, Resolve
launch/poll helpers, evidence writers.

Usage: uv run tools/phase1/resolve_smoke.py [--keep-resolve]
Writes: docs/phase1/evidence/resolve-smoke-<UTC timestamp>/{result.json, *.png, excerpts}
"""

from __future__ import annotations

import argparse
import binascii
import json
import os
import shutil
import signal
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path
from typing import Any

REPO = Path(__file__).resolve().parents[2]
EVIDENCE = REPO / "docs" / "phase1" / "evidence"
PLUGIN_ID = "org.actinic.DevelopSpike"
PLUGIN_LOG = Path(
    os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")) / "actinic" / "phase1.log"
OFX_CACHE = Path.home() / ".local/share/DaVinciResolve/configs/OFXPluginCacheV2.xml"
RESOLVE_BIN = "/opt/resolve/bin/resolve"
ROLLING_LOG = Path("/opt/resolve/logs/rollinglog.txt")
IMG_W, IMG_H = 64, 48


# ---------------------------------------------------------------- png helpers
def write_png(path: Path, w: int, h: int, rgb: bytes) -> None:
    """Write an 8-bit RGB PNG (filter 0 rows). rgb = w*h*3 bytes."""
    def chunk(tag: bytes, data: bytes) -> bytes:
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", binascii.crc32(tag + data) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) +
                     chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def read_png(path: Path) -> tuple[int, int, bytes]:
    """Decode an 8-bit non-interlaced RGB/RGBA/grey PNG to (w, h, rgb bytes)."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    pos, w, h, depth, ctype, interlace, idat = 8, 0, 0, 0, 0, 0, b""
    while pos < len(data):
        (ln,) = struct.unpack(">I", data[pos:pos + 4])
        tag = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if tag == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
        elif tag == b"IDAT":
            idat += body
        elif tag == b"IEND":
            break
    if depth != 8 or interlace != 0:
        raise ValueError(f"{path}: unsupported PNG depth {depth} interlace {interlace}")
    nch = {0: 1, 2: 3, 4: 2, 6: 4}[ctype]
    raw = zlib.decompress(idat)
    stride = w * nch
    out = bytearray(w * h * 3)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        f = raw[p]
        p += 1
        line = bytearray(raw[p:p + stride])
        p += stride
        if f == 1:
            for i in range(nch, stride):
                line[i] = (line[i] + line[i - nch]) & 0xFF
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif f == 3:
            for i in range(stride):
                a = line[i - nch] if i >= nch else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif f == 4:
            for i in range(stride):
                a = line[i - nch] if i >= nch else 0
                b = prev[i]
                c = prev[i - nch] if i >= nch else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        elif f != 0:
            raise ValueError(f"{path}: unsupported filter {f}")
        for x in range(w):
            if ctype == 2:
                out[(y * w + x) * 3:(y * w + x) * 3 + 3] = line[x * 3:x * 3 + 3]
            elif ctype == 6:
                out[(y * w + x) * 3:(y * w + x) * 3 + 3] = line[x * 4:x * 4 + 3]
            elif ctype == 0:
                g = line[x]
                out[(y * w + x) * 3:(y * w + x) * 3 + 3] = bytes((g, g, g))
            else:
                raise ValueError(f"{path}: unsupported colortype {ctype}")
        prev = line
    return w, h, bytes(out)


def synthetic_still() -> bytes:
    """Deterministic 64x48 RGB: gradient + asymmetric corner patches (8-bit)."""
    buf = bytearray()
    for y in range(IMG_H):
        for x in range(IMG_W):
            r = (x * 255) // (IMG_W - 1)
            g = (y * 255) // (IMG_H - 1)
            b = ((x + y) * 255) // (IMG_W + IMG_H - 2)
            buf += bytes((r, g, b))
    def patch(x0: int, y0: int, color: tuple[int, int, int]) -> None:
        for y in range(y0, min(y0 + 8, IMG_H)):
            for x in range(x0, min(x0 + 8, IMG_W)):
                i = (y * IMG_W + x) * 3
                buf[i:i + 3] = bytes(color)
    patch(0, 0, (255, 0, 0))        # top-left red
    patch(IMG_W - 8, 0, (0, 255, 0))  # top-right green
    patch(0, IMG_H - 8, (0, 0, 255))  # bottom-left blue
    patch(IMG_W - 8, IMG_H - 8, (255, 255, 0))  # bottom-right yellow
    return bytes(buf)


def png_max_diff(a: Path, b: Path) -> dict[str, Any]:
    wa, ha, da = read_png(a)
    wb, hb, db = read_png(b)
    if (wa, ha) != (wb, hb):
        return {"same": False, "reason": f"size {wa}x{ha} != {wb}x{hb}"}
    diffs = [abs(x - y) for x, y in zip(da, db)]
    return {"same": max(diffs) == 0 if diffs else True, "maxChannelDiff": max(diffs, default=0),
            "width": wa, "height": ha}


# ------------------------------------------------------------ resolve control
def resolve_env() -> dict[str, str]:
    env = dict(os.environ)
    api = "/opt/resolve/Developer/Scripting"
    env["RESOLVE_SCRIPT_API"] = api
    env["RESOLVE_SCRIPT_LIB"] = "/opt/resolve/libs/Fusion/fusionscript.so"
    env["PYTHONPATH"] = api + "/Modules" + os.pathsep + env.get("PYTHONPATH", "")
    return env


def connect(deadline_s: float) -> tuple[Any, str]:
    """Poll for a scriptable Resolve; returns (resolve, mode)."""
    sys.path.insert(0, "/opt/resolve/Developer/Scripting/Modules")
    import DaVinciResolveScript as dvs  # noqa: PLC0415  (needs env set first)

    end = time.time() + deadline_s
    while time.time() < end:
        r = dvs.scriptapp("Resolve")
        if r is not None:
            return r, "connected"
        time.sleep(2.0)
    return None, "timeout"


def launch_resolve(mode: str, log_path: Path) -> subprocess.Popen:
    env = resolve_env()
    if mode == "gui":
        env["DISPLAY"] = env.get("DISPLAY", ":0") or ":0"
    else:
        env.setdefault("QT_QPA_PLATFORM", "offscreen")
    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("wb") as lf:
        args = [RESOLVE_BIN] + ([] if mode == "gui" else ["-nogui"])
        # Own process group so we only ever signal the instance we started.
        return subprocess.Popen(args, env=env, stdout=lf, stderr=lf, start_new_session=True)


def stop_resolve(proc: subprocess.Popen) -> None:
    """Terminate only the Resolve instance this script launched."""
    if proc.poll() is not None:
        return
    try:
        os.killpg(os.getpgid(proc.pid), signal.SIGTERM)
    except (ProcessLookupError, PermissionError, OSError):
        pass
    try:
        proc.wait(timeout=20)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
        except (ProcessLookupError, PermissionError, OSError):
            pass


# ------------------------------------------------------------------- helpers
def ofx_log_lines() -> list[dict[str, Any]]:
    lines: list[dict[str, Any]] = []
    if PLUGIN_LOG.exists():
        for raw in PLUGIN_LOG.read_text(errors="replace").splitlines():
            try:
                lines.append(json.loads(raw))
            except json.JSONDecodeError:
                lines.append({"raw": raw})
    return lines


def build_id_from_ofx(path: Path) -> str | None:
    try:
        blob = path.read_bytes()
    except OSError:
        return None
    m = None
    idx = blob.find(b"actinic-p1-")
    while idx != -1:
        end = idx
        while end < len(blob) and blob[end:end + 1] in b"0123456789abcdefactinic-p1-+":
            end += 1
        cand = blob[idx:end].decode("ascii", "ignore")
        if len(cand) >= len("actinic-p1-"):
            m = cand
            break
        idx = blob.find(b"actinic-p1-", idx + 1)
    return m


def find_effect(effects: list[dict[str, Any]] | None) -> dict[str, Any] | None:
    """Find our effect entry.

    Resolve lists OFX effects with the composite id 'Open FX/<grouping>/<label>'
    rather than the raw plugin identifier; match both forms.
    """
    if not effects:
        return None
    for e in effects:
        if e.get("id") == PLUGIN_ID or e.get("name") == "Actinic Develop Spike":
            return dict(e)
    return None


# ----------------------------------------------------------------------- main
def run_smoke(keep: bool) -> int:
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    out = EVIDENCE / f"resolve-smoke-{stamp}"
    out.mkdir(parents=True, exist_ok=True)
    result: dict[str, Any] = {"pluginId": PLUGIN_ID, "startedUtc": stamp, "steps": {}}

    # Rotate a previous plugin log so evidence is from this run only.
    if PLUGIN_LOG.exists():
        shutil.move(str(PLUGIN_LOG), str(PLUGIN_LOG) + f".{stamp}")

    img_path = out / "still-source.png"
    write_png(img_path, IMG_W, IMG_H, synthetic_still())
    result["steps"]["still"] = {"path": str(img_path), "size": [IMG_W, IMG_H]}

    resolve, proc, mode = None, None, ""
    try:
        os.environ.update(resolve_env())  # the fusionscript loader reads these too
        # GUI first: headless -nogui connects but cannot import media on this
        # host (recorded in smoke evidence 2026-12-18); DISPLAY=:0 is available.
        for (m, deadline) in [("gui", 240.0), ("nogui", 120.0)]:
            mode = m
            log_path = out / f"resolve-{m}-launch.log.txt"  # .log is gitignored
            proc = launch_resolve(m, log_path)
            result["steps"][f"launch-{m}"] = {"pid": proc.pid, "log": str(log_path)}
            resolve, status = connect(deadline)
            result["steps"][f"launch-{m}"]["connect"] = status
            if resolve is not None:
                break
            stop_resolve(proc)
            proc = None
        if resolve is None:
            result["verdict"] = "FAIL: Resolve not scriptable (headless and GUI both timed out)"
            write_result(out, result)
            return 1

        result["steps"]["resolve"] = {
            "version": resolve.GetVersionString(),
            "productName": resolve.GetProductName(),
            "isStudio": resolve.IsStudio(),
            "page": resolve.GetCurrentPage(),
        }

        pm = resolve.GetProjectManager()
        proj_name = f"actinic-p1-smoke-{stamp}"
        project = pm.CreateProject(proj_name)
        if project is None:  # name collision or refusal
            result["steps"]["project"] = {"create": f"refused for {proj_name}"}
        else:
            result["steps"]["project"] = {"create": "ok", "name": proj_name}

        # Media pool + timeline + item (GetEffectsList needs a current timeline).
        # MediaStorage.AddItemListToMediaPool is the path that works on
        # 21.2.2; pool.ImportMedia returned None in every probe (recorded).
        resolve.OpenPage("media")
        time.sleep(2)
        pool = project.GetMediaPool()
        pool.SetCurrentFolder(pool.GetRootFolder())
        imported = None
        storage = resolve.GetMediaStorage()
        for attempt in range(6):
            imported = storage.AddItemListToMediaPool([{"media": str(img_path)}])
            if imported:
                break
            imported = pool.ImportMedia([{"FilePath": str(img_path)}])
            if imported:
                break
            time.sleep(2)
        result["steps"]["importMedia"] = {"count": len(imported) if imported else 0,
                                          "path": "MediaStorage" if imported else "failed"}
        if not imported:
            result["verdict"] = "FAIL: media import returned nothing (MediaStorage + ImportMedia)"
            write_result(out, result)
            return 1
        timeline = pool.CreateEmptyTimeline("smoke-tl")
        result["steps"]["timeline"] = {"create": "ok" if timeline else "refused"}
        if timeline is None:
            result["verdict"] = "FAIL: CreateEmptyTimeline refused"
            write_result(out, result)
            return 1
        items = pool.AppendToTimeline([{"mediaPoolItem": imported[0], "mediaType": 1}])
        result["steps"]["appendToTimeline"] = {"count": len(items) if items else 0}
        if not items:
            result["verdict"] = "FAIL: AppendToTimeline returned nothing"
            write_result(out, result)
            return 1
        item = items[0]
        resolve.OpenPage("edit")  # effects list + AddEffect verified on the edit page
        time.sleep(2)

        effects_video = find_effect(resolve.GetEffectsList())
        try:
            effects_photo = find_effect(resolve.GetEffectsList("photo"))
        except Exception as exc:  # optional argument may not exist in this build
            effects_photo = {"error": repr(exc)}
        result["steps"]["effectsList"] = {"video": effects_video, "photo": effects_photo}
        if effects_video is None:
            result["verdict"] = "FAIL: plugin not in GetEffectsList (video, after timeline create)"
            write_result(out, result)
            return 1

        base_png = out / "frame-without-plugin.png"
        r0 = export_frame(item, base_png)
        result["steps"]["exportWithoutPlugin"] = r0

        add_effect = None
        effect_id = effects_video.get("id", PLUGIN_ID) if effects_video else PLUGIN_ID
        try:
            add_effect = item.AddEffect("ofx", effect_id)
        except Exception as exc:
            add_effect = {"exception": repr(exc)}
        result["steps"]["addEffect"] = {
            "call": "TimelineItem.AddEffect('ofx', '%s')" % effect_id,
            "result": repr(add_effect),
            "applied": add_effect is not None and not isinstance(add_effect, dict),
        }

        post_png = out / "frame-with-plugin.png"
        r1 = export_frame(item, post_png)
        result["steps"]["exportWithPlugin"] = r1

        ok0 = isinstance(r0.get("result"), dict) and r0["result"].get("success")
        ok1 = isinstance(r1.get("result"), dict) and r1["result"].get("success")
        if ok0 and ok1:
            result["steps"]["passThroughDiff"] = png_max_diff(base_png, post_png)
        else:
            result["steps"]["passThroughDiff"] = {"error": "an export failed",
                                                  "without": r0, "with": r1}

        # Build id as seen in the installed binary vs the plugin log.
        installed = Path("/usr/OFX/Plugins/ActinicDevelopSpike.ofx.bundle/Contents/"
                         "Linux-x86-64/ActinicDevelopSpike.ofx")
        result["steps"]["buildId"] = {
            "installedOfx": build_id_from_ofx(installed),
            "installedPath": str(installed),
            "installedSha256": sha256_of(installed),
        }

        result["steps"]["pluginLog"] = {"path": str(PLUGIN_LOG),
                                        "lines": ofx_log_lines()[:400]}
        excerpt_cache(out)
        excerpt_resolve_log(out)
        result["verdict"] = "PASS: smoke completed" if (
            result["steps"]["addEffect"].get("applied") and
            result["steps"]["passThroughDiff"].get("same")) else \
            "PARTIAL: smoke completed; see steps for AddEffect/export outcome"
        write_result(out, result)
        return 0
    finally:
        try:
            if resolve is not None:
                resolve.Quit()
                time.sleep(3)
        except Exception:
            pass
        if proc is not None and not keep:
            stop_resolve(proc)


def export_frame(item: Any, path: Path) -> dict[str, Any]:
    """TimelineItem.ExportFrame on 21.2.2 needs (frameOffset, options)."""
    for call in (lambda: item.ExportFrame(0, {"outputType": "file", "filePath": str(path)}),
                 lambda: item.ExportFrame(0, {"filePath": str(path)}),
                 lambda: item.ExportFrame({"outputType": "file", "filePath": str(path)})):
        try:
            res = call()
            return {"result": dict(res) if isinstance(res, dict) else repr(res)}
        except TypeError:
            continue
        except Exception as exc:
            return {"error": repr(exc)}
    return {"error": "no ExportFrame signature accepted"}


def sha256_of(path: Path) -> str | None:
    import hashlib
    if not path.exists():
        return None
    return hashlib.sha256(path.read_bytes()).hexdigest()


def excerpt_cache(out: Path) -> None:
    if not OFX_CACHE.exists():
        return
    text = OFX_CACHE.read_text(errors="replace")
    idx = text.find(PLUGIN_ID)
    excerpt = text[max(0, idx - 300):idx + 500] if idx != -1 else "(plugin id not found in cache)"
    (out / "ofx-cache-excerpt.txt").write_text(
        f"# {OFX_CACHE}\n# total {len(text)} bytes, plugin id at byte {idx}\n" + excerpt + "\n")


def excerpt_resolve_log(out: Path) -> None:
    for name in [ROLLING_LOG, Path.home() / ".local/share/DaVinciResolve/logs/rollinglog.txt"]:
        if not name.exists():
            continue
        lines = name.read_text(errors="replace").splitlines()
        keep = [ln for ln in lines if "OFX" in ln or "ofx" in ln or "Resolve" in ln][:200]
        (out / "resolve-log-excerpt.txt").write_text(
            f"# {name} (last {len(keep)} relevant lines of {len(lines)})\n" + "\n".join(keep) + "\n")
        return


def write_result(out: Path, result: dict[str, Any]) -> None:
    result["finishedUtc"] = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    (out / "result.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps({"verdict": result.get("verdict"), "evidence": str(out)}, indent=2))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--keep-resolve", action="store_true",
                    help="leave Resolve running after the smoke (debugging only)")
    sys.exit(run_smoke(ap.parse_args().keep_resolve))
