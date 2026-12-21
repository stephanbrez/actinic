# Actinic Phase 1 — manual GUI protocol (user-run, VAL-DOC-003)

> **Post-run corrections (2026-12-20).** This file is kept as executed, because the
> committed evidence was produced by these exact steps. Known errors found during the
> run — read before reusing it (details: `README.md` → Findings → Protocol lessons):
> - Phase 9: the Photo page has no node graph. Apply the plugin from the Photo page
>   **Effects** library (category *Actinic*) by dragging onto the album photo; its
>   controls are in Inspector → Effects → Open FX. Also press **Analyze** there.
> - Phase 7: "Save as Shared node" (not "Make Shared Node"); shared nodes auto-lock and
>   a locked node silently ignores Import/Analyze — unlock first (right-click → Lock
>   Node). Add the shared node by right-clicking an existing node (Add Node → shared
>   entry) so it is wired into the chain.
> - Before A-derived exports, reset still A's grade (no leftover test nodes).
> - Phase 2.1: include a path with spaces and non-ASCII characters.
> - Phase 17.3: "RESULT: READY" is not reachable when per-entry timestamps are left empty
>   (waived by user decision); judge with the validation record instead.

You run this once on Resolve Studio 21.2.2 (Linux). It produces the evidence for
every GUI assertion: HOST-002 (fallback only), HOST-003/004/005, IMPORT-001/002/003,
PERSIST-001..007, ANALYZE-001..004, RENDER-001/002/003 (GUI parts). Fill
`evidence/manual/results.yaml` as you go; the ingestion script checks completeness,
build-id binding, evidence files and the ORACLE-001 frame checks at the end.

## Time estimate

| Phase | What | Est. |
|-------|------|------|
| 0 | Setup (helper does project/timeline/frames) | 6 min |
| 1 | Color node + plugin panel **(checkpoint 1)** | 6 min |
| 2 | Import **(checkpoint 2)** | 12 min |
| 3 | Bad calibrations | 6 min |
| 4 | Analyze on A and C | 8 min |
| 5 | PERSIST-007 A/B instances | 7 min |
| 6 | PERSIST-003 copy grade | 7 min |
| 7 | PERSIST-004 shared node | 7 min |
| 8 | PERSIST-005 PowerGrade | 5 min |
| 9 | Photo page | 8 min |
| 10 | RENDER-001 3x export + RENDER-003 burst | 5 min |
| 11 | RENDER-002 proxy/resolution scenarios | 9 min |
| 12 | ANALYZE-004 scenarios | 9 min |
| 13 | PERSIST-006 .drp (scripted) | 5 min |
| 14 | Restart 1 (persist + analyze after restart) | 9 min |
| 15 | Restart 2 (JSON moved) | 6 min |
| 16 | Restart 3 (JSON deleted) | 6 min |
| 17 | Fill results + run ingestion | 6 min |
| **Total** | | **≈ 2 h ± 20 min** |

The mission's earlier 30–60 min estimate predates the full 21-assertion contract
set; this is what the targets actually cost. Phases 0–4 (≈ 38 min) cover
HOST-003/005, IMPORT-001/002/003, ANALYZE-001/002/003 — if you must split the run,
that is the natural first sitting (the project persists; phases 14–16 restart it
anyway). Both early-abort checkpoints cap the loss if the basics fail.

## Conventions

- Evidence dir: `docs/phase1/evidence/manual/`. Screenshots go to `screenshots/`
  (PNG), helper-exported frames to `frames/`, log excerpts to `logs/`. The
  filenames below are fixed — the ingestion checks they exist.
- Results file: `docs/phase1/evidence/manual/results.yaml` — fill status,
  timestamp (ISO 8601 UTC), notes, evidence lists per entry. Frame paths in it
  are pre-filled and produced by the helper; do not rename frames.
- Helper: `uv run tools/phase1/manual_helper.py <command>` (see `--help`). It
  talks to the RUNNING Resolve; launch Resolve first.
