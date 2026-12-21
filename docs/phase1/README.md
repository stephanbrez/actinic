# Actinic Phase 1 — docs index

Phase 1 OFX host feasibility spike on DaVinci Resolve Studio 21.2.2 (Linux).
Scope: `missions/mission-001/mission.md`. This directory is the single entry
point for building, testing and validating the spike. The `Findings` section
below carries the per-exit-gate verdicts and host-behaviour matrix
(VAL-DOC-001).

## Layout

- `numeric-oracle.md` — binding numeric oracle: verified export format/bit
  depth, fixed project settings, tolerances, fixture hashes, self-test
  (VAL-ORACLE-001).
- `calibration-schema.md` — calibration JSON schema and core behaviour
  (implemented in `ofx/src/`, unit-tested in `ofx/tests/`).
- `evidence/` — build/test logs, harness result JSONs, exported frames,
  log excerpts, self-test reports, and the validation record
  (`evidence/validation/`). Each harness run writes
  `evidence/host-harness-<UTC stamp>/`.
- `manual-protocol.md` — the user-run GUI protocol (W3).

## Reproduce

Verified verbatim on 2026-12-19 (transcript:
`evidence/reproduce-<UTC stamp>.txt`). Prerequisites: Resolve Studio
21.2.2 at `/opt/resolve`, `uv` on PATH, no other Resolve instance running,
GUI session available on `DISPLAY=:0`. Never push; commits on branch
`implement-phase1` only.

### 1. Build, unit tests, install

```sh
cmake -S ofx -B ofx/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ofx/build
ctest --test-dir ofx/build --output-on-failure
ofx/install.sh
```

Details and the TSan build: `ofx/README.md`. Install writes to
`/usr/OFX/Plugins` (user-owned, no sudo).

### 2. Fixtures

```sh
uv run tools/phase1/make_fixtures.py
```

Idempotent: rewrites `fixtures/phase1/actinic-fixture-16bit.tif` and
`actinic-float.exr` only when they do not match `SHA256SUMS`. The harness
refuses to run when fixtures and `SHA256SUMS` disagree.

### 3. Automated host harness

```sh
uv run tools/phase1/host_harness.py
```

Launches Resolve headless first (`-nogui` — verified to work end to end on
this host; if the headless session fails, the harness falls back to GUI on
`DISPLAY=:0`), creates an `actinic-p1-harness-<stamp>` project with the
fixed oracle settings, imports the fixtures, probes the real ExportFrame
format per extension, exports stills with and without the plugin, checks
pass-through and identity with the frame oracle, records plugin-log thread
ids, and always Quits Resolve. Exit code 0 only on a full PASS. Results:
`docs/phase1/evidence/host-harness-<UTC stamp>/result.json` plus frames,
probes and log excerpts.

### 4. Frame check (numeric oracle)

```sh
uv run tools/phase1/frame_check.py \
    docs/phase1/evidence/host-harness-<stamp>/frames/base-0.tif \
    docs/phase1/evidence/host-harness-<stamp>/frames/plugin-0.tif
```

PASS at defaults is required (pass-through). With a calibration JSON the
expected frame is the documented transform of the no-plugin export; see
`numeric-oracle.md` §3 for tolerances.

### 5. Oracle self-test

```sh
uv run tools/phase1/frame_check.py --self-test
```

Must print five `[ok]` lines and `SELF-TEST PASS` before any harness result
is trusted (VAL-ORACLE-001; the fifth case detects a calibrated-pair scale
bias, VAL-ORACLE-002).

### 6. Offline fixture statistics

```sh
uv run tools/phase1/fixture_stats.py stats fixtures/phase1/actinic-fixture-16bit.tif
```

Per-region statistics and hypothesis comparisons (crop/flip/levels/gain)
for VAL-ANALYZE-002/004; see `numeric-oracle.md` §7.

## Evidence policy

- **`docs/phase1/evidence/` is local-only and not committed** (git-ignored):
  it holds desktop screenshots, plugin logs, exported frames and validator
  reports containing host-specific data. Paths cited below as `evidence/...`
  refer to that local directory. The tools still write there by default, so a
  fresh clone regenerates its own evidence when the harness/protocol is run.
