# Phase 1 numeric oracle (VAL-ORACLE-001)

Status: fixed 2026-12-19, before any harness/user GUI results were committed
(see git history: this file and the frame-check tool were committed first;
GUI evidence landed in a later commit). Everything below was measured on this
host (Resolve Studio 21.2.2.0009 Linux x86_64) with real `ExportFrame` calls;
nothing is assumed from documentation.

## 1. Verified export format and bit depth

`TimelineItem.ExportFrame(0, {"outputType": "file", "filePath": P})` picks
the format from the file extension (verified on this host):

| Extension | Result                                                            |
|-----------|-------------------------------------------------------------------|
| `.tif`    | 16-bit RGB TIFF: 320x256, `BitsPerSample=16`, `SampleFormat=1` (uint), `Photometric=2` (RGB), `Compression=1` (none), 3 samples/pixel |
| `.png`    | 8-bit RGB PNG (as W1 smoke already showed)                         |
| `.tiff`   | rejected — `filePath must have a valid image file extension`       |
| `.exr`    | rejected — `filePath must have a valid image file extension`       |

**Oracle format: 16-bit TIFF via the `.tif` extension.** Evidence: the
`exportProbe` step of every harness run (`docs/phase1/evidence/
host-harness-*/result.json`, field `steps.<mode>.exportProbe`).

### Host quantization (measured)

Exported 16-bit TIFF codes are **not** full 16-bit precision. They lie on a
10-bit grid with a 1023-level full scale:

    file_code = round(v * 1023) * 64      (v = pipeline float sample, 0..1)

i.e. the container is 16-bit but the data carries 10 bits (1 level = 64
codes; white v=1 maps to 65472, not 65535). Verified: with
`level = round(float32(code/65535) * 1023)` the no-plugin export of the
source fixture matches the fixture **exactly, 0 levels, on every pixel**,
while raw code differences reach 77 codes (63/65535 scale + rounding) — the
10-bit model explains both facts; no other model did. The sample decode is
float32: `v = float32(code / 65535)`.

The float EXR fixture decodes exactly the same way (see §5), which
cross-checks the model on an independent source path.

## 2. Fixed project settings

Applied by `tools/phase1/host_harness.py` via `project.SetSettings()`
before the timeline is created; `GetSetting()` re-read and recorded in every
harness run (`steps.<mode>.settings.after`):

```python
{
    "timelineResolutionWidth": "320",        # fixture width
    "timelineResolutionHeight": "256",       # fixture height
    "timelineFrameRate": "24",
    "colorScienceMode": "davinciYRGB",       # unmanaged YRGB
    "videoDataLevels": "Full",               # Full data levels
    "timelineOutputResMatchTimelineRes": "1",
    "superScale": "1",
}
```

Measured host facts that shaped these settings:

- `timelineResolutionHeight` below 256 is silently clamped to 256 on this
  build (192, 200, 240 all read back as 256; verified via SetSetting probes).
  The fixture is therefore 320x256.
- "32-bit float processing" is the user preference
  `PerfModeOptImgProcessing` in
  `~/.local/share/DaVinciResolve/configs/config.user.xml` (recorded value:
  `true` on this host; the harness reads nothing from it and never modifies
  user preferences). The scripting API exposes no project-level equivalent.
- Clips imported with `Data Level: Auto` are forced to `Full` via
  `MediaPoolItem.SetClipProperty("Data Level", "Full")` (returns True).
- With unmanaged YRGB + Full levels the pipeline is identity for our
  fixture: no-plugin export == source (see §4).

## 3. Frame-check tool and tolerances

Tool: `tools/phase1/frame_check.py` (uv, PEP 723, numpy + tifffile).

    uv run tools/phase1/frame_check.py BASE.tif REF.tif [--calibration CAL.json]
                                            [--tol-levels N] [--json OUT]

It reports dims, per-file bit depth/format, per-channel max/mean absolute
error, and PASS/FAIL. All comparisons run in **10-bit level space** (1 level
= 64 16-bit codes = 1/1023), because that is the actual precision of this
host's exports; the raw 16-bit code difference is reported as
`rawMaxCodeDiff16` (diagnostic only). Level decoding per file:

- float files (EXR): `level = round(float32(v) * 1023)`;
- 16-bit files on the export grid (all codes divisible by 64):
  `level = code / 64` (exact);
- any other 16-bit file (e.g. the source fixture):
  `level = round(float32(code / 65535) * 1023)`.

Expected = the documented transform applied to BASE, then compared against
REF:

- pass-through (no `--calibration`): `expected = base` — plugin defaults are
  gain=1/offset=0 and the plugin memcpys at defaults, so REF must equal BASE
  level-for-level.
- with `--calibration CAL.json` (schema validated like the plugin's:
  exactly `schema_version/gain/offset`, gain in [0.01, 100], offset in
  [-10, 10], 3 finite numbers each):
  `expected = clamp(base_level / 1023 * gain + offset) * 1023` per channel,
  where `base_level` is BASE decoded on the SAME level grid as REF (the
  decode list above: `level = code / 64` for export-grid files, i.e.
  normalized = code / 65472). Do NOT decode BASE as raw `code / 65535`:
  the export grid's full scale is 65472, so that decode carries a
  65472/65535 = 0.99858 scale bias — up to ~1 level of phantom error at
  gain 1.25, which failed the 1.5-level tolerance on the manual-protocol
  frames (fixed 2026-12-19, VAL-ORACLE-002). The transform itself is
  computed in double from the decoded levels, matching the plugin's
  double-then-float32 arithmetic within float32 epsilon
  (`ofx/src/transform.cpp`: `dst = float(double(src) * gain + offset)`,
  rounded once to float; the host export clamps to [0, 1]).

**Tolerances (fixed):**

- Pass-through: `0.5 level` = 32 16-bit codes. Measured on this host: 0
  (bit-exact level match) for TIFF and EXR sources, repeated renders, and
  multi-still exports.
- Transform: `max(0.5, ceil(2 * (0.5 * gain_max + 0.5)) / 2) levels`.
  Derivation: the base file's level quantization is ±0.5 level against the
  pipeline sample the REF render actually used; the transform scales it by
  `gain_max`; REF's own grid rounding adds ±0.5 level. For the committed
  fixture calibration (`calibration-valid.json`, gain 1.25/0.9/1.1) this is
  1.125 → the tool uses **1.5 levels (96 codes)**. The fixture keeps all
  values in [0.10, 0.75], so the transform cannot clip with this
  calibration.

PASS/FAIL, exit code 0/1. `--json` writes the machine-readable report.

## 4. Identity anchor (no-plugin export == fixture)

With the §2 settings, the no-plugin export is the fixture:

- `actinic-fixture-16bit.tif` vs its export: **0 levels** (harness
  `identityCheck`, PASS_TOL 0.5).
- `actinic-float.exr` vs its export: **0 levels** (`exrIdentityCheck`).
- Cross-source (TIFF fixture vs EXR-clip export and vice versa) may differ
  by up to 1 level: the TIFF fixture stores `round(v*65535)`, the EXR
  stores `v`; that 16-bit quantization can tip a sample across a 10-bit
  level boundary. Not a defect; do not use cross-source comparisons at
  0.5-level tolerance.

This anchor is what makes the whole oracle self-correcting: any levels
mismatch (Video vs Full), scaling, crop or gamma introduced by the host
shows up here first, far above tolerance.

## 5. Fixtures

`fixtures/phase1/` (generator: `tools/phase1/make_fixtures.py`, committed;
regenerate with `uv run tools/phase1/make_fixtures.py`, idempotent against
`SHA256SUMS`):

- `actinic-fixture-16bit.tif` — 320x256 uint16 RGB TIFF (uncompressed),
  code = round(v*65535).
- `actinic-float.exr` — 320x256 float32 RGB EXR, uncompressed scanline,
  values = v exactly (validated byte-for-byte against OpenImageIO 2.5.18).
- `SHA256SUMS` — sha256 of both; the harness refuses to run on mismatch.