- A "still" is a clip on the timeline the helper built: stills `A B C D E F G`
  (A, B, F, G from the 16-bit TIFF fixture, C from the float EXR, D and E from
  private TIFF copies so their clip attributes can be changed independently).
  Do not reorder or delete timeline clips; `helper status` shows the map.
- Calibration copies live in `~/actinic-p1-manual/` (setup creates them). ALL
  path edits in this protocol happen on those copies — never edit
  `fixtures/phase1/` files.
- Resolve creates two plugin instances per clip effect (known host behaviour);
  both show the same params — harmless, note it if you see doubled log lines.
- If the plugin misbehaves: record it (`status: fail` + notes + evidence).
  Do not work around defects.

## Assertion-id -> step map

| Assertion | Steps | Evidence anchors |
|-----------|-------|------------------|
| VAL-HOST-003 | 1.1–1.7 | `host003-*.png`, `frames/A-defaults.tif`, `logs/host003-plugin-log.txt` |
| VAL-HOST-005 | 0.1, 1.3–1.4 | build id vs installed .ofx, `host003-params.png` |
| VAL-IMPORT-001 | 2.1 | `import001-path-typed.png` |
| VAL-IMPORT-002 | 2.2–2.7 | `import002-*.png`, `frames/A-import-ok/imp2/canonical.tif` |
| VAL-IMPORT-003 | 3.1–3.4 | `import003-*.png`, `frames/A-bad-*.tif` |
| VAL-ANALYZE-001 | 4.1–4.3, 11.1, 11.4, 12.1–12.6, 14.8 | `analyze001-*.png`, presses list, `logs/analyze001-plugin-log.txt` |
| VAL-ANALYZE-002 | 4.2 | stats block in results |
| VAL-ANALYZE-003 | 4.4, 14.5, 14.8 | `analyze003-*.png` |
| VAL-PERSIST-001 | 14.1–14.7 | `persist001-*.png`, prerestart/postrestart frames |
| VAL-PERSIST-002 | 14.2, 15.1–15.3, 16.1–16.4 | `persist002-*.png`, `frames/A-p2-2/p2-3.tif` |
| VAL-PERSIST-003 | 6.1–6.4 | `persist003-*.png`, `frames/C-p3*.tif`, `frames/A-p3-unchanged.tif` |
| VAL-PERSIST-004 | 7.1–7.4, 14.6 | `persist004-*.png`, `frames/A-p4-after.tif`, `frames/D-*.tif` |
| VAL-PERSIST-005 | 8.1–8.4 | `persist005-powergrade.png`, `frames/G-pg.tif` |
| VAL-PERSIST-006 | 13.1–13.4 | `persist006/`, `frames/A-persist006.tif`, `frames/D-persist006.tif` |
| VAL-PERSIST-007 | 5.1–5.7 | `persist007-*.png`, `frames/A-p7-after.tif`, `frames/B-p7-after.tif` |
| VAL-HOST-004 | 9.1–9.6 | `host004-*.png`, `frames/photo-*.tif` |
| VAL-RENDER-001 | 10.1–10.3 | `frames/render001-{1,2,3}.tif`, `logs/render001-plugin-log.txt` |
| VAL-RENDER-002 | 11.1–11.6 | `render002-*.png`, `frames/*proxy-half/res640*.tif`, `logs/render002-plugin-log.txt` |
| VAL-RENDER-003 | 10.4 | `logs/render003-burst-plugin-log.txt` |
| VAL-ANALYZE-004 | 12.1–12.8 | `analyze004-*.png`, scenarios list |
| VAL-HOST-002 | 18 (contingency only) | fallback box below |

## Phase 0 — Setup (~6 min)

Preconditions: branch `implement-phase1` checked out; plugin built and installed
(`ofx/install.sh`, README §1) — no other Resolve instance running. Evidence
binds to the build id embedded in the INSTALLED .ofx (step 0.1 prints it); do
not rebuild during the protocol — a rebuild changes the id and invalidates the
pre-run harness binding (if you must rebuild, re-run
`uv run tools/phase1/host_harness.py` first, per docs/phase1/README.md §3).