- Every harness run is build-id bound: the run records the installed
  `.ofx` build id and requires the plugin log's build ids to match
  (VAL-HOST-005). Re-run the harness after any rebuild that changes the id.
- Honest negative host results are valid only as characterization with
  build-id-bound evidence; no results-file entries, screenshots or user
  observations may be fabricated by agents (manual GUI behaviour is proven
  by the user-run protocol, W3).
- Screenshot content is transcribed in
  `evidence/validation/orchestrator-screenshot-review.md` (orchestrator
  vision review, 2026-12-19); validators may also read images directly with
  vision queries (V2d).

## Manual protocol

`manual-protocol.md` is the user-run GUI protocol (≈2 h, two early-abort
checkpoints). It drives the helper
(`uv run tools/phase1/manual_helper.py --help`) which sets up the manual
project (`actinic-p1-manual-<stamp>`), exports frames, handles the .drp
round-trip and the photo album, and saves plugin-log excerpts. The user fills
`evidence/manual/results.yaml`; `uv run tools/phase1/ingest_results.py`
validates it (completeness, build ids vs the installed .ofx, evidence files,
ORACLE-001 frame checks) and prints per-assertion readiness. A committed
ingestion dry-run (synthetic input with a deliberate build-id mismatch and a
missing field) lives in `evidence/manual/ingest-dryrun-*.txt/json` and
`tools/phase1/ingest_selftest/`.

---

# Findings (VAL-DOC-001)

Compiled 2026-12-20 from the V1/V2 validation record. Every claim cites an
evidence path under `docs/phase1/evidence/` (local-only, not committed — see
Evidence policy) or names the project record. Verdict wording follows VAL-DOC-001's "verified" definitions
exactly. Validator cross-check basis: `evidence/validation/` (each `verdict`
file lists its fresh evidence; mirrors live in the project record under
`missions/mission-001/evidence/`).

## Host and version

- Phase 0 recorded **DaVinci Resolve Studio 21.2.0 build 6** (Linux x86_64,
  November 14, 2026; `docs/phase0/README.md` + `docs/phase0/evidence/resolve-host.txt`).
  Phase 1 ran on **DaVinci Resolve Studio 21.2.2 build 9** — the host
  self-reports `Running DaVinci Resolve Studio v21.2.2.0009 (Linux/Clang
  x86_64)` (`evidence/validation/V1-surface/host-001/resolve-log-session-excerpt.txt`),
  matching `evidence/manual/results.yaml` (`run.resolve_build: '21.2.2.9'`)
  and `evidence/resolve-smoke-20261218T224933Z/result.json`
  (`steps.resolve.version`). All Phase 1 GUI evidence is from this build.
- Tested plugin build id `actinic-p1-47f603bb+fd416069`; installed
  `/usr/OFX/Plugins/ActinicDevelopSpike.ofx.bundle/Contents/Linux-x86-64/ActinicDevelopSpike.ofx`
  sha256 `517111cd67118977…`, byte-identical to the build-tree artifact; a
  single build id appears on all 1897 lines of the live plugin log
  (`~/.local/share/actinic/phase1.log`; VAL-HOST-005 pass —
  `evidence/validation/V2-host005/verdict.md` incl. the V2e and V2i
  re-check appends; fresh re-parse
  `evidence/validation/V2i-analyze001/fresh-log-check.txt`).
- Resolve's own logs use local time (UTC−5 on this host); plugin-log
  timestamps are UTC (`evidence/validation/V2f-import-analyze/verdict.md`, Setup).

## Host-behaviour matrix