Content (all values in [0.10, 0.75] so the committed calibration cannot
clip): R horizontal ramp 0.10→0.75, G vertical ramp 0.75→0.10, B diagonal
ramp 0.10→0.75; 8 px border ring (0.70, 0.15, 0.60); four asymmetric corner
patches 32x32 — TL (0.45,0.20,0.75), TR (0.20,0.70,0.25), BL (0.75,0.25,0.15),
BR (0.30,0.55,0.65); center patch 24x24 (0.55,0.40,0.30). Every channel has
a distinct structure, so R/B or R/G swaps, flips and crops cannot pass the
checks.

Current sha256 (see `SHA256SUMS` for the binding values):

    actinic-fixture-16bit.tif  b97d598c8b481d6d4334b4eb857f2c827921e5e7752a0d8422421e13c51aa56c
    actinic-float.exr          31cea2ba1a3158a877afd81313fabef86e6c3f8b06916d5011a4f8d663927120

Note: Resolve imports float EXR (clip `Bit Depth: 32`) and the fixture
decodes exactly (§4). `ExportFrame` cannot write `.exr`; EXR-clip stills are
exported as 16-bit TIFF. ZIPS-compressed EXRs from our writer decoded
incorrectly in both OpenImageIO and Resolve, so the fixture is uncompressed.

## 6. Self-test (required before trusting any result)

    uv run tools/phase1/frame_check.py --self-test [--json OUT]

Five cases against the real file reader/writer path, all must report
`[ok]` and `SELF-TEST PASS`:

1. `identical-frames-pass` — identical frames PASS with maxErr 0.
2. `one-code-change-detected` — +1 16-bit code on every G sample FAILs
   (`rawMaxCodeDiff16 == 1` proves the tool sees a 1-code change; the level
   error is 64 codes because boundary-crossing samples move a full 10-bit
   level — sub-level code changes are below the host's export precision).
3. `rb-swap-detected` — R/B swap FAILs with maxErr > 1000 codes.
4. `dims-mismatch-detected` — half-size frame FAILs as `dims-mismatch`.
5. `calibrated-scale-bias-detected` — with a calibration applied, a REF
   built on the export grid (levels/1023 → codes = level*64) matches the
   expectation to within pure grid rounding (≤ 0.5 level), while a REF
   built from the raw code/65535 decode shows a measurably larger error
   (> 0.5 level): the tool detects a calibrated-pair scale bias even when
   it stays below the transform tolerance (VAL-ORACLE-002).

Offline evidence of the committed run:
`docs/phase1/evidence/frame-check-selftest-*.json`.

## 7. Offline statistics for validator hypotheses (VAL-ANALYZE-002/004)

`tools/phase1/fixture_stats.py` — independent NumPy implementation (shares
no code with the plugin's C++ statistics):

    uv run tools/phase1/fixture_stats.py stats IMG [--crop X,Y,W,H]
    uv run tools/phase1/fixture_stats.py compare A B [--flip h|v|hv]
        [--crop X,Y,W,H] [--levels video] [--gain R,G,B] [--offset R,G,B]
        [--tol-codes N]

- `stats` reports per-channel min/max/mean/std (16-bit codes and normalized)
  for the full frame, interior, pure border ring, four corner patches and
  the center patch — the exact regions the plugin's Analyze should measure.
  `--crop` restricts every region to a fixture-coordinate box (pre/post-crop
  hypotheses); excluded regions report 0 pixels.
- `compare` applies hypothesis ops to A (crop applies to both, flip /
  video→Full levels / gain+offset to A only) and reports per-channel
  max/mean error in 16-bit code units.

Tolerance guidance for raw code-space comparisons: same-source identity
≤ 32 codes (grid rounding), cross-source ≤ 80 codes, Video-levels roundtrip
≤ 2 codes + fixture rounding ≈ 1.1 codes16 after conversion, transform
comparisons per §3. Video levels here mean 16-bit 4096..60160
(10-bit 64..940 scaled by 64).

## 8. Host concurrency observation

Each harness run exports `--stills N` frames with the plugin applied and
parses the plugin action log (`~/.local/share/actinic/phase1.log`, rotated
per run). Every render line carries `tid` (kernel thread id), window,
bounds, renderScale and build id; the run records the tid list, distinct
tids, per-export wall time and build-id match against the installed binary
(VAL-HOST-005). Sequential ExportFrame calls observed on one thread so far;
the data is recorded for W1/W4 interpretation.