1. `uv run tools/phase1/manual_helper.py check-env` — prints the installed .ofx
   build id, fixture hashes, evidence dirs. **Record the build id** (you will
   paste it into results.yaml in step 17.1). If the build id is missing →
   reinstall first.
2. Launch Resolve (GUI). Wait for the project manager. Do not open a project.
3. `uv run tools/phase1/manual_helper.py setup` — creates project
   `actinic-p1-manual-<stamp>` with the oracle settings (unmanaged YRGB, Full
   data levels, 320x256@24), imports the fixtures, builds timeline `main` with
   stills A..G, exports the base frames `frames/base-<still>.tif`, copies the
   calibration JSONs to `~/actinic-p1-manual/`, rotates the plugin log.
   Record: project name, build id, Resolve build (`21.2.2.9`) into the `run`
   block of results.yaml. If setup fails → STOP and report the output.
4. Open the Color page (page ribbon). Timeline `main` with 7 stills should be
   current.

## Phase 1 — Color node + plugin panel (~6 min) — CHECKPOINT 1

1. Click still A in the clip strip (bottom of the Color page). Node 01 is
   selected.
2. Open the Effects Library (top-left, "Effects"/"Open FX" button if hidden) >
   Open FX > Actinic > **Actinic Develop Spike**, drag it onto node 01.
3. With node 01 selected, open the OpenFX palette (top-right palette area). The
   plugin controls appear. Verify:
   - **Build ID** = the id recorded in step 0.1 (read-only field);
   - `Calibration JSON` path field (note: does Resolve show a Browse button?);
   - `Import` and `Analyze` buttons;
   - `Gain R/G/B = 1.0`, `Offset R/G/B = 0.0` (greyed out — snapshot is
     Import-only);
   - `Source path`, `Schema version`, `Import time`, `Content sha256` empty;
   - `Min/Max/Mean R/G/B = 0`, `Pixel count = 0`, `Non-finite pixels = 0`;
   - `Analysis metadata`, `Analysis status`, `Status` empty.
   The viewer shows still A unchanged (defaults = pass-through).
4. Screenshots: node graph + panel → `screenshots/host003-node-graph.png`,
   `screenshots/host003-params.png` (this screenshot is also the HOST-005
   param evidence).
5. `helper export A defaults` → `frames/A-defaults.tif` (defaults render on the
   GUI-added node; ingestion checks it equals `base-A`).
6. `helper log-copy host003 200` → `logs/host003-plugin-log.txt`. Expect
   `instance create` + `render` lines with `"build":"actinic-p1-…"` matching
   step 0.1 and no error lines.
7. **⚠ CHECKPOINT 1 — stop here if any of these fail**: viewer renders without
   error, Build ID matches, no error dialogs, no plugin errors in the log.
   If it fails: fill the results entry (`status: fail`, notes), stop, and
   report before the long phases.

## Phase 2 — Import (~12 min) — CHECKPOINT 2

1. (IMPORT-001) Click into the `Calibration JSON` field and type/paste the
   absolute path `/home/<you>/actinic-p1-manual/calibration-valid.json`.
   Record in the results entry: was there a Browse button, did typing/pasting
   work. Screenshot → `screenshots/import001-path-typed.png`. Do NOT press
   Import yet. Observe: Gain still 1.0, viewer unchanged (path change alone
   has no effect — EvaluateOnChange=0).
2. Press **Import**. Expected: `Status` = "Import ok: schema_version 1 from …";
   Gain R/G/B = 1.25 / 0.90 / 1.10; Offset = 0.02 / -0.03 / 0.05; `Source
   path` = the path; `Schema version` = 1; `Import time` = UTC timestamp;
   `Content sha256` = 64 hex chars. The viewer changes visibly (transform).
   **⚠ CHECKPOINT 2 — if Import fails, stop and report** (everything later
   depends on it).
3. Screenshot → `screenshots/import002-after.png`. Then
   `helper export A import-ok` and `helper log-copy import002 200`.
4. (path change alone) Change the path text to
   `/home/<you>/actinic-p1-manual/calibration-valid-2.json` — do not press
   Import. Gain stays 1.25/0.90/1.10, viewer unchanged. Screenshot →
   `screenshots/import002-path-change.png`.