| Area | Observed on Resolve Studio 21.2.2 b9 | Evidence |
|---|---|---|
| fetchImage — Color page (timeline stills) | `changedParam` (UserEdited) fetch succeeded on all 12 Color-page Analyze presses (stills A/C/E plus ANALYZE-004 scenarios), incl. one press after a Resolve restart (2026-12-20T03:18:38Z, first press of the new process); every ok line reports full source bounds 320x256 at scale 1, 81920 px, Float RGBA | `evidence/validation/V2f-import-analyze/verdict.md` (ANALYZE-001), `evidence/validation/V2h-analyze001/verdict.md`, `evidence/validation/V2i-analyze001/fresh-log-check.txt` |
| fetchImage — Photo page (album photo) | works: `inst-7 analyze ok` 2026-12-20T14:13:52Z, time=0, bounds=imgRoD=clipRoD 320x256, scale 1, Float RGBA, 81920 px | `evidence/validation/V2h-analyze001/verdict.md`; `evidence/manual/results.yaml` (ANALYZE-001 Photo row); `evidence/manual/logs/analyze001-photo-plugin-log.txt` |
| fetchImage — render path | no fetch from render: render reads params only; the only action overrides are `changedParam` and `render` (no RoD/RoI/isIdentity/clipPreferences/sequence overrides) | `evidence/validation/V2f-import-analyze/verdict.md` (ANALYZE-003 source review, `ofx/src/actinic_plugin.cpp:122,145`) |
| File browser | none: the calibration path is a plain editable text field (`eStringTypeFilePath`, `actinic_plugin.cpp:426`); typed/pasted absolute path accepted; path received intact incl. spaces and non-ASCII (`…/path with spaces/kalibrierung-ä.json`) | `import001-path-typed.png` via `evidence/validation/orchestrator-screenshot-review.md`; `evidence/validation/V2f-import-analyze/verdict.md` (IMPORT-001); `evidence/manual/logs/import001-unicode-plugin-log.txt` |
| Persistence — save + restart | params, provenance and stats identical after quit + relaunch; restart sessions log zero import events (snapshot restored from the save, not a re-read) | `evidence/validation/V2e-persist/verdict.md` (PERSIST-001) |
| Persistence — source JSON edit / move / delete | overwrite in place, move and delete never silently re-read: snapshot + provenance + renders unchanged; Import with a missing file rejects and leaves the snapshot untouched | `evidence/validation/V2e-persist/verdict.md` (PERSIST-002) |
| Persistence — copied grade | grade copy/paste carries snapshot + provenance to the target clip; re-import on the copy leaves the original clip unchanged | `evidence/validation/V2e-persist/verdict.md` (PERSIST-003) |
| Persistence — shared nodes | snapshot persists on the shared node across restart; after a save, shared nodes auto-lock and **Import on a locked shared node is silently ignored** (no plugin event); after unlock + wiring, an Import on A ripples to D | `evidence/validation/V2e-persist/verdict.md` (PERSIST-004, incl. re-check); `evidence/manual/results.yaml` (PERSIST-004 note) |
| Persistence — PowerGrade | a PowerGrade still carries the plugin node + snapshot; applying it reproduces the source render bit-exactly | `evidence/validation/V2e-persist/verdict.md` (PERSIST-005) |
| Persistence — project export/import (.drp) | exported/imported project reproduces params, provenance and frames with zero import events (params from the .drp) | `evidence/validation/V2e-persist/verdict.md` (PERSIST-006) |
| Import scope | Import acts per instance only: importing on A leaves B (same JSON path in its own instance) unchanged | `evidence/validation/V2e-persist/verdict.md` (PERSIST-007) |
| Undo atomicity | an import writes all 11 params in one edit block (import start→ok span 1–2 ms); host undo restores snapshot + provenance together in one action (the path field is intentionally not reverted — host behaviour); undo events are ignored by the plugin | `evidence/validation/V2f-import-analyze/verdict.md` (IMPORT-002); `import002-undo.png` via orchestrator review item 3 |
| Render window / scale | Resolve never sent a sub-window render in the whole session (0 of 1356 render lines; window == clippedWindow == dstBounds everywhere); non-full renders are viewer thumbnails at x scale 0.2875–0.90 (y 0.1797–0.6328), still full bounds. Plugin declares `SupportsTiles(false)` (`actinic_plugin.cpp:381/412/415`) | `evidence/validation/V2g-render001/verdict.md`; live-log census (project record `missions/mission-001/evidence/v3-doc-audit/live-log-census.json`) |
| Proxy / playback resolution / timeline resolution | proxy half + optimized media and off: no scaled or reduced render reached the plugin and exports were unchanged; timeline 640x512: the plugin renders 640x512 at scale 2.0, but the Analyze fetch still received the source RoD 320x256 at scale 1; the `analysisStatus` warnings (scale != 1, bounds < source RoD; `actinic_plugin.cpp:261,265`) never fired | `evidence/validation/V2g-render002/verdict.md` |
| Concurrency observed | repeated full-resolution exports bit-identical (3x); within every session all render calls carry a single tid — no overlapping host render calls observed (findings session pid 1586129: all 1031 render lines on tid 1586284; the other two tids in the RENDER-003 note never appear on a render line); concurrent renders and sub-window stitching are covered by `test_render_core` (8-thread concurrent renders bit-identical, stitched == full); the render path touches only an atomic log-probe flag; plugin declares `eRenderFullySafe` (`actinic_plugin.cpp:383`); TSan clean pre-run | `evidence/manual/results.yaml` (RENDER-003 note); `evidence/validation/V1-surface/render-003/host-observation-summary.json`; `evidence/validation/V1-surface/render-003/render-path-review.md`; live-log census (project record `missions/mission-001/evidence/v3-doc-audit/live-log-census.json`); `evidence/validation/V2g-render001/verdict.md` |
| Photo page | plugin is listed in the Photo-page Effects library (category "Actinic") and is applied by dragging onto the album photo; the Photo page has no node graph (user re-check — effects are applied from the Effects library onto the album photo and edited in Inspector > Effects: Resolve manual `/opt/resolve/docs/DaVinci_Resolve_Manual.pdf` Ch.30 "Photo Effects", pp. 618–623; project record AGENTS.md HOST-004, commit `0f17119`); params live in Inspector > Effects > Open FX; Import and Analyze work there; renders bind to the photo's instance | `evidence/validation/V2d-host004/verdict.md`; `evidence/validation/V2h-analyze001/verdict.md`; AGENTS.md HOST-004 record (commit `0f17119`); Resolve manual Ch.30 |
| Fetched-domain classification | whole-frame stats per scenario (ANALYZE-004): baseline = source identity (pre); Input Sizing zoom 2.0 = **post-sizing** (fetched image includes the sizing but is still 320x256); upstream node offset = **post-upstream** (included, uniform +0.000733); data levels Video = **post-levels** (Video→Full applied before the fetch); DaVinci color management = **pre/identity** (management did not alter the fetched data); flip = not classifiable from whole-frame stats (permutation-invariant; sub-level residual suggests post) | `evidence/validation/V2f-import-analyze/verdict.md` (ANALYZE-004 table); `evidence/validation/orchestrator-screenshot-review.md` |
| Error UX | import failures surface Resolve's generic "Open FX Error" dialog only; the specific reason appears in the plugin's Status param and the plugin log | `evidence/validation/V2f-import-analyze/verdict.md` (IMPORT-003); orchestrator review item 1 |

