# Actinic Develop — calibration schema v2 + plugin params

Status: Phase 2 (2026-12-21). Everything here is implemented in `ofx/src/`
(`calibration.cpp` parser, `develop.cpp` param mapping and render path,
`actinic_plugin.cpp` descriptor/actions) and exercised by the ctest suite.

## Polarity and canonical bounds form

NegPy stores densities as **log10 transmittance** (`log_density_open`,
`negpy_core/src/analysis.rs:125-143`: `log10(max(v, 1e-6))`, NaN/-inf fall to
the 1e-6 floor, +inf maps to 1, no upper clamp). For transmittance T <= 1 the
values are <= 0: the **floors are the dense end** (Dmax side, more negative),
the **ceils the thin end** (Dmin side, closer to 0). In the normalized output a
pixel at T = 10^floor_c maps to 0 and a pixel at T = 10^ceil_c maps to 1 per
channel (`normalize_log_image`, `negpy_core/src/analysis.rs:256-276`; the
pipeline is affine in log10 T with no tone curve).

This matches the Phase 2 goldens: `fixtures/phase2/index.json` case
`gray_ramp_64` carries `local_floors [-3.2,-3.1,-3.0]`, `local_ceils
[0.0,-0.06,-0.12]`, and `span_tiny`/`span_zero` carry positive floors (NegPy
imposes no sign constraint).

## Calibration JSON (schema_version 2)

A UTF-8 JSON object. Unknown top-level fields are rejected (typos must fail
loudly); JSON content never causes the plugin to open another path, load code
or reach the network — `provenance` and `metrics` strings are carried verbatim
into read-only params and never dereferenced.