5. Press **Import**. Gain = 0.80/1.30/0.70, Offset = -0.10/0.04/0.12.
   Screenshot → `screenshots/import002-after2.png`. `helper export A imp2`.
6. (undo granularity) Press Ctrl+Z once. Record exactly what happened to Gain,
   Offset, Source path, Import time, Content sha256: fully restored to the
   previous snapshot, partially, or not at all (host limitation — record it).
   Screenshot → `screenshots/import002-undo.png`.
7. Restore the canonical state: set the path back to
   `…/calibration-valid.json` and press Import (if undo already restored
   everything, just confirm the values). `helper export A canonical`.

## Phase 3 — Bad calibrations (~6 min)

For each of the three cases: set the path, press Import, verify an error is
shown (OFX message dialog and/or the `Status` param reads "Import failed: …"),
Gain/Offset and viewer are UNCHANGED, Resolve stays alive. Screenshot each
(include the error and the unchanged Gain fields in frame):

1. `…/calibration-malformed.json` → `screenshots/import003-malformed.png`,
   `helper export A bad-malformed`.
2. `…/calibration-wrong-version.json` → `screenshots/import003-wrong-version.png`,
   `helper export A bad-wrong-version`.
3. `/home/<you>/actinic-p1-manual/missing.json` (does not exist) →
   `screenshots/import003-nonexistent.png`, `helper export A bad-nonexistent`.

Record which presentation appeared (dialog / status param / both).

## Phase 4 — Analyze on A and C (~8 min)

1. Still A: press **Analyze**. Expected: `Analysis status` = "Analyze ok: 81920
   pixels" (81920 = 320x256) with no WARNING; `Analysis metadata` = bounds,
   imgRoD, clipRoD, scale, depth (Float32), components (RGBA), time; `Min/Max/
   Mean R/G/B` filled; `Pixel count` = 81920; `Non-finite pixels` = 0.
   Screenshot → `screenshots/analyze001-A.png`.
2. Record the twelve stat numbers (min/max/mean per channel), pixel count and
   non-finite count into results `VAL-ANALYZE-002.stats` exactly as shown
   (the validator compares them against offline computation).
3. Still C (EXR source): select C, press **Analyze**. Same expectation.
   Screenshot → `screenshots/analyze001-C.png`. `helper log-copy analyze001 300`.
4. (ANALYZE-003, session part) On A: move the playhead within A (scrub) —
   analysis params unchanged. Add a downstream node: right-click node 01 >
   Add Node > Add Serial (becomes node 02, AFTER the plugin) and change its
   gain/offset — output changes, analysis params unchanged. Screenshot →
   `screenshots/analyze003-downstream.png`.
5. Fill results: `VAL-ANALYZE-001` presses rows 1–2 (outcome + any WARNING),
   `VAL-ANALYZE-002` stats, `VAL-ANALYZE-003` (session part; the restart part
   lands in phase 14).

## Phase 5 — PERSIST-007: two independent instances (~7 min)

1. Still B: drag the plugin onto B's node 01. Set path to
   `/home/<you>/actinic-p1-manual/calibration-p7.json` (a copy of the valid
   file setup made) → Import. B: Gain 1.25/0.90/1.10.
2. Still A: set path to the SAME file `…/calibration-p7.json` → Import (values
   unchanged, path now identical on both instances).
3. Screenshots: `screenshots/persist007-before.png` (A panel),
   `screenshots/persist007-before-B.png` (B panel). `helper export A p7-before`,
   `helper export B p7-before`.
4. Overwrite the shared JSON:
   `cp ~/actinic-p1-manual/calibration-valid-2.json ~/actinic-p1-manual/calibration-p7.json`
5. On A ONLY: press Import. A: Gain 0.80/1.30/0.70. B: still 1.25/0.90/1.10.
6. Screenshots: `screenshots/persist007-after-A.png` (A),
   `screenshots/persist007-after-B.png` (B).
7. `helper export A p7-after`, `helper export B p7-after`,
   `helper log-copy persist007 300` (plugin log must show the Import line for
   A only).