## Exit-gate verdicts

All three Phase 1 exit-gate items (development plan §8 Phase 1) are
**verified** under the VAL-DOC-001 definitions. No fallback was activated.

### 1. File import — VERIFIED

Definition: verified only if VAL-IMPORT-001/002/003 pass. All three pass.

- **VAL-IMPORT-001 pass** — presentation and path handling determined: no
  host browse dialog (plain text field); typed absolute path accepted
  (import ok lines carry the exact path); spaces/unicode path re-check
  2026-12-20T03:20:42Z import ok, path received intact, content sha256
  matches the source file. `evidence/validation/V2f-import-analyze/verdict.md`
  (IMPORT-001); `evidence/manual/results.yaml` (IMPORT-001 recheck row);
  `evidence/manual/logs/import001-unicode-plugin-log.txt`.
- **VAL-IMPORT-002 pass** — import is one atomic edit block (11 param writes
  in one burst); snapshot + provenance visible in the UI; path-field change
  alone is a no-op; undo restores snapshot + provenance together; exported
  frames match the documented transform (fixed oracle 1.04/1.08/1.04 levels
  ≤ 1.5; plugin-truth recompute exact 0.00 — V5-oracle §2 / V2-scrutiny
  REPORT IMPORT-002 row).
  `evidence/validation/V2f-import-analyze/verdict.md` (IMPORT-002: atomic
  edit block, undo); `evidence/validation/V5-oracle/README.md` §2 (exact
  0.000 levels on 14 clean pairs); `evidence/validation/V2-scrutiny/REPORT.md`
  (IMPORT-002 row).
