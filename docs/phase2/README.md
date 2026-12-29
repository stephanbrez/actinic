# Actinic Develop — Phase 2 (core negative conversion OFX)

Phase 2 turns the Phase 1 spike into **Actinic Develop** (`org.actinic.Develop`): a CPU
OFX that reproduces pinned NegPy's normalization stage (pin
`95003af8f82a1f9e2fc284b3456f0b4cbff2e667`) with fixed manual or imported calibration.
Numerical behavior, host validation and limitations are documented here; the deferred
scope register (decision 8) lives in `docs/actinic-development-plan-v5.md` §8. See also
[density-interface.md](density-interface.md), [calibration-schema.md](calibration-schema.md)
and [drp-template-protocol.md](drp-template-protocol.md).

## 1. Components

- `ofx/negpy_ffi/` — Rust C-ABI staticlib over the pinned `negpy_core` kernels
  (`log_density_open`, `unmix_log`, `normalize_log_image`); committed `Cargo.lock`,
  `rust-toolchain.toml` (channel 1.99). GPL-3.0-only static link, development only.
- `ofx/src/normalize.{hpp,cpp}` — pure C++ port of the NegPy Python orchestration
  (stage order, bounds resolution, trims, crosstalk matrix resolution), NegPy
  file:line citations in comments; `actinic_core` stays OFX-free, the OFX wrapper is thin.
- `ofx/src/` plugin — bundle `ActinicDevelop.ofx.bundle`, build id
  `actinic-p2-<git sha8>+<sha256-8 of ofx/src>` folded from `git rev-parse HEAD`.
- `tools/phase2/` — golden capture/check, parity runners, host harness and template tools.
- `fixtures/phase2/` — committed synthetic goldens (25 cases / 100 arrays), crosstalk
  table source, calibration JSONs, host fixture + expected values. Real-scan goldens are
  local-only under `cache/phase2-real-goldens/` (8 cases from 4 user scans; gitignored).
- `docs/phase2/evidence/` — local-only (gitignored) worker/validator run evidence.

## 2. Environment and prerequisites

```sh
python3 tools/phase0/fetch.py                                        # only when cache/phase0 is missing
git -C cache/phase0/negpy rev-parse HEAD                             # must print 95003af8f82a1f9e2fc284b3456f0b4cbff2e667
git -C cache/phase0/negpy status --porcelain --untracked-files=no    # must be empty
uv sync --project cache/phase0/negpy --locked --group dev            # pinned NegPy venv
```

NegPy-side tools run on the pinned venv (`cache/phase0/negpy/.venv/bin/python`) with
`NEGPY_USER_DIR=<scratch dir>`; stdlib-only helpers may run under `uv run`. Rust needs
toolchain 1.99 (no rustup default; resolved by `ofx/negpy_ffi/rust-toolchain.toml`).

## 3. Build and unit tests

```sh
cmake -S ofx -B ofx/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ofx/build
ctest --test-dir ofx/build --output-on-failure
( cd ofx/negpy_ffi && cargo test --locked )
cmake -S ofx -B ofx/build-tsan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DACTINIC_TSAN=ON
cmake --build ofx/build-tsan
ctest --test-dir ofx/build-tsan --output-on-failure
```

The configure/build step compiles the Rust wrapper (`ofx/negpy_ffi`) through a plain
cargo custom command into the build dir and links it into `actinic_core`, the plugin
and all tests — no manual step beyond the prerequisites in §2.

Measured 2026-12-29 at HEAD `40b6210` from fresh empty build dirs
(`docs/phase2/evidence/W-DOC/build-all.log`): build id `actinic-p2-40b62100+1ced85f6`;
Release ctest 13/13; `cargo test` 9/9; TSan ctest 13/13 with zero TSan reports (the
scoped suppression file `ofx/tests/tsan-negpy-ffi.supp` covers uninstrumented
rayon/crossbeam internals; it matches any report whose stack contains a
`rayon_core`/`crossbeam` frame, so it would also hide a race in code running on a
rayon worker. Rust code is TSan-uninstrumented anyway, so Rust-internal races are not
detectable here; races between C++ threads in C++ code are not suppressed, since no
C++ code runs on rayon threads).