## Phase 6 — PERSIST-003: copy grade (~7 min)

1. Select still A, press Ctrl+C (copy grade). Select still C, press Ctrl+V
   (paste grade). C's panel now shows A's snapshot: Gain 0.80/1.30/0.70,
   Source path `…/calibration-p7.json`. Screenshot →
   `screenshots/persist003-copy.png`. `helper export C p3`.
2. Edit the copy only: on C set path to `…/calibration-valid.json` → Import
   (values differ from C's current snapshot: 1.25/0.90/1.10). Screenshot →
   `screenshots/persist003-edited.png`.
3. `helper export C p3-edited`, `helper export A p3-unchanged` (A must be
   untouched by C's edit; compare its panel against
   `screenshots/persist007-after-A.png`).

## Phase 7 — PERSIST-004: shared node (~7 min)

1. Still A: right-click the Actinic node > **Make Shared Node** (menu label may
   differ slightly on your build — record what you used). Name it if prompted.
2. Still D: apply the shared node (right-click in D's node graph > shared
   nodes / Add Shared Node, or drag it from the shared nodes list — record the
   route). D's panel shows A's params (0.80/1.30/0.70, path `…/p7.json`).
   Screenshot → `screenshots/persist004-shared.png`.
3. Re-import a different fixture on the shared node: on A set path to
   `…/calibration-valid.json` → Import. BOTH A and D now show
   1.25/0.90/1.10. Screenshot → `screenshots/persist004-after-reimport.png`.
4. `helper export A p4-after`, `helper export D p4-after`.

## Phase 8 — PERSIST-005: PowerGrade (~5 min)

1. Still A: in the Gallery (top-right), press **Grab Still** (camera icon).
2. In the Gallery's album list create a PowerGrade album (right-click the album
   header > new PowerGrade album; label may differ — record it) and move/drag
   the grabbed still into it.
3. Select still G. Apply the PowerGrade still to G (drag it from the
   PowerGrade album onto G's node graph, or middle-click — record the method
   that worked). G's panel shows A's snapshot: 1.25/0.90/1.10, path
   `…/calibration-valid.json`. Screenshot →
   `screenshots/persist005-powergrade.png`.
4. `helper export G pg`.

## Phase 9 — Photo page (~8 min) — HOST-004

1. `helper photo-setup` — creates album `actinic-p1-manual` with the fixture
   photo and exports `frames/photo-base.tif` (before any plugin). If album
   creation is refused, create the album by hand in the Photo page from the
   media pool clip `still-main.tif` and run `helper photo-export base` instead
   (record it).
2. Open the Photo page (page ribbon). Find the photo (album
   `actinic-p1-manual`). Add the plugin to the photo's grade: open its node
   graph / effects list and drag **Actinic Develop Spike** onto a node
   (record the exact route that worked). If the Photo page refuses OFX
   effects entirely — that is the recorded outcome (Characterization);
   screenshot it and skip to step 5.
3. In the plugin controls: path `…/calibration-valid.json` → Import. Does the
   photo render the transform? Record everything odd.
4. Screenshots: `screenshots/host004-photo-page.png`,
   `screenshots/host004-photo-params.png`.
5. `helper photo-export plugin` → `frames/photo-plugin.tif`. If the helper's
   ExportFrame fails, export the photo from the Photo page GUI as 16-bit TIFF
   into `frames/photo-plugin.tif` and note the route.
6. `helper log-copy host004 200` → `logs/host004-plugin-log.txt`.

## Phase 10 — RENDER-001 3x export + RENDER-003 burst (~5 min)

1. Still E: right-click node 01 > Add Node > Add Serial (node 02). Drag the
   plugin onto **node 02** (node 01 stays empty as the future upstream node).
   Path `…/calibration-valid.json` → Import.
2. `helper export E render001 3` → `frames/render001-1/2/3.tif` (three exports
   of the same frame with the imported snapshot; they must be identical).
3. `helper log-copy render001 400` → `logs/render001-plugin-log.txt` (expect 3
   render lines, window == dstBounds == srcBounds, build id matches).