- **VAL-IMPORT-003 pass** — malformed / wrong schema version / missing file
  all rejected with exact reasons (log + Status param), generic host dialog
  shown, snapshot and output unchanged, no crash.
  `evidence/validation/V2f-import-analyze/verdict.md` (IMPORT-003).
- **Alternates / fallback:** not required — no import leg failed. The
  contract's alternate mechanisms (typed path, scripting-applied DRX,
  generated LUT/DCTL) were contingency options only; the typed path is the
  actual mechanism and verified. The scripted-add fallback (HOST-002) is
  `not_applicable`: the automated harness applied the effect via
  `TimelineItem.AddEffect` (`evidence/validation/V1-surface/` host-002;
  `evidence/manual/results.yaml` HOST-002 row).

### 2. Persistent snapshot — VERIFIED

Definition: verified only if VAL-PERSIST-001, -002 and -007 pass, with
-003..-006 results listed. All pass (`evidence/validation/V2e-persist/verdict.md`,
fresh re-validation; per-target scope per contract):

| Target | Verdict | Result (one line) |
|---|---|---|
| VAL-PERSIST-001 (save + restart) | pass (Strict) | A and C prerestart/postrestart frames bit-identical; params/provenance/stats identical; zero import events in the restart sessions |
| VAL-PERSIST-002 (edit/move/delete source JSON) | pass (Strict) | no silent re-read in any case; renders unchanged; missing-file Import rejects and keeps the snapshot |
| VAL-PERSIST-003 (copied grade) | pass (Characterization) | copy carries snapshot; re-import on the copy leaves the original unchanged |
| VAL-PERSIST-004 (shared node) | pass (Characterization) | re-import on A ripples to D after unlock + wiring; locked shared node silently ignores Import (host); D-p4-after = T_valid max 1.04 levels |
| VAL-PERSIST-005 (PowerGrade) | pass (Characterization) | PowerGrade still carries plugin node + snapshot; G-pg reproduces A's render bit-exactly |
| VAL-PERSIST-006 (project export/import) | pass (Characterization) | .drp import reproduces params, provenance and frames with zero import events |
| VAL-PERSIST-007 (per-instance import) | pass (Strict) | Import on A only: A's params and frame change (50,217 px differ), B bit-identical |

### 3. Analysis access — VERIFIED

Definition: verified only if fetch succeeded in every one of ≥5 Analyze
presses across ≥2 stills on the Color page incl. after restart, bounds equal
the fixture dims at renderScale 1, and VAL-ANALYZE-002 passed.

- 12 Color-page presses across stills A, C and E (≥5 presses, ≥2 stills),
  **every fetch succeeded** (13 `analyze start`/`analyze ok` pairs in the
  live log, 0 failures, incl. the Photo-page press), incl. the after-restart
  press 2026-12-20T03:18:38Z (`evidence/validation/V2f-import-analyze/verdict.md`
  ANALYZE-001; `evidence/validation/V2i-analyze001/fresh-log-check.txt`;
  `evidence/manual/logs/analyze001-restart-plugin-log.txt`).
- Bounds equal the fixture dims at renderScale 1 on every ok line:
  bounds/imgRoD/clipRoD [0,0,320,256], scale [1.0,1.0], pixels 81920 =
  320x256 (fixture verified 320x256; V2h binding-check; fresh log re-parse
  in V2i).
- **VAL-ANALYZE-002 pass** — recorded in-Resolve stats vs independent
  offline recompute: means exact at 6 dp, worst |Δ| 0.0094 levels (≪ the
  0.5-level tolerance); EXR cross-check for still C.
  `evidence/validation/V2f-import-analyze/verdict.md` (ANALYZE-002).