## 4. Offline parity vs pinned NegPy

Tolerance declaration, fixed before testing: abs 1e-6 + rel 1e-6 for arrays, abs 1e-7
for resolved bounds, abs 1e-12 for the f64 crosstalk resolution; bit-exact equality is
expected where the Rust kernels are reused. Every measured error below is 0.0.

### 4.1 Golden capture/check

```sh
NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python tools/phase2/reference.py cache/phase0/negpy fixtures/phase2 --capture   # maintainer mode; rewrites fixtures/phase2
NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python tools/phase2/reference.py cache/phase0/negpy fixtures/phase2 --check
NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python tools/phase2/reference.py cache/phase0/negpy cache/phase2-real-goldens --scans cache/phase2-scans --check
NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python tools/phase0/reference.py cache/phase0/negpy fixtures/phase0 --check     # Phase 0 regression
```

Capture is an explicit maintainer mode and is never part of verification; `--check`
never writes and refuses a different NegPy revision or a dirty tracked tree. Measured
2026-12-29 (`docs/phase2/evidence/W-DOC/offline-checks.log`): synthetic 25 cases /
100 keys max_error 0.0; real-scan 4 scans / 8 cases / 32 keys max_error 0.0; Phase 0
check passes. Capture reproduction: fresh `--capture` into scratch directories
reproduced the committed goldens exactly — 100 synthetic and 32 real arrays
byte-identical, `index.json` identical (`W-DOC/capture-compare.log`; the first compare
line flagged `edge_values_input` only because `np.array_equal` treats NaN as unequal
to itself — see the note appended in that log). Committed fixtures were not touched.

### 4.2 Parity runners

```sh
ofx/build/actinic_port_diff fixtures/phase2 --report <synthetic-report.json>
ofx/build/actinic_port_diff cache/phase2-real-goldens --report <real-report.json>
NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python tools/phase2/matrix_sweep.py cache/phase0/negpy ofx/build/actinic_port_diff --report <sweep-report.json>
```

Measured 2026-12-29 (`W-DOC/port-diff-synthetic.json`, `port-diff-real.json`,
`matrix-sweep.json`): 25/25 synthetic and 8/8 real-scan cases pass every stage
(open log, unmixed log, normalized), the resolved pre-trim/final bounds and the
effective crosstalk matrix, at max = p99 error 0.0; the matrix sweep passes 184/184
comparisons (23 profiles × {Color Negative, B&W Negative} × strengths {0, 0.25, 0.5,
1.0}) at max 0.0.

### 4.3 JSON cross runner, diagnostics and crosstalk table

```sh
uv run tools/phase2/convert_goldens.py fixtures/phase2 --check
ofx/build/actinic_cross_check fixtures/phase2 --report <cross-report.json>
NEGPY_USER_DIR=<scratch> cache/phase0/negpy/.venv/bin/python tools/phase2/diagnostics.py cache/phase0/negpy fixtures/phase2 --check
uv run tools/phase2/gen_crosstalk_table.py fixtures/phase2/crosstalk.json ofx/src/crosstalk_table.gen.h --check
```

Measured 2026-12-29: the converter reproduces all 25 committed calibration JSONs;
`actinic_cross_check` feeds each JSON through the real import parser → param mapping →
render path and matches the NegPy goldens bit-exactly (25/25, max 0.0), including the
handwritten bounds case from calibration-schema.md (T = 10^floor → 0, T = 10^ceil → 1);
the floors/ceils swap mutation is caught (`test_cross_check_mutation`); the Analyze
diagnostics clip-fraction goldens match pinned NegPy; the bundled crosstalk table
regenerates identically from `crosstalk.json`.

## 5. Host validation (Resolve Studio 21.2.2 b9, Linux)