| field | type | required | default | constraint | NegPy |
|---|---|---|---|---|---|
| `schema_version` | number | yes | — | must be `2` | — |
| `process_mode` | string | yes | — | `"Color Negative"` or `"B&W Negative"`; `"Transparency"`/`"E6"`/`"E-6"` rejected distinctly (Phase 2 non-goal, mission decision 5) | `ProcessMode` models.py:14-18, `process_mode` models.py:165 |
| `bounds.floors` | array of 3 numbers | yes | — | finite, [-20, 20]; all-zero rejected (NegPy's "uninitialized" sentinel, models.py:335-337) | `local_floors` models.py:220-221 |
| `bounds.ceils` | array of 3 numbers | yes | — | finite, [-20, 20] | `local_ceils` models.py:220-221 |
| `bounds.manual_dmax` | array of 3 numbers | no | — | finite, [-20, 20]; replaces the floors (`normalization.py:1073`: `manual_dmax or base.floors`) | `manual_dmax` models.py:206-207 |
| `bounds.manual_dmin` | array of 3 numbers | no | — | finite, [-20, 20]; replaces the ceils | `manual_dmin` models.py:206-207 |
| `white_point_offset` | number | no | 0.0 | finite, [-0.25, 0.25] | `white_point_offset` models.py:228 |
| `black_point_offset` | number | no | 0.0 | finite, [-0.25, 0.25] | `black_point_offset` models.py:229 |
| `white_point_trim` | array of 3 numbers | no | [0, 0, 0] | finite, [-0.25, 0.25] each | `white_point_trim_red/green/blue` models.py:231-233 |
| `black_point_trim` | array of 3 numbers | no | [0, 0, 0] | finite, [-0.25, 0.25] each | `black_point_trim_red/green/blue` models.py:234-236 |
| `crosstalk.profile` | string | no | `"Generic C41"` | a bundled display name (see the param table); legacy names honored via `CROSSTALK_PROFILE_RENAMES` (models.py:304-305, migrations.py:123-128) | `crosstalk_profile` models.py:245 |
| `crosstalk.strength` | number | no | 0.0 | finite, [0, 1] | `crosstalk_strength` models.py:243 |
| `metrics` | object | no | — | carried only; allowed keys `pre_trim_floors`, `pre_trim_ceils`, `anchor`, `textural_range` (2), `shadow_point`, `highlight_point` (3 each, finite, [-20, 20]), `neutral_axis` (numbers-only nested array, mid/shadow/highlight + scalars, models.py:296-300) | carried per mission decision 3 |
| `provenance` | object of strings | no | — | carried only; any string fields; no field is ever opened as a path | — |

### Documented ranges — recorded reasons

NegPy's `ProcessConfig` is a plain dataclass: **no numeric limits** are enforced
upstream. Where NegPy does define limits they are authoritative here:

- White/black point offsets and trims `[-0.25, 0.25]` — NegPy's own UI slider
  range (`negpy/desktop/view/sidebar/process.py:258-263`; the per-channel trims
  share the same slider, process.py:369-380).
- Crosstalk strength `[0, 1]` — NegPy's slider range
  (`negpy/desktop/view/sidebar/sensor.py:119-120`). NegPy renders any
  `strength <= 0` as off; the schema rejects negatives as a typo guard rather
  than silently accepting them (recorded reason).
- Densities `[-20, 20]` (floors/ceils/manual Dmax/Dmin and metric points) — a
  recorded safety net far outside every reachable value: NegPy's analysis floor
  is 1e-6 (log >= -6), real film Dmax < 7, and the widest golden config uses
  +0.5 (`span_tiny`). NegPy accepts any finite value; the plugin narrows this
  only to catch garbage JSON, not to change what NegPy would render.

The bounds must accept every golden config in `fixtures/phase2/`
(`tools/phase2/convert_goldens.py --check` proves the converter output is
stable; the cross-check runner proves the parser accepts every generated file).

### Rejection classes

Every rejection throws `actinic::CalibrationError` with a distinct code and a
message naming the field and value. Codes: `Io` (missing/unreadable path),
`NotRegularFile` (FIFO/dir/device, rejected via `stat()` before `open` — never
blocks), `Oversize` (over 65536 bytes, checked before and during the read),
`EmptyFile`, `Bom`, `Malformed` (JSON syntax, NaN/Infinity tokens, non-object
top level, trailing data), `DuplicateKey`, `WrongType`, `WrongLength`,
`MissingField`, `UnknownField`, `UnsupportedVersion`, `NotFinite` (JSON number
overflow such as `1e400`), `OutOfBounds`, `UnsupportedProcessMode` (E6/
Transparency), `AllZeroFloors`, `UnknownCrosstalkProfile`.

- `schema_version: 1` → `UnsupportedVersion`, message
  **"unsupported Phase 1 spike format (schema_version 1)"** — the v1
  gain/offset spike schema is dropped, not mapped (mission decision 5).
- Any other version → `UnsupportedVersion`, "unsupported schema_version N
  (supported: 2)".

Committed fixtures: `fixtures/phase2/schema-v2/` — `valid-minimal.json`,
`valid-full.json` (metrics + provenance), `handwritten.json` (authored from
this document, used by the cross-check runner), and one invalid file per
rejection class (`invalid-<class>.json`; oversize/empty/BOM/duplicate included;
`test_calibration` asserts every code and also covers FIFO/device/permission
cases with runtime temp files).

### File access policy (unchanged from Phase 1)

- The ONLY path ever opened is the one the user typed/pasted; nothing inside
  the JSON is opened, included or executed.
- `stat()` first; only regular files are opened. The read is bounded at
  65537 bytes even if the file grows after `stat`.
- Symlinks are followed (`stat`); a symlink to a FIFO/device is rejected.

## Plugin params (VAL-OFX-002)

Param ids, defaults, ranges and choice orders are **frozen** as of this
document: the user's `.drp` template binds them. Any change requires a
`paramSchemaVersion` bump (see VAL-HOST-005). The table below is generated from
the same spec table the descriptor iterates (`ofx/src/develop_params.hpp`,
`ofx/tools/param_doc.cpp`), so it cannot drift from the plugin.

| param id | type | default | range (documented) | display range |
|---|---|---|---|---|
| `calibrationMode` | choice | `Uncalibrated` (default), `Fixed` | &mdash; | &mdash; |
| `processMode` | choice | `Color Negative` (default), `B&W Negative` | &mdash; | &mdash; |
| `floorsR` | double | 0 | [-20, 20] | [-6, 1] |
| `floorsG` | double | 0 | [-20, 20] | [-6, 1] |
| `floorsB` | double | 0 | [-20, 20] | [-6, 1] |
| `ceilsR` | double | 0 | [-20, 20] | [-6, 1] |
| `ceilsG` | double | 0 | [-20, 20] | [-6, 1] |
| `ceilsB` | double | 0 | [-20, 20] | [-6, 1] |
| `manualDmaxEnable` | boolean | `false` | &mdash; | &mdash; |
| `manualDmaxR` | double | 0 | [-20, 20] | [-6, 1] |
| `manualDmaxG` | double | 0 | [-20, 20] | [-6, 1] |
| `manualDmaxB` | double | 0 | [-20, 20] | [-6, 1] |
| `manualDminEnable` | boolean | `false` | &mdash; | &mdash; |
| `manualDminR` | double | 0 | [-20, 20] | [-6, 1] |
| `manualDminG` | double | 0 | [-20, 20] | [-6, 1] |
| `manualDminB` | double | 0 | [-20, 20] | [-6, 1] |
| `whitePointOffset` | double | 0 | [-20, 20] | [-0.25, 0.25] |
| `blackPointOffset` | double | 0 | [-20, 20] | [-0.25, 0.25] |
| `wpTrimR` | double | 0 | [-20, 20] | [-0.25, 0.25] |
| `wpTrimG` | double | 0 | [-20, 20] | [-0.25, 0.25] |
| `wpTrimB` | double | 0 | [-20, 20] | [-0.25, 0.25] |
| `bpTrimR` | double | 0 | [-20, 20] | [-0.25, 0.25] |
| `bpTrimG` | double | 0 | [-20, 20] | [-0.25, 0.25] |
| `bpTrimB` | double | 0 | [-20, 20] | [-0.25, 0.25] |
| `crosstalkProfile` | choice | `None`, `Generic C41` (default), `Kodak VERITA 200D 5206/7206 (approx)`, `Kodak Ektar 100 (approx)`, `Kodak VISION3 250D 5207/7207 (approx)`, `Kodak Ektacolor Pro 160 / Portra 160 (approx)`, `Fujicolor Pro 400H (approx)`, `Fujicolor C200 (approx)`, `Fujicolor Superia X-TRA 400 (approx)`, `Kodak VISION3 50D 5203/7203 (approx)`, `Fujicolor 400 (approx)`, `Kodak Gold 200 (approx)`, `Fujicolor Superia Premium 400 (approx)`, `Harman Phoenix II (approx)`, `Fujicolor 200 (approx)`, `Kodak Ultra Max 400 (approx)`, `Kodak VISION3 200T 5213/7213 (approx)`, `Fujicolor Natura 1600 (approx)`, `Kodak Pro Image 100 (approx)`, `Kodak Ektacolor Pro 400 / Portra 400 (approx)`, `Fujicolor 100 (approx)`, `Kodak VISION3 500T 5219/7219 (approx)`, `Kodak Ektacolor Pro 800 / Portra 800 (approx)`, `Kodak Aerocolor IV 2460 (approx)` | &mdash; | &mdash; |
| `crosstalkStrength` | double | 0 | [0, 1] | [0, 1] |
| `provSourcePath` | string (read-only) | (empty) | &mdash; | &mdash; |
| `provSchemaVersion` | string (read-only) | (empty) | &mdash; | &mdash; |
| `provImportTime` | string (read-only) | (empty) | &mdash; | &mdash; |
| `provContentSha256` | string (read-only) | (empty) | &mdash; | &mdash; |
| `provMeta` | string (read-only) | (empty) | &mdash; | &mdash; |
| `carriedMetrics` | string (read-only) | (empty) | &mdash; | &mdash; |
| `analysisMeta` | string (read-only) | (empty) | &mdash; | &mdash; |
| `analysisStatus` | string (read-only) | (empty) | &mdash; | &mdash; |
| `status` | string (read-only) | `Uncalibrated: calibration mode is Uncalibrated; render passes the source through` | &mdash; | &mdash; |
| `diagNonFinite` | integer (read-only) | `0` | &mdash; | &mdash; |
| `diagLeZero` | integer (read-only) | `0` | &mdash; | &mdash; |
| `diagGtOne` | integer (read-only) | `0` | &mdash; | &mdash; |
| `diagClipR` | double (read-only) | `0.0` | &mdash; | &mdash; |
| `diagClipG` | double (read-only) | `0.0` | &mdash; | &mdash; |
| `diagClipB` | double (read-only) | `0.0` | &mdash; | &mdash; |

Path/buttons (declared explicitly in the descriptor):

| param id | type | notes |
|---|---|---|
| `calibrationPath` | string (file path) | `evaluateOnChange=false`: editing the path alone never re-imports or re-renders |
| `importCalibration` | push button | runs the one-edit-block import (VAL-CAL-002) |
| `analyzeSource` | push button | runs Analyze (VAL-OFX-004) |
| `buildId` | string (read-only) | default `actinic-p2-<git8>+<srcsha8>`, computed at configure time |
| `paramSchemaVersion` | string (read-only) | default `1`; bump on any param change (VAL-HOST-005) |

All calibration params are user-editable and are also written by Import; the
read-only params carry provenance, carried metrics, status, build id,
param-schema version and the Analyze diagnostics. Params do not animate. E6/
Transparency is not offered anywhere (Phase 2 non-goal).

### Mapping to NegPy ProcessConfig

| param | NegPy ProcessConfig field | notes |
|---|---|---|
| `calibrationMode` | — (plugin state) | `Uncalibrated` renders pass-through; `Fixed` renders the port. NegPy's uninitialized sentinel (all-zero floors, models.py:335-337) also renders pass-through in the plugin. |
| `processMode` | `process_mode` (models.py:165) | display strings; E6 not offered |
| `floorsR/G/B` | `local_floors` (models.py:220-221) | dense end |
| `ceilsR/G/B` | `local_ceils` (models.py:220-221) | thin end |
| `manualDmaxEnable` + `manualDmaxR/G/B` | `manual_dmax` (models.py:206-207) | replaces the floors only (`normalization.py:1073`) |
| `manualDminEnable` + `manualDminR/G/B` | `manual_dmin` (models.py:206-207) | replaces the ceils only |
| `whitePointOffset` | `white_point_offset` (models.py:228) | global, added to every channel's floor |
| `blackPointOffset` | `black_point_offset` (models.py:229) | global, added to every channel's ceil |
| `wpTrimR/G/B` | `white_point_trim_red/green/blue` (models.py:231-233) | per-channel, via `per_channel_point_offsets` (models.py:458-476) |
| `bpTrimR/G/B` | `black_point_trim_red/green/blue` (models.py:234-236) | per-channel |
| `crosstalkProfile` | `crosstalk_profile` (models.py:245) | `None` is a plugin extension: unmix off regardless of strength; every other option resolves through the compiled profile table (`crosstalk_table.gen.h`, proven equal to the pinned TOMLs by `test_crosstalk_profiles`) |
| `crosstalkStrength` | `crosstalk_strength` (models.py:243) | 0 = off |
| `provSourcePath/provSchemaVersion/provImportTime/provContentSha256/provMeta` | — | import provenance; `provMeta` carries the document's `provenance` strings |
| `carriedMetrics` | — | the document's `metrics` object, persisted verbatim; Phase 2 math never reads it |
| `status` | — | updated on every calibration edit / import; render never writes params |
| `diagNonFinite/diagLeZero/diagGtOne/diagClipR/G/B` | — | Analyze diagnostics (next section) |

## Analyze diagnostics (VAL-OFX-004)

Analyze (Phase 1 fetchImage path, source clip RoD as explicit region) reports,
into read-only params only:

- `diagNonFinite`: RGB samples (alpha ignored) that are NaN or ±Inf;
- `diagLeZero`: finite samples <= 0;
- `diagGtOne`: finite samples > 1;
- `diagClipR/G/B`: per-channel clip fraction computed exactly as NegPy's
  `measure_clip_fractions(image, roi=None, analysis_buffer=0.05)`
  (`negpy/features/exposure/normalization.py:146-168`): symmetric buffer crop
  with the default `analysis_buffer` 0.05 (`ProcessConfig`, models.py:179),
  then stride-4 row/column sampling with `>= 0.99` on the linear values
  (`negpy_core/src/analysis.rs:1793-1815`), NaN for an empty sampled window.
- `analysisStatus` warns when the configured bounds span is degenerate
  (|ceil - floor| < 1e-6 in f32 — the `normalize_log_image` guard denominator,
  analysis.rs:256-266).

Analyze never writes a calibration param and never changes the render output
(`test_diagnostics` renders before/after and byte-compares).

## Render path (VAL-OFX-003)

Render reads the calibration params once per call into a snapshot
(`DevelopParams`), builds the port config, and applies the C++ port per pixel
over the render window (float RGBA, alpha unchanged). The instance is
**uncalibrated** — exact pass-through, bit-exact including -0.0/NaN/±Inf — when
calibration mode is `Uncalibrated`, or `Fixed` with all-zero floors or
non-finite bounds. Render never writes params, never reads files, does no
network I/O, and allocates at most O(window width) scratch per row. FFI/core
errors surface as a failed render (`kOfxStatFailed`) plus a logged error, never
as garbage pixels. `eRenderFullySafe` is justified in the descriptor source:
render touches only the images the host handed the instance, the kernels are
thread-safe and deterministic, and the action log is mutex-guarded.

One plugin-log line per render carries: `build` (added by the logger),
`paramSchema`, `provSha256` (the imported file's sha256, or `none`),
`window`, `clippedWindow`, `scale`, `calibrated`
(`developRenderLogPayload`, develop.cpp).

## Import semantics (VAL-CAL-002)

Import of a valid v2 file writes every calibration param (calibration mode =
Fixed) plus the provenance fields (source path, schema version, import time,
content sha256) and the carried metrics/provenance strings **inside one
`beginEditBlock`/`endEditBlock`**, so host undo treats it as one step. A
rejected file changes no calibration param and reports the error in `status`.
Editing only the path field never re-imports (`evaluateOnChange=false`, and the
import runs only from the Import button). Render reads only the param snapshot,
never the file. The pure mapping `mapCalibrationToParams` (parsed calibration →
param values) is tested for every field including the carried blobs.
