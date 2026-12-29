# Actinic Develop — intermediate density interface

**Interface version 1** (2026-12-28). NegPy pin `95003af8f82a1f9e2fc284b3456f0b4cbff2e667`
(`cache/phase0/negpy`); NegPy citations below are `file:line` inside that checkout.
Plugin: `org.actinic.Develop`, build-id prefix `actinic-p2`, `paramSchemaVersion` 1
(frozen param ids, `docs/phase2/calibration-schema.md`).

Scope: the per-pixel data Actinic Develop emits — NegPy's *normalization stage*
output, the Phase 2 → Phase 3 intermediate. Phase 3 (paper/photometric module)
consumes it; nothing in Phase 2 renders it for display. Behavior claims are
proven by VAL-PORT-001 (port parity, bit-exact), VAL-CAL-001 (calibration
import) and VAL-HOST-006 (managed-mode characterization, §2).

## 1. Input space (what the node expects)

- **Linear scanner RGB transmittance**, float32, T = 1 full light, T → 0 dense.
  No input colorspace and no input tone curve: NegPy "works on linear RGB
  straight from the raw decode … with no input colorspace"
  (`docs/PIPELINE.md:5`), and "pixel values are linear transmittance" with
  source corrections run in that domain, before the log (`docs/PIPELINE.md:31`);
  the normalization stage's first operation is a pure log10
  (`negpy_core/src/analysis.rs:127-144`).
- **Black-level corrected at the scanner.** Nothing in the normalization stage
  subtracts a black level or scanner mask: NegPy's TIFF loader maps uint16
  codes by 1/65535 with no offset
  (`negpy/infrastructure/loaders/tiff_loader.py:255`;
  `negpy_core/src/convert.rs:38-42`) and treats untagged 16-bit as scanner-raw
  linear (`tiff_loader.py:244-247`). (DNG LinearRaw honors the DNG's own
  BlackLevel tag — `docs/CHANGELOG.md:427`; Phase 2 consumes plain TIFF and
  raw arrays.) A scan that is not black-level corrected carries the scanner
  mask into the density values; NegPy has nothing that removes it later —
  `scan_clip_fractions` is a warning, not a correction (`docs/PIPELINE.md:78`).
- **No curves between scan and node.** The calibration (floors/ceils, offsets,
  trims) is derived offline by NegPy on the raw scan and fixed at import; any
  upstream tone change invalidates it. The plugin never re-derives anything at
  render time (fixed calibration only; the port never auto-analyzes,
  `ofx/src/normalize.hpp:9-19`).
- **Supported Resolve input mode (the tested mode):** unmanaged DaVinci YRGB
  color science with Full data levels. Host runs set and read back
  `colorScienceMode: davinciYRGB`, `videoDataLevels: Full`
  (`docs/phase2/evidence/host-calibrated-final/result.json`,
  `stepsS1.settings.readback`; VAL-HOST-001/002/003/004 evidence).
- **Pre-crop/post-sizing caveat (Phase 1):** the image the node receives — and
  the one the plugin's Analyze reads — is *post-sizing and post-upstream*, not
  the pre-crop sensor frame: with Input Sizing zoom 2.0 the fetched image
  already contained the sizing (`docs/phase1/README.md:184`, ANALYZE-004).
  Bounds stay valid because they are fixed and the render is stateless, but
  Analyze statistics describe the modified stream. Keep the chain from scan to
  node identity except declared resize/crop, or re-derive the calibration
  offline with NegPy on the modified stream.
- **Render scale:** Resolve 21.2.2 b9 on this host never sent scale ≠ 1 — every
  recorded render reports `scale: [1.0, 1.0]` and the window follows the
  timeline resolution (`result.json` render lines; mission decision 12). This
  is recorded as characterization; render-scale invariance is proven offline
  (VAL-PORT-007 — the kernels are elementwise/per-pixel,
  `ofx/src/normalize.hpp:137-139`).

## 2. Managed-mode behavior (VAL-HOST-006 — characterized, NOT supported)

Color-managed projects do **not** transport this interface. Evidence:
`docs/phase2/evidence/host-calibrated-final/result.json` (`stepsS3`, verdict
`VAL-HOST-006: pass` = characterized as recorded; re-audited in mission
evidence `VAL-SCRUTINY-HOST-B/`). A scripted switch to
`davinciYRGBColorManaged` (`Project.SetSettings`, readback confirmed;
`isAutoColorManage: 0`, `videoDataLevels: Full`) on a fresh import of the same
template moved calibrated patch levels by up to **524.0 levels of 1023** vs the
unmanaged run in the same session (49 of 80 patch entries differ; 31 unique
patch names), and even the **no-plugin managed export differs from the source
fixture by up to 109.0 levels** against the 0.5-level identity tolerance — the
host reinterprets input and output color before and after the plugin. Density
transport is only supported in the unmanaged fixed project (§1). A managed
workflow requires Phase 3 re-characterization before any reliance.