**Mode.** `-nogui` does not connect on this host (120 s timeouts in every session; each
failed attempt leaves an orphan `resolve -reportCrash` process, safe to `pkill -KILL`).
All host tools therefore run in GUI mode with `--skip-headless`; the runs are fully
scripted with no user interaction. This is the AGENTS.md-sanctioned fallback, not a
deviation.

**Build-id binding.** `host_harness.py` fails (exit 1) unless installed == built ==
plugin-log build id. The host-validated bundle is `actinic-p2-2790104d+bdd3c2cd`,
installed at `/usr/OFX/Plugins` and unchanged since. Since `2790104d` the plugin
sources changed only in comments (commit `703a5e9`; verified by comparing
comment-stripped preprocessor output of every changed C/C++ file), so the installed
bundle is behaviorally identical to the current source; a rebuild still yields a new
build id.
Because the build id folds in HEAD, any later commit yields a different id on rebuild:
after a rebuild the harness requires `ofx/install.sh`, and `verify_template.py` then
refuses the template (exit 2) until it is re-exported from the calibrated DB project
with `uv run tools/phase2/drp_template_helper.py re-export` (scripted, no GUI step) —
the template staleness protocol of drp-template-protocol.md. See §11 for the full
regression procedure.

### 5.1 Load / pass-through (VAL-HOST-001)

```sh
uv run tools/phase2/host_harness.py --skip-headless        # exit 0 pass, 1 fail
```

Validated run: `docs/phase2/evidence/host-harness-20261222T015228Z/` (and
`host-harness-20261221T215440Z/`): installed==built==log `actinic-p2-2790104d+bdd3c2cd`,
plugin found under Open FX/Actinic/Actinic Develop, uncalibrated pass-through 0.0
levels with sha-identical exports, 5 render log lines carrying paramSchema 1 /
calibrated false / provSha none.

### 5.2 Calibrated runs (VAL-HOST-002/003/004/006)

```sh
uv run tools/phase2/verify_template.py cache/phase2-host/template.drp   # offline staleness check; 0 verified, 2 refusal
uv run tools/phase2/host_calibrated.py --out <dir>                      # 3 GUI Resolve sessions (always GUI mode)
uv run tools/phase2/host_calibrated.py --check-only --out <dir>         # offline preflight incl. stale-refusal demos
```

Exit codes of the current harness (aligned 2026-12-28): **0** all four targets pass;
**1** any target failed; **2** preflight refusal (stale template / fixture / expected
mismatch); **3** blocked — after the alignment only VAL-HOST-006 can block (color
science cannot be switched by script).

Validated runs: `docs/phase2/evidence/host-calibrated-final/` (3 scripted GUI sessions;
result.json records VAL-HOST-002/004/006 pass — its VAL-HOST-003 field says "blocked"
because the run predates the 2026-12-28 amendment, see below),
`docs/phase2/evidence/validator-HOST-B-20261228/` (fresh 3-session rerun plus an
independent TIFF decode and a fresh NegPy recompute that reuses no harness code), and
the scrutiny audit `VAL-SCRUTINY-HOST-B/` (mission evidence; Resolve not launched).
Measured: no-plugin identity 0.0 levels; calibrated patch interiors max
0.5061 / 0.4866 / 0.4735 levels at native/2×/0.5× (tolerance ≤ 1.0 level); out-of-range
patches export exactly 0/1023; input-quantization error budget 0.170655 ≤ 0.25 levels;
3 repeats byte-identical (sha256 `53581e9b…`); calibration persists through project
re-import with the source JSON absent (byte-identical export); managed-mode
characterization: calibrated patch delta up to 524 levels and no-plugin managed export
109 levels from the fixture — managed projects do not transport density (VAL-HOST-006
finding).