4. (RENDER-003 host observation) `helper burst` — exports all 7 stills, one
   render each. `helper log-copy render003-burst 500` →
   `logs/render003-burst-plugin-log.txt`. Optionally play the timeline in the
   viewer for ~10 s before the copy so playback renders are included. Record
   the distinct `tid` values you see in the notes (validator confirms).

## Phase 11 — RENDER-002: proxy / resolution scenarios (~9 min)

1. Proxy half: Playback menu > **Timeline Proxy Resolution > Half**.
   Screenshot → `screenshots/render002-proxy.png`. `helper export F
   proxy-half`, `helper export E proxy-half`. Press **Analyze** on E and
   record the outcome (metadata scale/bounds; any "WARNING: renderScale != 1"
   or "bounds smaller than source RoD" in Analysis status) in the presses list
   (row "proxy half").
2. Reset: Timeline Proxy Resolution > Full.
3. Optimized media: Playback > tick **Use Optimized Media If Available** →
   `helper export E optmedia-on` → untick. Record in notes (log lines are the
   evidence).
4. Timeline resolution: Project Settings (gear, bottom-right) > Master
   Settings > Timeline resolution > Custom **640 x 512**. Screenshot →
   `screenshots/render002-res640.png`. `helper export F res640`,
   `helper export E res640`. Press **Analyze** on E, record metadata
   (bounds/RoD at 640x512) in the presses list (row "timeline res 640x512").
5. Reset: Timeline resolution > Custom **320 x 256**.
6. `helper log-copy render002 600` → `logs/render002-plugin-log.txt`.

## Phase 12 — ANALYZE-004: fetched-image domain scenarios (~9 min)

All on still E (plugin on node 02, node 01 free upstream). After each scenario
press Analyze, record the stats + metadata into the matching `scenarios` row of
results `VAL-ANALYZE-004`, screenshot, then reset.

1. Baseline (no sizing, Full levels, unmanaged): press Analyze, record
   (`screenshots/analyze004-baseline.png`, scenario row "baseline").
2. Crop/zoom: Sizing palette > **Input Sizing** > Zoom = 2.000. Analyze →
   record (expect bounds-vs-RoD WARNING if the host crops) →
   `screenshots/analyze004-crop.png`. Reset Zoom = 1.000.
3. Flip: Input Sizing > tick **Flip**. Analyze → record →
   `screenshots/analyze004-flip.png`. Untick.
4. Upstream node: select node 01, Primaries palette > Offset Master wheel,
   drag until the readout shows about +0.10 (record the exact shown values).
   Analyze → record → `screenshots/analyze004-upstream.png`. Reset node 01
   (right-click > Reset Node Grade).