## 3. Output polarity, units, channel basis, range

- **Polarity:** values are log10 of transmittance — *light-positive*: a larger
  value is more transmitted light; in-range film gives values ≤ 0 (T ≤ 1).
  NegPy names these "log densities" (`analysis.rs:125-126`); they are the
  negation of optical density (D = −log10 T).
- **Normalized output:** 0 at the **floors**, 1 at the **ceils**
  (`analysis.rs:256-276`; affine in log10 T, no tone curve). The floors are the
  **dense end** (Dmax side, most negative log T → calibrated black), the ceils
  the **thin end** (Dmin side → calibrated white). Manual Dmax replaces the
  floors (those pixels → 0), manual Dmin the ceils (→ 1)
  (`negpy/features/exposure/normalization.py:1073-1074`:
  `manual_dmax or base.floors`, `manual_dmin or base.ceils`;
  `negpy/features/process/models.py:206-207`).
- **Units:** log10 decades of transmittance (unitless); normalized values are
  unitless ratios. Calibration fields carry the same log10 T basis
  (`docs/phase2/calibration-schema.md`, "Polarity and canonical bounds form").
- **Channel basis:** the scanner's RGB channels in R, G, B order. With
  crosstalk active (strength > 0 and a profile whose film process matches the
  frame's mode) the channels are dye-unmixed scanner RGB; otherwise raw
  scanner RGB. The 3×3 acts per pixel in log space and is row-normalized so
  neutral grays stay neutral (`normalization.py:189-205`;
  `docs/PIPELINE.md:62`).
- **Range: unbounded.** Values < 0 (denser than the floor) and > 1 (thinner
  than the ceil) are expected data, not errors: `normalize_log_image` is
  explicitly unclamped (`analysis.rs:254-255`;
  `normalization.py:653-656`, which also supports inverted bounds f > c,
  `normalization.py:655`). Recorded magnitudes on the Phase 2 host fixture:
  expected −2835.6 … +1293.6 levels of 1023
  (`fixtures/phase2/host/expected.json` via `result.json`
  `stepsS1.patchCompareNative`). Degenerate spans (|ceil − floor| < 1e-6)
  divide by ±1e-6, giving ±1e6-scale outputs (`analysis.rs:258-266`).

## 4. Stages applied and their order

Per `NormalizationProcessor.process`
(`negpy/features/exposure/processor.py:71-185`); the port mirrors this order
(`ofx/src/normalize.hpp:128-139`):

1. **log_density_open** — `log10(max(v, 1e-6))`; NaN/−inf fall to the 1e-6
   floor, +inf maps to 1, no upper clamp (`processor.py:73-74`;
   `analysis.rs:127-144`).
2. **Crosstalk unmix in log space, before any metering or bounds**
   ("Capture-side dye unmix on the negative densities", `processor.py:84-88`).
   The effective matrix is None when strength ≤ 0
   (`normalization.py:197-198`) or when the profile's film
   process does not equal the frame's process mode
   (`normalization.py:183-186`; a raw string comparison — the legacy `C41`
   code does not match `Color Negative`, `models.py:14-18,249`). Otherwise
   M_s = (1−s)·I + s·M, each row divided by max(row sum, 1e-6)
   (`normalization.py:203-205`), applied as f32 (`normalization.py:213-221`;
   `analysis.rs:146-157`).
3. **Bounds resolution — fixed calibration only.** Phase 2 uses
   `resolve_bounds_detailed`'s base path
   (`normalization.py:1059-1076`): manual Dmax/Dmin override their own end
   (`normalization.py:1073-1074`). No auto-analysis and no locked/roll-average
   mixing (Phase 4 non-goal; `ofx/src/normalize.hpp:9-19`).
4. **WP/BP offsets + per-channel trims** — floors += white-point offsets,
   ceils += black-point offsets, applied only when any is nonzero
   (`processor.py:140-152`; offsets from `per_channel_point_offsets`,
   `models.py:460-478`).
5. **normalize_log_image** — `(v − floor)/(ceil − floor)` per channel
   (`processor.py:154`; `normalization.py:652-659`; `analysis.rs:256-276`).

**Not applied** (and where it lives): no tone curve — the stage is affine in
log10 T; NegPy's characteristic curve is a later stage (`docs/PIPELINE.md:87-99`).
No paper/photometric response (Phase 3). No B&W grayscale collapse (Phase 3,
`processor.py:315-318`). No output OETF/display transform (§9). No input
flat-field, sensor unmix, crop or geometry (not ported; mission non-goals). No
metering at render time — metered quantities are carried metadata (§8).

Parity: the Rust kernels are the pinned NegPy kernels via `negpy_ffi`, so
per-element math is bit-identical by construction; offline differential runs
are max = p99 = 0.0 on every stage of every case (25 synthetic + 8 real-scan
cases — `docs/phase2/evidence/W-CORE/`, `docs/phase2/evidence/W-REAL/`,
mission evidence `validator-REAL-20261228/`).

## 5. Precision

- **Storage: float32.** NegPy's `ImageBuffer` is `NDArray[float32]`
  (`negpy/domain/types.py:8`); the kernels take and return f32
  (`analysis.rs:127-276`); the plugin renders float RGBA
  (`ofx/src/normalize.hpp:139-145`).
- **Arithmetic:** bounds resolution and WP/BP offsets run in f64 (NegPy Python
  floats; the port uses doubles, `ofx/src/normalize.hpp:42-44`), with f32 casts at
  kernel entry (bounds: `normalization.py:657-658`; matrix:
  `normalization.py:215`). The span guard compares |ceil − floor| in f64
  (`analysis.rs:260`), and the division itself runs in f64 before the f32
  store (`analysis.rs:269-273`; "Numba types the span float64 here",
  `analysis.rs:259`).

## 6. Process modes

- **Supported: C41 ("Color Negative") and BW ("B&W Negative")**
  (`models.py:14-18`; plugin param `processMode`,
  `docs/phase2/calibration-schema.md`).
- **Identical normalization in both:** same stages (§4), same bounds math,
  same polarity, same unbounded range.
- **Differences:**
  - *Crosstalk gating:* bundled profiles carry no film-process key and default
    to C41 (`models.py:249`), so in BW the gate (`normalization.py:183-186`)
    resolves no matrix and the unmix is skipped entirely.
  - *No neutral axis in BW:* NegPy publishes `neutral_axis_refs = None`
    (`processor.py:158-163`); in Phase 2 the axis is carried metadata only
    (§8).
  - *Three-channel output in both:* the grayscale collapse is
    PhotometricProcessor's job (`processor.py:315-318`), i.e. Phase 3.
- **E6/Transparency: unsupported.** Upstream it renders through the slide
  TRANSFER/POSITIVE path (`negpy/features/process/path.py:11-22`), which Phase
  2 does not port. The calibration schema rejects it with
  `UnsupportedProcessMode` and the `processMode` param offers only Color
  Negative / B&W Negative (`docs/phase2/calibration-schema.md`).

## 7. Alpha policy

NegPy images are H×W×3 float32 — no alpha channel (`negpy/domain/types.py:8`;
kernels chunk by 3, `analysis.rs:146-157`, `analysis.rs:256-276`). The plugin
renders float RGBA (stride 4): the RGB triples are processed and **alpha
passes through untouched**, in both the calibrated port and the uncalibrated
bit-exact pass-through (`ofx/src/normalize.hpp:139-145`;
`ofx/src/develop.hpp:53-57`). No premultiplication assumptions.

## 8. Clipping policy

- **No clipping in the interface.** The only floor is NegPy's input floor:
  open-log clamps below at 1e-6 (`analysis.rs:140-142` — +inf maps to 1 first,
  then NaN/−inf and anything ≤ 0 fall to the floor via `max(v, 1e-6)`). There
  is no upper clamp at any stage (`analysis.rs:126,254-255`).
- Negative and > 1 normalized values are data (§3). The Phase 2 host fixture
  has 8 patch entries with expected < 0 and 48 with expected > 1 under the
  committed calibration (80 entries, 50 unique patches;
  `fixtures/phase2/host/expected.json`).
- The plugin's Analyze *reports* out-of-range samples and never alters them:
  `diagNonFinite`/`diagLeZero`/`diagGtOne` counts plus per-channel clip
  fractions computed exactly as NegPy's `measure_clip_fractions`
  (`normalization.py:146-168`, ≥ 0.99 on linear values,
  `analysis.rs:1791-1815`) — `docs/phase2/calibration-schema.md`, "Analyze
  diagnostics"; `test_diagnostics` proves rendering is byte-unchanged.
- **Host export precision:** ExportFrame holds 10 real bits,
  `round(v·1023)·64`, clamped [0,1] (`docs/phase1/numeric-oracle.md:28-34`);
  out-of-range density cannot survive export (clamp flags recorded per patch
  in `result.json` `stepsS1.patchCompareNative`). The 1e-6 parity claim is
  offline only; host checks prove agreement at 10-bit export precision.

## 9. Display policy

- The normalized density is **not display-referred** and is not an image for
  viewing: 0 = densest calibrated black, 1 = thinnest calibrated white, with
  meaningful data outside [0,1]. **Never treat it as RGB, log, DWG, ACES,
  Cineon or any standard cinema log encoding, and never apply a display or
  output transform to it** (plan §5.5:
  `docs/actinic-development-plan-v5.md:192` — "Never label custom density as
  DWG, ACES or a standard cinema log curve"; `:196`). A flat-looking result is
  not a log gamma to be assigned (plan §5.5).
- Ordinary creative grading belongs in a correctly declared RGB domain after
  Phase 3's paper module (plan §5.5, `:196`); the Phase 2 interface carries
  density to that module.

## 10. Which Resolve tools are / are not safe on it

**Supported (evidence-backed):**

- The supported chain: unmanaged davinciYRGB / Full project, Actinic Develop
  as the node's effect, fixed calibration imported once. Proven: the no-plugin
  segment is identity to 0.0 levels (`result.json`
  `stepsS1.identityCheck`), calibrated renders match NegPy within 0.5061
  levels of 1023 (`stepsS1.patchCompareNative`, worst patch), repeated renders
  are byte-identical (`stepsS1.nativeRepeats`, sha `53581e9b…`), and the
  calibration persists with the source JSON absent (VAL-HOST-004).
- Timeline resolution changes via `Project.SetSettings`: renders follow the
  resolution with plugin scale `[1.0, 1.0]` (`result.json`
  `stepsS1.resolutions`; decision 12 characterization).

**Unsafe (VAL-HOST-006):** any color-managed pipeline — §2.

**Not characterized — do not rely on (no Phase 2 evidence):**

- Individual native grading tools (curves, wheels, LUTs, blurs, other OFX
  effects) applied downstream of the density output. Plan §5.5 warns native
  controls "may not behave as expected on non-colorimetric density data"
  (`docs/actinic-development-plan-v5.md:196`); dedicated exposure/filtration
  controls arrive with the Phase 3 paper module. Treat everything downstream
  of the plugin's density output as unverified until Phase 3 declares the
  paper path.
- Sub-window/tiled renders: none observed on this host (Phase 1: 0 of 1356
  render lines, `docs/phase1/README.md:180`); window invariance is proven
  offline (VAL-PORT-007).

## 11. Metadata Phase 3 needs (carried — pixels cannot carry it)

The interface stream is per-pixel; everything below is per-frame and must ride
beside it. Calibration JSON v2 carries them in the **`metrics`** object
(`docs/phase2/calibration-schema.md`, metrics row — these are the canonical
field names), persisted verbatim into the read-only **`carriedMetrics`** param;
Phase 2 math never reads them (`docs/phase2/calibration-schema.md`, mapping
table). The final bounds additionally live as the calibration params
themselves, so Phase 3 can recompute the normalization exactly.

| schema v2 field | content | NegPy source |
|---|---|---|
| `bounds.floors` / `bounds.ceils` | final normalized-to bounds (0 / 1 ends, after trims) | `processor.py:130,140-152` |
| `bounds.manual_dmax` / `bounds.manual_dmin` | manual end replacements (→ 0 / → 1) | `normalization.py:1073-1074`, `models.py:206-207` |
| `metrics.pre_trim_floors` / `metrics.pre_trim_ceils` | bounds before WP/BP trims (measurement basis for the neutral axis) | `processor.py:135,175` (`pre_trim_bounds`) |
| `metrics.anchor` | metered anchor (luma-source bounds) | `processor.py:169` (`metered_anchor`) |
| `metrics.textural_range` (2 numbers) | textural range | `processor.py:170` |
| `metrics.shadow_point` / `metrics.highlight_point` (3 each) | shadow / highlight points | `processor.py:171-172` |
| `metrics.neutral_axis` | mid/shadow/highlight axis + scalars (numbers-only nested array; None in BW) | `processor.py:158-163` (`neutral_axis_refs`), tuple shape `models.py:345-349` |

Pre-trim bounds must come from `metrics`: the WP/BP trims are baked into the
final bounds (`processor.py:135-152`), so the pre-trim values are not
recoverable from them. Phase 3 uses these to place paper exposure/filtration
and per-channel normalization transfer (plan §5.5).

## 12. Version and stability

Interface version 1 (this document), frozen together with the plugin param ids
(`paramSchemaVersion` 1; `.drp` template binding, VAL-HOST-005). Anything that
changes polarity, range, stage order, precision, process-mode semantics or the
`metrics` field names requires a new interface version and a
`paramSchemaVersion` bump.