**VAL-HOST-003 amendment (2026-12-28, decision 12).** Resolve 21.2.2 b9 never sends
render scale ≠ 1 on this host: native/2×/0.5× resolution changes alter only the render
window, and superScale = 2 and the timeline proxy settings had no effect. Observing
scale ≠ 1 is therefore **not required**; the recorded scale/window values are
characterization, and render-scale invariance is proven offline by VAL-PORT-007.
`tools/phase2/host_calibrated.py` was aligned (df0ee9f): VAL-HOST-003 passes on the
repeats + resolution + patch evidence regardless of the observed scale, and exit 3 is
reserved for VAL-HOST-006. The recorded `host-calibrated-final/result.json` verdict
field predates that alignment; the corrected verdict is evidenced by
`docs/phase2/evidence/host-calibrated-003-verdict/` (synthetic `assemble()` cases and
an offline recompute of the recorded run: 003 blocked → pass, 002/004/006 unchanged)
and by `VAL-SCRUTINY-HOST-B/`.

### 5.3 Template protocol (VAL-HOST-005)

One-time user GUI step (done, ratified): `uv run tools/phase2/drp_template_helper.py
create`, the user presses Import in Resolve, and the project is exported; after the
2026-12-28 two-session-export fix the template was re-exported from the user's
calibrated DB project (`uv run tools/phase2/drp_template_helper.py re-export`) and
user-ratified — no GUI automation. Verify command (offline):
`uv run tools/phase2/verify_template.py cache/phase2-host/template.drp` records the
.drp sha256, plugin build id, param-schema version, calibration sha256 and fixture
sha256, and refuses stale templates (exit 2); helper dry-run:
`uv run tools/phase2/drp_template_helper.py dry-run`. Current template binding:
drp sha256 `0575b2d2…`, build id `actinic-p2-2790104d+bdd3c2cd`, paramSchema 1,
calibration sha256 `1adbc539…`, fixture sha256 `89d08952…` (verified 2026-12-29,
`W-DOC/verify-template.log`). Evidence: `docs/phase2/evidence/drp-template-20261221T220600Z/`,
`VAL-HOST-005/` (mission evidence), `validator-HOST-B-20261228/verify_template-fresh.log`,
and the stale-refusal demonstrations in `host-calibrated-final/` and
`host-calibrated-003-verdict/`.

**HOST-A tool defects (2026-12-28).** After G-HOSTA sealed VAL-HOST-005 on the pre-fix
tools, W-HOST-B found and fixed two defects in c8b1831: the same-session `.drp` export
lost the OFX param blob (fixed: two-session create + `re-export`), and
`host_expected.py` passed only `crosstalk_profile`, so every non-default profile
silently used `DEFAULT_CROSSTALK_MATRIX` (fixed: the resolved `crosstalk_matrix` is
passed; expected.json recaptured, budget 0.170655). The corrections are re-validated by
VAL-HOST-002's regression checks (matrix == calibration profile's matrix; fresh-process
render log calibrated=true with provSha256 == calibration sha). Recorded in
`decisions/2026-12-28-host-fixes.md` (mission decisions directory).

## 6. Exit-gate verdicts

The plan §8 Phase 2 exit gate, verdict by verdict (evidence paths in the table below
and in §4–§5):

- **Parity, synthetic:** pass — the port reproduces every stored NegPy golden array
  bit-exactly (25/25 cases, all stages, bounds and matrix at max = p99 = 0.0;
  VAL-PORT-001/003/004/005; `W-DOC/port-diff-synthetic.json`).
- **Parity, real scans:** pass — 8/8 real-scan cases (4 user scans × 2 configs)
  bit-exact per scan/config/stage (VAL-REF-003/VAL-PORT-002;
  `W-DOC/port-diff-real.json`; mission evidence `validator-REAL-20261228/`).
- **Host stability across tiles / render scales / repeats:** pass, with recorded
  characterization — 3 repeats byte-identical, native/2×/0.5× resolution exports within
  the 1.0-level export tolerance, no sub-window (tiled) render observed, render scale
  stays [1.0, 1.0] because Resolve 21.2.2 b9 never sends scale ≠ 1 (decision 12); tile
  and render-scale invariance are proven offline by VAL-PORT-007 (VAL-HOST-002/003;
  §5.2).