- **Photo page, reported separately:** one press, ok — inst-7
  2026-12-20T14:13:52Z, time=0, full bounds 320x256 at scale 1, 81920 px,
  no fabricated stats (fetch-null path writes no stats params).
  `evidence/validation/V2h-analyze001/verdict.md`.
- **Fallback:** not required. The contract's retained path for a failed
  analysis access (offline stats tool → calibration JSON → Import) was
  never activated; Import + render from the imported snapshot is the
  working path that the verified analysis extends.

## Validation record

- **Pre-run (V1)** — 13 targets audited on a fresh clone at `47f603bb`
  (build id == installed .ofx; ctest 6/6 incl. TSan 0 reports;
  install/uninstall idempotence; harness PASS headless; oracle self-test +
  independent fault injections): 12 pass, VAL-HOST-005 fail (unverifiable)
  on the param-screenshot leg, resolved by the same-run `analyze001-A.png`
  carry per the 2026-12-19 user decision — final verdict pass
  (`evidence/validation/V1-surface/`; `evidence/validation/V2-host005/verdict.md`).
- **Post-run (V2 scrutiny + re-checks)** — 18 GUI targets. V2 found 2 fails;
  both were re-checked and resolved on 2026-12-20: IMPORT-001 (spaces/unicode
  path: import ok 03:20:42Z, path intact) and ANALYZE-001 (after-restart
  press ok 03:18:38Z; Photo-page press ok 14:13:52Z). Final state:
  HOST-003/004, IMPORT-001/002/003, ANALYZE-001/002/003/004,
  PERSIST-001..007, RENDER-001/002/003 **pass**; HOST-002 **not_applicable**
  (scripted AddEffect worked pre-run). Sources:
  `evidence/validation/V2-scrutiny/REPORT.md`, `V2f-import-analyze/`,
  `V2d-host004/`, `V2e-persist/`, `V2g-render001/`, `V2g-render002/`,
  `V2h-analyze001/` (+`V2i-analyze001/`), `evidence/manual/results.yaml`
  (all 21 assertions pass or not_applicable; per-entry `timestamp` fields
  intentionally empty per user decision 2026-12-19; the `run.finished`
  field is stale — contradicted by log activity, flagged in
  `evidence/validation/V2-scrutiny/REPORT.md`).
- **Numeric oracle** — ORACLE-001 sealed pre-run; post-run the oracle tool's
  BASE decode was found defective (code/65535 instead of the export level
  grid) and fixed without touching tolerances (VAL-ORACLE-002, commit
  `f4fbe18`). Plugin math reproduces exports exactly (0.00 levels) on 14
  clean pairs incl. the EXR source and both clamp classes; base-C is exact
  vs the EXR source and ≤1 level on 818 px (~1.0% of pixels; 820 channel
  values = 0.334%) vs the 16-bit TIFF fixture (cross-source fixture-storage
  class). `evidence/validation/V5-oracle/README.md`; `numeric-oracle.md` §3/§4.
- **Ingestion** — fresh post-fix run: 24/29 frame checks pass; the 5 fails
  are exactly the documented contaminated A-derived frames (A-p7-after,
  A-p3-unchanged, A-p4-after, G-pg, A-persist006; V5-oracle §4); NOT READY
  is due to the user-waived empty timestamps AND those 5 contaminated frame
  checks (`evidence/validation/V5-oracle/README.md` §4; ingest output:
  0/21 assertions ready, 21 timestamp flags + 5 frame FAILs).
- **Findings audit** — this report was audited claim-by-claim by V3-doc
  (failed on 4 citation/wording defects) and re-audited after the fixes by
  V3b-doc (passed): `evidence/validation/V3b-doc/verdict.md`.

## Protocol lessons

Gaps found while running the manual protocol, with cause classification
(plugin / host / operator / protocol-wording). None of the wording/operator
items is a plugin or host failure:

- **Photo-page route:** the protocol's route was wrong; the working route is
  Effects library → Actinic → drag onto the album photo (no node graph on
  the Photo page — effects apply from the Effects library onto the album
  photo and are edited in Inspector > Effects: Resolve manual
  `/opt/resolve/docs/DaVinci_Resolve_Manual.pdf` Ch.30 "Photo Effects",
  pp. 618–623; user re-check: project record AGENTS.md HOST-004, commit
  `0f17119`). Cause: protocol wording (HOST-004 re-check;
  `evidence/validation/V2d-host004/verdict.md`).
- **Shared nodes:** the protocol never said to wire the shared node into
  D's node chain, and shared nodes auto-lock on save — Import on the locked
  node was silently ignored (host behaviour) until unlock + wiring (PERSIST-004
  re-check; `evidence/validation/V2e-persist/verdict.md`).
- **No node-reset step:** still A kept an unreset Offset-25 user grade from
  21:53Z; all A-derived frames from 21:59Z are unusable for transform checks
  and are judged via logs/bit-identity (plugin math proven exact on clean
  B/C/E/photo). Cause: protocol gap (`evidence/validation/V2-scrutiny/REPORT.md`,
  "Node-02 contamination"; `evidence/validation/V2e-persist/verdict.md`).
- **No Photo-page Analyze step** (ANALYZE-001 leg uncovered until the
  2026-12-20 re-check). Cause: protocol coverage gap (`evidence/validation/V2f-import-analyze/verdict.md` finding; `evidence/validation/V2h-analyze001/verdict.md`).
- **No spaces/unicode path case** (IMPORT-001 sub-aspect; added by the
  re-check). Cause: protocol coverage gap (`evidence/validation/V2f-import-analyze/verdict.md`).
- **Press rows must cite log timestamps:** the "after restart (R1)" row was
  an operator mis-record (the press on the locked node never reached the
  plugin); the real after-restart press is log-corroborated. Cause: operator
  (`evidence/validation/V2f-import-analyze/verdict.md`; `evidence/validation/V2e-persist/verdict.md`).
- **ANALYZE-004 crop note** ("no value changes") contradicted by its own
  screenshot — screenshot + plugin log beat the note. Cause: operator
  (`evidence/validation/V2f-import-analyze/verdict.md`; `evidence/validation/orchestrator-screenshot-review.md` item 4).
- **"Proxy" menu:** the exercised option is playback resolution, not proxy
  rendering; Quarter was only exercised in the final re-check. Cause: protocol wording
  (`evidence/validation/V2g-render002/verdict.md`).

## Open items and caveats

- E-render001 / E-proxy-half / E-res640 frames carry the valid.json
  transform with **no logged import on their instance** (inst-9); provenance
  is open (plausibly a grade copy or host param restore on instance
  recreation). The frames are numerically proven equal to
  T_valid(base-E), so no verdict depends on it (`evidence/validation/V2g-render001/verdict.md`;
  `evidence/validation/V2g-render002/verdict.md`; `evidence/validation/V5-oracle/README.md` §8 F3).
- Playback resolution Quarter — exercised in a final re-check (2026-12-20):
  exports correct (F/E-proxy-quarter 1.04 levels ≤ 1.5; base-F identity
  0.0); the host supplied render scale 1 to viewer/Analyze/export renders on
  this 320x256 timeline (no 0.25 render observed) (`evidence/final-recheck/README.md`).
- Restart of the wired + unlocked PERSIST-004 shared node — exercised in the
  final re-check: after a fresh Resolve start (pid 3762064) still D renders
  the shared snapshot, bit-identical to the pre-restart D-p4-after
  (sha 20e8db76…, 1.04 levels vs T_valid) (`evidence/final-recheck/README.md`).
- The Photo-page render time (time=0 vs time=86400) is not a cross-session
  invariant; each session is internally consistent (`evidence/validation/V2h-analyze001/verdict.md` observation).
- Regression entries `missions/mission-001/regressions/VAL-IMPORT-001.md`
  and `missions/mission-001/regressions/VAL-ANALYZE-001.md` (project record) are **resolved** by the
  2026-12-20 re-checks above.