5. Data levels: Edit page, Media Pool > right-click `still-E.tif` > Clip
   Attributes > Data Level = **Video** (only E's copy is affected). Color
   page: Analyze → record → `screenshots/analyze004-video-levels.png`. Reset:
   Data Level = Full.
6. Color managed: Project Settings > Color Management > Color Science =
   **DaVinci YRGB Color Managed**. Analyze on E → record →
   `screenshots/analyze004-managed.png`. Set back to **DaVinci YRGB**.
7. Reset proof: `helper export F managed-reset`, then
   `uv run tools/phase1/frame_check.py docs/phase1/evidence/manual/frames/base-F.tif
   docs/phase1/evidence/manual/frames/F-managed-reset.tif` must PASS with 0
   levels. If not, STOP and record (project did not return to oracle state).

## Phase 13 — PERSIST-006: .drp export/import (scripted, ~5 min)

1. `helper drp-export` — writes `persist006/project.drp` +
   `persist006/drp-info.txt` (path, size, sha256).
2. `helper drp-import` — imports the .drp as project `…-import`, opens it,
   exports `frames/A-persist006.tif` and `frames/D-persist006.tif`.
3. In the imported project (now open): still A — verify the plugin panel shows
   the same params. Screenshot → `screenshots/persist006-imported-params.png`.
4. `helper open` — back to the manual project.

## Phase 14 — Restart 1 (~9 min) — PERSIST-001, PERSIST-002.1, post-restart Analyze

1. Before quitting: `helper export A prerestart`, `helper export C
   prerestart`. Screenshot A's panel →
   `screenshots/persist001-before-restart.png`.
2. Overwrite the imported JSON in place (PERSIST-002.1 edit):
   `cp ~/actinic-p1-manual/calibration-valid-2.json ~/actinic-p1-manual/calibration-valid.json`
   (the file now differs from every snapshot; nothing re-renders).
3. Save (Ctrl+S) and quit Resolve (Ctrl+Q). Verify the process is gone.
4. Relaunch Resolve, then `helper open` (loads the manual project).
5. Still A: verify Gain 1.25/0.90/1.10, Offset 0.02/-0.03/0.05, provenance
   (Source path, Import time, sha256) and analysis params all unchanged.
   Screenshots → `screenshots/persist001-after-restart.png`,
   `screenshots/persist002-after-overwrite.png`.
6. Still D (shared node): same params — the shared node survived the restart.
   Screenshot → `screenshots/persist004-after-restart.png`.
   `helper export D postrestart`.
7. `helper export A postrestart`, `helper export C postrestart`.
8. Press **Analyze** on A (the post-restart press for ANALYZE-001): record the
   outcome in the presses list (row "after restart"). Screenshot →
   `screenshots/analyze003-after-restart.png` (analysis params present and
   unchanged by the restart).

## Phase 15 — Restart 2: JSON moved (~6 min)

1. `mv ~/actinic-p1-manual/calibration-valid.json ~/actinic-p1-manual/calibration-valid-moved.json`
2. Quit, relaunch, `helper open`.
3. Still A: params unchanged; `Source path` still shows the ORIGINAL
   `…/calibration-valid.json`. Screenshot →
   `screenshots/persist002-after-move.png`. `helper export A p2-2`.

## Phase 16 — Restart 3: JSON deleted (~6 min)

1. `rm ~/actinic-p1-manual/calibration-valid-moved.json`
2. Quit, relaunch, `helper open`.
3. Still A: params unchanged, provenance still the original path. Screenshot →
   `screenshots/persist002-after-delete.png`. `helper export A p2-3`.
4. Press **Import** on A → must error (missing file) without altering any
   values. Screenshot → `screenshots/persist002-import-error.png`.

## Phase 17 — Finish (~6 min)

1. In results.yaml, replace every `PASTE_BUILD_ID` with the build id from step
   0.1 (find & replace). Fill the `run` block (resolve_build, started,
   finished, operator).
2. Fill every entry: status, timestamp, notes, evidence lists (add any extra
   screenshots you took), presses outcomes, stats, scenario observations.
   `fail` is a valid, honest status — record it with evidence.
3. Run the ingestion:
   `uv run tools/phase1/ingest_results.py` — fix every flag until it prints
   `RESULT: READY` (exit 0). It checks completeness, build ids against the
   installed .ofx, evidence files, and runs the ORACLE-001 frame checks on all
   pre-filled frame pairs.
4. Hand back: results.yaml, screenshots/, frames/, logs/, persist006/ are the
   protocol evidence. Do not commit fabricated entries; the orchestrator
   commits.

## Phase 18 — Contingency: HOST-002 fallback (ONLY if AddEffect was refused)

Skip unless the pre-run harness (`docs/phase1/evidence/host-harness-*/result.json`)
shows `addEffect.applied = false` AND a scripted retry is also refused. Then,
instead of the scripted attach, apply the plugin by hand and prove the default
render:

1. On still A drag the plugin onto node 01 (phase 1 covers this anyway).
2. With default params, `helper export A fallback` and
   `helper export F fallback-base`.
3. `uv run tools/phase1/frame_check.py docs/phase1/evidence/manual/frames/A-fallback-base.tif
   docs/phase1/evidence/manual/frames/A-fallback.tif` must PASS (pass-through).
4. Fill results `VAL-HOST-002`: `status: pass`, evidence = the two frames + the
   harness refusal record; note the AddEffect return value from the harness.
   Otherwise leave the entry `not_applicable` (AddEffect accepted by the
   pre-run harness).