- **No implicit tone curve:** pass — the render path is affine in log10 T (plus NegPy's
  own 1e-6 transmittance floor and NaN/inf mapping); VAL-PORT-006's fit on dense ramps
  (residual ≤ 1e-6, slope/intercept equal to the bounds-derived values) plus the
  bit-exact port on every case, including T > 1 and out-of-[0,1] outputs.

All Phase 2 targets passed. Verdict wording matches the gate outcomes exactly; the two
mid-mission blocks are marked with their resolution. Mission validator evidence base:
`/home/stephan/.local/share/zenith/projects/20261221T135844Z-phase-0-and-phase-1-of-actinic-are-completed-implement-phase-2-c/.zenith/missions/mission-001/evidence/` (below: "mission evidence"); local evidence: `docs/phase2/evidence/` (gitignored).

| Target | Verdict | Evidence |
|---|---|---|
| VAL-FFI-001 / 002 / 003 | pass | mission evidence `validator-CORE-20261221/VAL-FFI-001..003/`, `VAL-SCRUTINY-CORE/` |
| VAL-REF-001 / 002 | pass | mission evidence `validator-CORE-20261221/VAL-REF-001/`, `VAL-REF-002/`, `VAL-SCRUTINY-CORE/` |
| VAL-REF-003 | pass (blocked at precondition until the user scans arrived 2026-12-28) | mission evidence `validator-REAL-20261228/`, `VAL-SCRUTINY-REAL-20261228/`; local `W-REAL/` |
| VAL-PORT-001 / 003 / 004 / 005 / 006 / 007 | pass | mission evidence `validator-CORE-20261221/VAL-PORT-*/`, `VAL-SCRUTINY-CORE/` |
| VAL-PORT-002 | pass (blocked with VAL-REF-003 until 2026-12-28) | mission evidence `validator-REAL-20261228/`, `VAL-SCRUTINY-REAL-20261228/` |
| VAL-OFX-001 / 002 / 003 / 004 | pass | mission evidence `validator-PLUGIN-20261221/`, `VAL-SCRUTINY-PLUGIN/` |
| VAL-CAL-001 / 002 | pass | mission evidence `validator-PLUGIN-20261221/`, `VAL-SCRUTINY-PLUGIN/` |
| VAL-CROSS-001 | pass | mission evidence `validator-PLUGIN-20261221/cross_check_report.json`, `VAL-SCRUTINY-PLUGIN/` |
| VAL-HOST-001 | pass | mission evidence `VAL-HOST-001/`, `VAL-SCRUTINY-HOST-A/`; local `host-harness-20261222T015228Z/` |
| VAL-HOST-002 | pass | local `validator-HOST-B-20261228/`, `host-calibrated-final/`; mission evidence `VAL-SCRUTINY-HOST-B/` |
| VAL-HOST-003 | pass (amended 2026-12-28; the pre-amendment run recorded "blocked") | local `host-calibrated-003-verdict/`, `validator-HOST-B-20261228/`; mission evidence `VAL-SCRUTINY-HOST-B/` |
| VAL-HOST-004 | pass | local `validator-HOST-B-20261228/`, `host-calibrated-final/` |
| VAL-HOST-005 | pass | mission evidence `VAL-HOST-005/`; local `drp-template-20261221T220600Z/`, `validator-HOST-B-20261228/verify_template-fresh.log` |
| VAL-HOST-006 | pass (characterization; managed-mode finding recorded) | local `validator-HOST-B-20261228/`, `host-calibrated-final/`; mission evidence `VAL-SCRUTINY-HOST-B/` |
| VAL-IFACE-001 | pass | mission evidence `VAL-IFACE-001/`; local `W-IFACE/`, `docs/phase2/density-interface.md` |

No Phase 2 leg ended blocked. The two legs that were blocked mid-mission and cleared
before handoff (real-scan precondition; VAL-HOST-003 pre-amendment wording) are
recorded in the §8 deferred scope register.

## 7. Limitations

1. **Host export precision.** Resolve's `ExportFrame` produces 16-bit files holding 10
   real bits, clamped to [0,1]. Host agreement is therefore proven at export precision
   only (≤ 1.0 level of 1023); the 1e-6 parity claims are offline (port vs NegPy).
2. **No host tiling observed.** Resolve sent no sub-window renders in Phase 1 (census)
   and none in the Phase 2 harness runs; the plugin declares no tile support
   (`setSupportsTiles(false)`). Tile/window invariance is proven offline
   (VAL-PORT-007); absence of host tiling is recorded as characterization.
3. **Render scale.** Resolve 21.2.2 b9 never sent render scale ≠ 1 in any host run —
   resolution changes alter only the render window (superScale and proxy settings had
   no effect). Render-scale invariance is proven offline only (VAL-PORT-007); on hosts
   that send scale ≠ 1 this remains untested (decision 12; deferred scope register).
4. **Photo page not re-verified in Phase 2.** Verified in Phase 1; host-facing behavior
   is unchanged apart from the plugin id.
5. **Metering metrics are carried, not computed.** Anchor, textural range,
   shadow/highlight points, neutral axis and pre-trim bounds persist in the schema and
   interface; Phase 2 render computes no image statistics (decision 3).
6. **E6/transparency unsupported.** Slides follow a separate NegPy pipeline; not
   offered by the plugin (register row; candidate module after Phase 3).
7. **Managed projects.** Characterized (VAL-HOST-006): the managed color pipeline
   transforms values (calibrated patch delta up to 524 levels; no-plugin managed export
   109 levels from the fixture). Density transport is supported only in unmanaged
   projects (DaVinci YRGB, Full data levels) — see density-interface.md.
8. **GPL-3.0-only static link, development only.** `negpy_core` is GPL-3.0-only; the
   static link is for development on this machine and carries **no distribution claim**
   (decision 6).
9. **Plugin log path.** The action log is still written to
   `~/.local/share/actinic/phase1.log` — a cosmetic Phase 1 leftover; the plugin is
   sealed, so the rename is deferred (register row; `ofx/README.md` documents the path).
10. **`-nogui` no longer connects** on this host; host runs use GUI mode
    (`--skip-headless`), fully scripted (see §5).
11. **Template binding.** The user-made `.drp` template binds the plugin build it was
    made with (`actinic-p2-2790104d+bdd3c2cd`). Rebuilding at a later HEAD changes the
    build id by construction; `verify_template.py` then refuses (exit 2) until the
    template is re-exported from the calibrated DB project (`drp_template_helper.py
    re-export`, no GUI step; needs the project still in Resolve's database — otherwise,
    or after a param-schema change, re-run `create` with its 5 GUI steps). Host evidence
    remains valid while `ofx/src` is behaviorally unchanged (currently true: only
    comment edits since `2790104d`, commit `703a5e9`).
12. **Offset/trim range mismatch.** The white/black point offset and trim params accept
    ±20 (slider ±0.25) while schema v2 import rejects values outside ±0.25; manual entry
    and JSON import therefore disagree beyond ±0.25 (math is valid either way). Deferred
    to Phase 3 (deferred scope register).

## 8. Rename / Phase 1 break note

The plugin is renamed from the Phase 1 spike ("Actinic Develop Spike",
`org.actinic.DevelopSpike`, gain/offset calibration v1) to **Actinic Develop**
(`org.actinic.Develop`, bundle `ActinicDevelop.ofx.bundle`, grouping "Actinic").
Phase 1 test projects that reference the spike break — accepted (decision 5); import
of the Phase 1 calibration schema v1 answers a distinct "unsupported Phase 1 spike
format" error. Phase 1 tools remain under `tools/phase1/` untouched as historical
record; Phase 2 tools target the new id. `ofx/install.sh` removes a leftover spike
bundle.

## 9. Deferred scope register

Every Phase 2 non-goal that will be done later, plus the dropped items (schema v1
import, spike plugin id): `docs/actinic-development-plan-v5.md` §8, "Deferred scope
register (decision 8)".

## 10. Evidence map

- Mission validator evidence (read-only): the `mission-001/evidence/` path given in §6.
- Local evidence (gitignored): `docs/phase2/evidence/` — worker runs (`W-FFI/`,
  `W-CORE/`, `W-PLUGIN/`, `W-REAL/`, `W-IFACE/`), host runs (`host-harness-*`,
  `host-calibrated-*`, `probe-*`, `drp-template-*`, `validator-HOST-B-20261228/`).
- This document's own reproduce run (2026-12-29, HEAD `40b6210`):
  `docs/phase2/evidence/W-DOC/` — `build-all.sh`/`build-all.log` (Release + TSan
  builds, ctest 13/13 twice, cargo test 9/9), `offline-checks.sh`/`offline-checks.log`
  plus one log per command (pin guard, venv sync, phase 0/2 golden checks, scratch
  capture + compare, port_diff synthetic/real, matrix sweep, convert/cross/diagnostics/
  crosstalk-table checks, host fixture/expected checks, `host_calibrated --check-only`,
  `verify_template`), and the JSON reports (`port-diff-synthetic.json`,
  `port-diff-real.json`, `matrix-sweep.json`, `cross-check.json`). All commands exited 0.
  Host render sessions were not re-run: the validated harness runs against the still-
  installed `actinic-p2-2790104d+bdd3c2cd` bundle are reused per the assignment's
  host-run exemption (plugin source unchanged since `2790104d`).
- W-REAL-2 was cleared on committed work without a worker report; its proof is the
  committed real-scan tooling and the validator evidence cited for VAL-REF-003 /
  VAL-PORT-002.

## 11. Regression testing after later phases

Use this when a later phase changes the plugin or the core (e.g. Phase 3 rendering,
Phase 5 analysis, Phase 6 GPU) to confirm the Phase 2 normalization stage still
matches pinned NegPy. Run in this order; stop at the first failure.

1. **Offline (no Resolve, no template):** §3 build + `ctest` (Release and TSan) +
   `cargo test`; §4.1 golden `--check` (synthetic, real scans, Phase 0); §4.2
   `actinic_port_diff` on `fixtures/phase2` and `cache/phase2-real-goldens` plus the
   matrix sweep; §4.3 converter/cross-check/diagnostics/crosstalk-table checks. These
   are the primary guard: any change to the math, operation order or calibration
   import shows up here as a non-zero error or a failed case. The real-scan checks need
   `cache/phase2-scans/` and `cache/phase2-real-goldens/` (local only, not committed).
2. **Install the rebuilt plugin:** `ofx/install.sh` (the build id changes with every
   commit; the host harnesses require installed == built == plugin-log id).
3. **Refresh the template** (the old `.drp` is bound to the previous build id):
   - param ids / `paramSchemaVersion` unchanged and the calibrated project still in
     Resolve's local database → `uv run tools/phase2/drp_template_helper.py re-export`
     (scripted, no GUI step);
   - param ids / `paramSchemaVersion` changed, the DB project deleted, or the host
     calibration / fixture changed → `uv run tools/phase2/drp_template_helper.py create`
     and its 5 GUI steps (docs/phase2/drp-template-protocol.md);
   - then `uv run tools/phase2/verify_template.py cache/phase2-host/template.drp` must
     exit 0.
4. **Host (Resolve closed first; GUI windows open):** §5.1
   `host_harness.py --skip-headless` (exit 0) and §5.2
   `host_calibrated.py --out <dir>` (always GUI mode; exit 0; 3 = VAL-HOST-006 managed
   switch blocked, 2 = stale template). Afterwards clear any orphan crash reporters:
   `pkill -KILL -f 'bin/resolve -reportCrash'`.

Tolerances are the ones declared in §4 and §5.2 (offline bit-exact / abs+rel 1e-6;
host ≤ 1.0 level of the 10-bit export, identity ≤ 0.5 level); never loosen them or
recapture goldens to make a regression pass — a deliberate behavior change needs new
goldens captured from NegPy and a recorded decision.
