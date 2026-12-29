# Actinic — Photographic Negative Development for DaVinci Resolve

**Development plan and engineering handoff**  
**Revision 5:** December 15, 2026 (supersedes Revision 4) · **Status:** Proposed architecture; not implemented or validated

## Project identity

- **Project name:** Actinic
- **Repository name:** `actinic` (under the project owner's GitHub account; no dedicated organization required)
- **Tagline:** A node-based digital darkroom.
- **Description:** Open-source photographic negative development and paper rendering for DaVinci Resolve, powered by NegPy.
- **Naming rationale:** Actinic refers to light capable of inducing photochemical reactions, reflecting the project's photographic foundations without tying its identity to a particular implementation.
- **Component names:** Actinic Develop (Negative Developer OFX), Actinic Paper (photographic paper and Digital rendering), and Actinic Roll (optional Roll Analyzer).
- **Domain:** To be selected and registered if needed; no specific domain is committed.

Actinic is an independent downstream integration, not an official NegPy or Blackmagic Design product. The naming decision does not change the upstream-first policy, technical scope, or licensing requirements.

## 1. Executive summary

> **NegPy for people who prefer nodes.** Same darkroom, different editing paradigm.

**Product rationale (user-confirmed):** The user has now used NegPy and reports excellent results. The unmet need is not negative conversion quality, but a preference for Resolve's node-based editing and library management over NegPy's linear-history-style workflow. This is a firsthand user observation, not a controlled image-quality benchmark. The project is an alternative host integration, not a competing color science engine or a proposal to redesign NegPy itself. Rather than wait for or contribute a node editor to NegPy, reuse its processing in an established node-based environment.

**Governing priority: feature parity before innovation.** Faithful NegPy output and meaningful, independently controllable Resolve stages are the initial measures of success. Do not make new photographic algorithms prerequisites for the MVP. Preserve the original application as the reference oracle; prefer direct reuse of its core, profiles and LUTs to translating or replacing them.

**Upstream-first policy:** NegPy remains the photographic processing foundation; this project is a Resolve integration. Propose general-purpose improvements to NegPy upstream, including reusable core interfaces, rather than creating a permanently divergent color science engine. Keep host-specific code downstream. Maintainer acceptance is not assumed; see §17.

Build a modular, non-destructive negative development system for DaVinci Resolve, bringing NegPy's automatic density analysis, roll calibration and photographic paper rendering into Resolve's existing photographic editing environment. Use NegPy as the primary mathematical reference for both Digital and photographic paper rendering. Add Filmeon-inspired corrections only where the audit establishes a genuine gap; explicit scene reconstruction is an optional extension, not a second mandatory engine.

The intended product consists of:

1. **Actinic Develop (Negative Developer OFX):** a native Resolve effect for automatic single-image analysis, manual sampling, calibration import and negative processing.
2. **Actinic Roll (Roll Analyzer):** an optional external utility, initially Python-based, adapting NegPy's multi-image statistics, outlier rejection and illumination-based scene grouping.
3. **Actinic Paper (Photographic Paper):** a separate DCTL or OFX effect reusing NegPy's existing rendering engine, including Digital mode and compatible photographic paper profiles.
4. **Optional scene reconstruction:** a separate processing mode or effect informed by Filmeon, for scene-linear grading and HDR.
5. **Optional Resolve integration scripts:** convenience tools for node creation, calibration assignment and grouping, without making assumptions about the user's library organization.

The central product requirement is that a photographer can develop one negative entirely inside Resolve, or analyze an entire roll externally and import only small calibration files. Neither workflow should require rendering intermediate positive images. Resolve remains responsible for library management, albums, creative grading, local corrections and output.

## 2. Motivation and justification

### 2.1 Photographic philosophy

Aaron Buchler's [Scanning Color Negative Film](https://abpy.github.io/2023/08/20/color-neg.html) emphasizes the historical relationship between negative film and photographic paper. Color negative film was engineered as an intermediate in a reproduction system, not as a finished image. The paper contributes contrast, color and the final tonal response.

There are three useful rendering objectives:

- **Print-oriented development:** model the negative-to-paper relationship, preserving the photographic reproduction system as a coherent whole.
- **Neutral digital rendering:** use NegPy’s Digital profile without a particular physical paper stock’s color character. This is not necessarily a calibrated estimate of scene exposure.
- **Scene reconstruction:** estimate original scene exposure from film density, then render through a digital output transform. This is valuable for scene-referred grading and HDR, but not a prerequisite for a faithful print-oriented result.

Neither is universally more accurate: accuracy depends on whether the target is the original scene, a particular optical print, or an intended creative interpretation. There is no single canonical optical print; paper, filtration, exposure, chemistry and viewing conditions all matter.

### 2.2 Why NegPy is the primary foundation

NegPy is not merely philosophically inspired by darkroom printing. Its documented pipeline contains actual photographic paper models and stock profiles, plus statistical density normalization, automatic color analysis, roll/scene analysis, scanner calibration and multiple export modes. The highest-value capabilities to preserve are automatic density balance and multi-image calibration, not just the paper looks. NegPy already provides density crosstalk mixing, custom matrix profiles, documented ColorChecker fitting, adjustable toe/shoulder and a Digital rendering profile. These are baseline reuse targets, not features to reinvent. The precise implementation and availability must be checked at a pinned revision.

Using NegPy solely to export corrected linear negatives would retain acquisition corrections but discard much of its automatic development intelligence. Using its Flat or Print export as a positive intermediate is a useful low-effort alternative, but locks in some conversion choices and adds another image file per photograph. Flat is a custom normalized-density representation, not automatically Cineon, DaVinci Intermediate or calibrated scene-linear RGB.

### 2.3 Why Resolve is the host

The project is justified by the integration of negative development with Resolve's Photo page, albums/bins, node-based grading, shared nodes, PowerGrades, masks, color management, third-party effects and existing creative workflows. NegPy already provides organization and non-destructive editing; the distinction is depth, extensibility and control over processing order, not a blanket absence of editing features in NegPy.

The plugin should enable adjustments before or after paper rendering, alternative interpretations of a single negative, consistent technical calibration across images, and reuse of existing creative grades. Do not rebuild Resolve's library, grading, masking, noise reduction, retouching or export functions.

### 2.4 Why nodes rather than a linear editing history

The distinction is the editing paradigm, not whether NegPy is non-destructive. Resolve provides a graph in which users can bypass and compare operations, reorder compatible stages, branch into parallel nodes or layer mixers, apply masks and selective adjustments, share technical calibration, and keep creative looks separate from negative development. Album and library management are an equally important part of the motivation. Do not create a new node editor or photo catalog inside NegPy or the plugin.

Expose independently controllable **meaningful** stages, not necessarily a separate node for every mathematical operation. The minimum useful separation is calibrated negative development and Digital/paper rendering, with a defined interface between them. Additional nodes for scanner correction, filtration or color mixing may be useful where the audit establishes stable boundaries. Arbitrary reordering is not always mathematically valid; document each stage's expected input/output domain and permitted placement. Resolve's normal RGB tools cannot be assumed to behave correctly on normalized density data.

### 2.5 Alternatives and competitive baseline

| Approach | Strength | Limitation for this project |
|---|---|---|
| NegPy alone | Existing integrated darkroom and analysis | Less flexibility than Resolve's modular grading environment |
| NegPy Flat/Print → Resolve | Available without new plugin | Baked conversion, intermediate storage, encoding considerations |
| NegPy Linear → Filmeon DCTL | Acquisition correction plus native inversion | Loses NegPy automatic density/roll balancing unless separately transferred |
| Filmeon DCTL | Native, editable scene reconstruction | Manual calibration and Resolve picker limitations |
| Filmeon web → Resolve | Roll-oriented workflow, independent interface | Current export encoding and algorithm changes not independently verified |
| Proposed OFX + optional analyzer | Native automatic development plus portable roll calibration | Engineering, validation and maintenance effort |

Before significant implementation, audit existing negative conversion OFX projects and reusable emulsion engines. Stop or reduce scope if an existing maintained solution meets the core requirements.

## 3. Scope and user workflows

### 3.1 Single image (no external utility required)

1. Import a suitable negative scan into Resolve.
2. Add Negative Developer OFX to a node receiving the expected linear scanner data.
3. Click **Analyze Image**. Estimate density bounds, channel balance, neutral references and other supported parameters; display confidence or warnings.
4. Store and lock the resulting calibration. Allow manual overrides or explicit reanalysis.
5. Select calibrated density output and the Digital or photographic paper rendering profile; optional scene reconstruction is a later alternative.
6. Continue with the user's normal Resolve grading and album workflow.

### 3.2 Entire roll (optional external analysis)

1. Select a folder or explicit list of scans in Roll Analyzer; no dependence on a particular directory naming convention.
2. Run per-frame analysis, roll aggregation, outlier rejection and illumination-based scene grouping.
3. Review the results; allow users to exclude frames, correct grouping or select references.
4. Export a versioned calibration JSON with roll, scene and frame-level data.
5. In Resolve, add the OFX, click **Load Calibration**, browse for the JSON, and select roll, scene or individual frame scope.
6. Apply the node to photographs using the user's preferred groups, shared nodes or copied grades. Optional scripts may automate this later.

### 3.3 Shared single-image calibration

Analyze a representative frame in Resolve, lock its calibration and copy/share it across compatible images. This is a useful intermediate workflow for a few photos under similar conditions. Do not claim it is equivalent to full-roll analysis.

### 3.4 Manual mode

Allow direct numeric entry and high-precision area sampling of film base and neutral references where available. A visible border sample is a measurement of developed unexposed film; an inferred baseline from image statistics is not necessarily physical D-min. Distinguish those in the UI and data model.

### 3.5 Non-goals

No compulsory external preprocessing for already suitable scan data; no mandatory media pool, album, timeline or grouping scheme; no live cloud service; no required full-resolution positive intermediates; no new catalog or general-purpose photo editor. Do not require scene reconstruction for print rendering. Do not promise every scanner correction can be performed in an OFX receiving already decoded images. E6/transparency (slide) development is out of scope for the initial phases and is a candidate standalone module after Phase 3, using NegPy's separate slide pipeline (see the §8 deferred scope register).

## 4. Architecture

```mermaid
flowchart TD
  S[Original negative scans] --> A[Resolve OFX: analyze current image]
  S --> R[Optional Roll Analyzer: multi-image statistics]
  R --> J[Versioned calibration JSON]
  J --> L[OFX: load and embed calibration]
  A --> C[Shared calibration model]
  L --> C
  M[Manual references] --> C
  C --> N[Negative Developer: density and dye correction]
  N --> P[Print-ready density representation]
  N --> E[Optional scene reconstruction]
  P --> Q[NegPy-derived Digital or paper rendering module]
  E --> W[Scene-linear or declared working-space RGB]
  Q --> G[Resolve creative grading and output]
  W --> G
```

### 4.1 Processing boundaries

| Component | Responsibility | Proposed technology |
|---|---|---|
| Reference implementation | Ground truth for mathematical comparisons | Pinned NegPy implementation, including native core and fixtures |
| Common analysis core | Deterministic single-image measurements | Prefer reuse of compatible NegPy Rust core; C ABI or tested port if needed |
| Roll Analyzer | Multi-image aggregation, scene clustering, review, export | Python initially |
| Negative Developer | Single-image analysis, import, persistent calibration, negative processing | C++ OpenFX |
| Paper module | NegPy Digital and paper curves, color profiles and rendering | DCTL if sufficient; OFX otherwise |
| Reconstruction module | Filmeon-inspired film response inversion | OFX or DCTL, subject to input/output contract |
| Optional scripts | User-invoked Resolve setup and assignment | Resolve Python/Lua API where supported |

Start with the pinned NegPy implementation as the reference. Current documentation indicates a Rust `negpy_core` and GPU shaders; the earlier Python-only assumption is obsolete. Audit the actual language boundaries, APIs, GPU pipeline, bindings, ownership/threading, dependencies, licensing and build targets. Prefer a shared reusable core (potentially Rust exposed through a C ABI to a C++ OFX wrapper and existing Python bindings to the analyzer) if feasible. Do not choose a C++ rewrite until reuse has been evaluated. Keep the reference implementation and golden fixtures to prevent divergent analysis behavior.

### 4.2 Why OpenFX rather than a single DCTL

DCTLs are excellent for pixel mathematics and native GPU rendering. Texture sampling permits neighborhood access, but global percentile calculations, multi-pass analysis, persistent calibration, arbitrary JSON parsing and file browsing are awkward or unavailable in ordinary DCTL workflows. A DCTL cannot inspect an entire media pool to group photographs.

OpenFX offers file-path parameters, push buttons, persistent instance parameters, image access and richer host integration. However, availability in the standard does not prove Resolve implements every feature. Confirm actual behavior on the Photo page and Color page before committing. Host-provided file selection is preferred; a manual path entry or another supported import mechanism is an acceptable fallback. A generated calibrated DCTL or LUT remains a contingency, not the primary architecture.

## 5. Mathematical and color pipeline

### 5.1 Acquisition and linear data

Use black-level-corrected, linear scanner RGB. A RAW or TIFF extension alone does not establish linearity. Avoid automatic tone curves, camera looks and undocumented channel mixing before inversion. Define how source decoding, exposure normalization, white balance, clipping and color management interact with the effect.

NegPy's acquisition capabilities (flat fields, compatible narrowband/trichrome capture, sensor crosstalk, alignment, lens correction and infrared dust handling) are valuable but are not all native OFX responsibilities. Reuse externally when necessary. A conventional white-light camera scan must not require special RGB or IR hardware. Only apply sensor corrections appropriate to the acquisition setup. Prevent double correction.

### 5.2 Density model

For normalized transmittance T, optical density D = -log10(T). Multiplicative light changes become additive in density space. Where measured film base B and scanner offsets are available, a simplified corrected transmittance is (S - O)/(B - O), with appropriate handling of invalid, clipped or near-zero values. This expression illustrates the concept; the exact NegPy ordering and normalization must be audited and reproduced rather than replaced by this example.

White balance / channel offset and channel contrast / density slope are separate corrections. Two neutral references can constrain a straight-line balance; multiple calibrated exposure steps are needed to characterize nonlinear toe and shoulder accurately. Sensor-space mixing and density-space dye mixing are not interchangeable. Apply each in its documented domain and order.

Flare is additive unwanted light and disproportionately affects dense negative areas (positive highlights). Hardware shielding remains preferable; software correction must not be confused with film shoulder modeling. No equivalent additive optical glare correction was identified in the NegPy documentation review; this is a provisional gap, not proof of absence. Verify the source first. If absent, implement an optional Filmeon-inspired correction in linear scanner space **before density conversion and automatic analysis**, consistently in both the analyzer and OFX. Default to disabled/zero correction for NegPy parity. Distinguish sensor black offset, optical flare and film shoulder; avoid unstable subtraction, flag invalid samples, and validate against measured targets. A constant per-channel offset is only an approximation to spatially varying flare. Noise-aware reconstruction remains a later extension.

### 5.3 NegPy analysis to preserve

Audit the pinned implementation of percentile-based density statistics, chroma/neutral filtering, region/block measurements, manual median sampling, luminance versus channel ranges, outlier rejection and confidence measures. Preserve the precise behavior rather than implementing generic auto levels. Scene grouping concerns estimated illumination relationships, not semantic subject recognition. A sunset or predominantly green scene must not automatically be forced neutral. Provide overrides and preserve meaningful scene color differences.

### 5.4 Three alternative render paths

**Digital path (baseline):** use NegPy’s Digital profile, preserving its documented neutral dye matrix and default tonal response, without simulating a named physical paper stock. The documentation describes linear-light processing and Adobe RGB encoding/output assumptions; verify exact primaries, white point, transfer function, LUT ordering and clipping from code. Adobe RGB is a color representation, not proof of scene-linear reconstruction. Do not assign a cinema log gamma merely because the result appears flat. Digital and Paper should share the same rendering module where practical.

**Print-oriented path:** NegPy-derived normalized density → paper exposure/filtration and dye response → print-referred positive → declared output color management. Preserve the existing paper model before extending it. Its documented capabilities include characteristic curves, toe/shoulder, D-min/D-max, filtration, paper contrast controls and stock-specific color transforms; some profiles use spectral-data-derived LUTs. Exact availability and dependencies vary by version and stock and must be checked against source.

**Scene-reconstruction path:** calibrated density → film response inversion → estimated scene-linear RGB → optional DWG/Intermediate encoding → creative grading/output transform. Within a straight-line film response, E = 10^((D - D0)/gamma) up to a reference scaling, with gamma the film density slope. Real film curves and spectral mixing complicate this. A statistically normalized density is not automatically enough to reconstruct calibrated original exposure: retain density scale, channel slopes, reference exposure and any relevant transformations, and explicitly label approximate reconstruction. Do not simply apply scene reconstruction followed by a paper model designed for negative density. A different, explicitly calibrated scene-to-print model would be needed for that chain.

### 5.5 Interface between effects (critical)

Define a versioned intermediate representation before splitting the paper engine from negative development. Specify:

- Density polarity, units, channel basis, offsets and scale; whether normalized values can exceed nominal bounds.
- Which dye/crosstalk matrices and filtration stages have already been applied; ordering and precision.
- How paper parameters and per-channel normalization are transferred if required by the downstream module.
- Whether the representation is raw density, encoded density or true colorimetric RGB. Never label custom density as DWG, ACES or a standard cinema log curve.
- Input/output color primaries, white point and transfer function for colorimetric outputs; handling of negative and >1 values.
- Alpha policy, clipping policy and display transform policy.

Resolve native grading controls may not behave as expected on non-colorimetric density data. Provide dedicated exposure/filtration controls before paper rendering, and document which native tools are safe there. Ordinary creative grading should occur in a correctly declared RGB domain. Avoid automatic color management treating the density transport as an ordinary image and avoid double tone mapping after paper simulation. Test managed and unmanaged projects.

## 6. Calibration interchange and persistence

Use JSON as the canonical portable data format, not a baked LUT. One file may contain an entire roll plus multiple scenes and frames. The following is an illustrative schema sketch, not an assertion of NegPy's internal API or final field set:

```json
{
  "schema_version": 1,
  "analysis_engine": {"name": "negpy-derived", "revision": "PINNED_COMMIT"},
  "roll_id": "roll-024",
  "input": {"representation": "linear_scanner_rgb", "scanner_profile_id": "scanner-a"},
  "roll": {
    "film_base_rgb": [0.82, 0.46, 0.21],
    "film_base_method": "measured",
    "density_min": [0.12, 0.34, 0.68],
    "density_max": [1.64, 1.91, 2.18]
  },
  "scenes": [{"id": "s01", "label": "Daylight", "frame_ids": ["f001"], "parameters": {}}],
  "frames": [{"id": "f001", "filename": "scan001.tif", "scene_id": "s01", "parameters": {}}]
}
```

Numbers are invented examples. Derive the actual fields from the code audit and preserve sufficient data for deterministic rendering, not just summaries. Include provenance, algorithm version, units, acquisition assumptions, analysis ROI, optional confidence/warnings, scope and override precedence. Frame identifiers must tolerate renaming and duplicates; filename matching may be offered but must not silently guess. Consider hashes or user-assigned identifiers where appropriate. Support explicit manual selection regardless of metadata availability.

**Persistence:** import and validate the file, copy the effective calibration into persistent OFX project parameters/private serialized state supported by Resolve, and render from that snapshot. Retain provenance and provide an explicit Reload button. Projects should reopen without the original JSON; moving or editing the external file must not silently change existing grades. Test copy/paste, shared nodes, PowerGrades, project export/import and restart. Do not assume plugin private state is portable until verified.

**Security/robustness:** validate schema versions, numeric types, finite values, sensible bounds, matrix dimensions and input compatibility; reject malformed files gracefully. Do not execute code or load arbitrary paths specified by JSON. Use deterministic migration or clear incompatibility errors.

## 7. Plugin UX and workflow integration

The Negative Developer should expose three calibration modes: **Automatic (current image)**, **External (roll/scene/frame)** and **Manual**. All populate the same internal calibration model. Separate Analyze, Load Calibration, Reload and Reset actions from ordinary grading controls. Show current calibration scope, provenance, input compatibility and warnings; provide advanced numerical controls and diagnostic views as feasible. Analysis is an explicit operation, not an automatic recalculation on every render or grade change.

A host-supported file browser is sufficient. A fully automated transfer is desirable but not a condition of success. If the user needs to click a button, choose a JSON and select a scene, that is an acceptable workflow. One installed plugin should serve every roll; avoid generating new binaries or DCTL files for every calibration in the preferred solution.

Resolve can use a single color group membership per clip, so roll, scene and album scopes should not be assumed to map one-to-one to groups. Users may use groups, shared nodes or individual grades however they prefer. Optional scripts should operate only on explicitly selected images/albums, preview the proposed changes and avoid overwriting existing grades without consent. Test applicability of the scripting API specifically to still-photo workflows; do not assume timeline APIs expose Photo page albums or arbitrary OFX parameters.

### Example node arrangements (not mandatory)

- Print: linear scan → Negative Developer (density mode) → dedicated print exposure/filtration → Paper → color-space management → creative nodes → output.
- Scene: linear scan → Negative Developer (calibration + scene reconstruction) → DWG/Intermediate or another declared grading space → creative nodes → output.
- Shared calibration: a group or shared node stores common development parameters; individual nodes provide frame-specific adjustments in the appropriate processing domain.

The user controls where paper simulation is applied and may bypass or replace it. Ensure bypass behavior is intelligible: bypassing a paper module while receiving custom density does not automatically yield a usable scene-linear positive.

## 8. Development milestones and acceptance gates

**Revised priority order:** (1) audit and pin NegPy, (2) determine direct engine reuse and establish a reference harness, (3) prove host feasibility and numerical parity with fixed calibration, (4) expose independently controllable node stages and verify split-versus-integrated equivalence, (5) integrate native image analysis and optional roll analysis, (6) optimize and package, (7) consider enhancements. The host feasibility spike remains an early risk-reduction task; it is not permission to build a replacement engine before auditing reuse. Early manual calibration is a development harness, not the desired finished workflow.


### Phase 0 — Source audit and build decision

**Execution status (updated December 20, 2026):** NegPy reuse, Spektrafilm OFX source review and the dependency/asset license inventory are implemented with pinned evidence. CPU reference results reproduce and direct Rust reuse works. Initial host is Linux x86_64 with Resolve Studio 21.2 build 6; capture is on a separate Windows/Coolscan 8000 ED machine. Specific asset-provenance exceptions remain; the reusable-engine discussion has been posted (see §17.3.1), and the licensing follow-up is deferred; no full exit-gate pass is claimed. See [Phase 0 audit](phase0/README.md).

Use the detailed audit register in §15 as the required starting checklist. Resolve the overlap between NegPy and Filmeon before allocating implementation work. The user already accepts NegPy output as the photographic baseline. Digital-versus-Filmeon grading experiments concern optional scene reconstruction and are not prerequisites for this integration; do not prioritize an independent reconstruction engine merely because the products use different terminology. Preserve later Actinic-versus-NegPy numerical parity and real-scan workflow tests.

**Tasks:** pin reproducible commits/releases of NegPy, Filmeon and relevant OFX examples. Inspect licenses, dependency trees, profile/LUT provenance, exact analysis and rendering functions, and how parameters flow between them. Audit existing alternatives (ColorNegInvert, OpenEmulsion, Spektrafilm and AgX Emulsion) for actual negative-specific features, availability and reuse rights. Document scanner, operating system and Resolve version targets; do not assume a particular user's hardware. Establish a reference fixture set and capture expected outputs from the original tools. At the pinned Filmeon revision, encrypted DCTLs and restrictive use-only terms block source inspection and code reuse. Limit comparison to public documentation and permitted executable tests unless a separately licensed inspectable version is obtained.

**Exit gate:** a source-level map naming actual functions and files, a dependency/license inventory, reproducible reference results and a go/no-go decision. If a maintained existing plugin provides the required features, prefer integration over reimplementation. The completed source review supports Actinic with NegPy as its engine; Spektrafilm OFX is a possible infrastructure reference and does not establish a NegPy-equivalent replacement. A Digital-versus-Filmeon aesthetic comparison and alternative-plugin host trial are not required to approve that engine decision. The license inventory records verified grants and specific unresolved asset-provenance exceptions. Resolve behavior remains Phase 1 work; final packaging choices and upstream coordination must be recorded explicitly before claiming their gates passed.

**Upstream coordination gate:** Review NegPy contribution guidance and open issues at the pinned revision, approach the maintainer with a small reusable-core/interface proposal, and record the response or lack of response. Do not block the independent host feasibility spike on upstream acceptance. See §17 for contribution and fallback policy.

### Phase 1 — Minimal OFX host feasibility spike (highest engineering priority)

Build a minimal pass-through CPU effect using the OpenFX SDK/support library. Verify installation and execution on the target Resolve version, including the Photo page. Add a file-path parameter or host-supported selection UI, parse a tiny test JSON, store numeric parameters persistently, and apply a visibly measurable transformation. Test project restart, copied grades, shared nodes and offline operation after moving the source JSON.

Prototype explicit full-image analysis: determine whether the host permits fetching the complete upstream image in an appropriate action/context, what region of definition and render scale are available, and whether the image contains the intended pre-crop sensor values. Handle tiled renders, proxy/resolution changes and concurrent render calls. Analysis must not mutate persistent parameters from unsafe render callbacks; use host-supported analysis/instance-change mechanisms. Do not depend on a custom viewer overlay until host support is demonstrated.

**Execution status (December 20, 2026):** The minimal CPU-only OpenFX plugin ("Actinic Develop Spike") is built, unit-tested, installed and validated on Linux x86_64 with Resolve Studio 21.2.2 build 9 (Phase 0 recorded 21.2.0 build 6). All three exit-gate items — calibration file import, persistent snapshot, and reliable full-image analysis access — are verified with evidence-backed verdicts; no fallback was required. Host behaviour is characterized: no host file browser (typed paths, incl. spaces/unicode), Photo page supported, shared nodes auto-lock on save and silently ignore Import while locked, fetched analysis pixels are post-sizing/post-upstream, and no sub-window renders were observed. See [Phase 1 findings](docs/phase1/README.md).

**Exit gate:** verified file import, persistent snapshot, and reliable analysis access (or a documented fallback). If full-image access fails, retain external single-image analysis and manual calibration; if import fails, investigate alternate path entry, LUTs/generated DCTLs or supported scripting. Do not spend heavily on a full port until these constraints are known.

### Phase 2 — Core negative conversion OFX

Prefer direct reuse of the audited NegPy core; port only when reuse is impractical. Establish a standalone reference harness and then integrate density conversion, normalization, crosstalk and documented development controls with fixed manual or fixture calibration (import prototype from Phase 1). Start with a straightforward CPU reference and a clean pure-math library; preserve the exact numerical operation order. Implement the agreed intermediate density interface. Add safeguards for clipped channels, invalid samples and out-of-range values, and explicit input-space documentation.

**Execution status (updated December 28, 2026):** Implemented and validated on Linux x86_64 with Resolve Studio 21.2.2 build 9. The pinned NegPy normalization stage (pin `95003af8…`) runs through the `negpy_ffi` staticlib over the pinned Rust kernels plus a pure C++ port of the Python orchestration (`ofx/src/normalize.*`); offline differential parity against the Phase 2 goldens is bit-exact — 25/25 synthetic cases and 8/8 real-scan cases (4 user scans), every stage, resolved bounds and effective crosstalk matrix at max = p99 error 0.0 against the declared abs 1e-6 + rel 1e-6 tolerance. The plugin is renamed **Actinic Develop** (`org.actinic.Develop`); Phase 1 spike test projects break (accepted, decision 5). Calibration schema v2 import, the full manual control set, uncalibrated pass-through and Analyze diagnostics are validated; the JSON→params→render cross-check reproduces every golden config bit-exactly. Host runs (GUI mode; `-nogui` no longer connects on this host) verify load, pass-through, calibrated renders within the 10-bit export tolerance, byte-identical repeats, native/2×/0.5× resolution changes and calibration persistence without the source JSON; managed projects are characterized as not transporting density (VAL-HOST-006). Resolve 21.2.2 b9 never sends render scale ≠ 1 — resolution changes alter only the render window — so render-scale invariance is proven offline (VAL-PORT-007) and host scale/window observations are recorded as characterization only. No Phase 2 leg ended blocked; deferred and dropped items are recorded in the deferred scope register below. See [Phase 2 README](phase2/README.md).

**Exit gate:** reference NegPy intermediate arrays match the port within agreed numerical tolerance across synthetic and real cases. Resolve output is stable across tile sizes, render scales and repeated renders. No creative tone curve is implicitly introduced.

**Deferred scope register (decision 8):** every Phase 2 non-goal that will be done later, one row each. NegPy pointers refer to the pinned checkout `cache/phase0/negpy` at pin `95003af8f82a1f9e2fc284b3456f0b4cbff2e667`; "—" marks items with no NegPy-side source (host or release concerns).

| Deferred item | Deferred by / reason | Target | NegPy pointer (pin 95003af) |
|---|---|---|---|
| Metering metrics computed (anchor, textural range, shadow/highlight points, neutral axis, pre-trim bounds) | Decision 3 — carried in the calibration schema/interface only; the Phase 2 render uses fixed calibration and no image statistics | Phase 3 | `negpy/features/exposure/normalization.py:430` (measure_anchor_from_log), `:487` (measure_textural_range_from_log), `:1059` (resolve_bounds_detailed pre-trim bounds); `negpy/features/exposure/processor.py:156-163` (neutral axis) |
| Automatic bounds analysis (bounds from image statistics) | Plan text — Phase 2 uses fixed calibration only | Phase 5 | `negpy/features/exposure/normalization.py:774` (analyze_log_exposure_bounds_from_log) |
| PhotometricProcessor controls (density, grade, CMY, toe/shoulder, paper, Digital) | NegPy Digital/paper rendering is the Phase 3 module | Phase 3 | `negpy/features/exposure/processor.py:187` (PhotometricProcessor) |
| B&W grayscale collapse to a single channel | Decision 7 — the Phase 2 B&W mode keeps three channels; grayscale collapse belongs to the photometric renderer | Phase 3 | `negpy/features/exposure/processor.py:222` (PhotometricProcessor.process) |
| Managed-project density transport | VAL-HOST-006 characterization: the managed pipeline transforms values (calibrated patch delta up to 524 levels, no-plugin 109); the supported mode is unmanaged DaVinci YRGB / Full | Phase 3 | — (host finding; docs/phase2/density-interface.md) |
| Locked/roll-average bounds (`use_luma_average`, `use_color_average`, `mix_luma_color_bounds`) | Roll analysis is Phase 4 | Phase 4 | `negpy/features/exposure/normalization.py:840` (mix_luma_color_bounds), `:1067-1075` (locked toggles) |
| Host tiling / sub-window renders | Resolve 21.2.2 b9 sent no sub-window renders (Phase 1 census; the Phase 2 harness records render windows); the plugin declares no tile support (`setSupportsTiles(false)`); tile invariance is proven offline (VAL-PORT-007) | Phase 6 | — (`ofx/src/actinic_plugin.cpp:465`) |
| GPU acceleration | CPU-only Phase 2; CPU correctness first (plan Phase 6) | Phase 6 | — |
| Windows platform | Linux-only Phase 2 | Phase 6/8 | — |
| Packaging/distribution, incl. the GPL-3.0-only `negpy_core` static link | Decision 6 — development only, no distribution claim | Phase 6/8 | — |
| Photo page re-verification | Verified in Phase 1; host-facing behavior is unchanged apart from the plugin id; not required by the Phase 2 gate | Phase 6/8 | — |
| Plugin log path `~/.local/share/actinic/phase1.log` | Cosmetic Phase 1 leftover in the filename; the sealed Phase 2 plugin keeps it, so the rename waits for the next plugin seal | Subsequent releases | — (`ofx/src/log.cpp:27` default path) |
| Host render scale ≠ 1 | Decision 12 — Resolve 21.2.2 b9 never sends render scale ≠ 1 (native/2×/0.5× resolution changes alter only the render window; superScale = 2 and the timeline proxy settings had no effect), so it cannot be exercised on this host; invariance is proven offline (VAL-PORT-007); re-characterize on hosts that send scale ≠ 1 | Subsequent releases | — |
| WP/BP offset & trim param range ≠ import range | Found by post-mission review (2026-12-29): the OFX params accept ±20 (`kDensityMin/Max`, `ofx/src/develop_params.hpp` `point()`; slider shows ±0.25) while schema v2 import rejects values outside ±0.25 (`kPointOffsetMin/Max`, `ofx/src/calibration.cpp`). Math is valid at any value; only manual entry and import disagree. Fixing changes plugin source and requires host re-runs, so it rides with the next plugin change | Phase 3 | `negpy/features/process/models.py:228-236` (no numeric limit in ProcessConfig; NegPy UI sliders ±0.25) |
| Sensor/CFA unmix | Acquisition concern; Phase 2 receives already-decoded scanner RGB | Subsequent releases | `negpy/features/process/sensor.py:1-4` (SensorUnmix) |
| Flat-field | Acquisition concern | Subsequent releases | `negpy/features/flatfield/logic.py:50` (GainEntry) |
| IR/dust removal | Acquisition concern | Subsequent releases | `negpy/features/retouch/logic.py:236` (_dust_stats_px) |
| Fade restoration | Upstream NegPy feature outside the normalization stage | Subsequent releases | `negpy/features/process/fade.py:52` (resolve_fade_matrix) |
| Geometry/crop | Acquisition concern | Subsequent releases | `negpy/features/geometry/processor.py:15` (GeometryProcessor) |
| User crosstalk profile files | Phase 2 accepts only the bundled pinned profiles (table generated from `crosstalk/*.toml`); the schema rejects path loading | Subsequent releases | `negpy/services/assets/crosstalk.py:149` (user `crosstalk_dir` scan) |
| ColorChecker/known-target crosstalk fitting (§15.3) | Upstream-fitting concern | Subsequent releases | `negpy/features/process/chart.py:272` (fit_chart_matrix) |
| E6 / Transparency (slides) | User-accepted Phase 2 non-goal (2026-12-21); separate NegPy pipeline | New module after Phase 3 | `negpy/features/process/path.py:11-22` (render_path TRANSFER/POSITIVE); `negpy/features/transparency/processor.py:59,170` (TransparencyBaseProcessor, TransferProcessor) |

Dropped, not deferred: the calibration schema v1 (Phase 1 spike gain/offset format) — import rejects it with a distinct "unsupported Phase 1 spike format" error (decision 5); and the spike plugin id `org.actinic.DevelopSpike` — removed by the rename, and `ofx/install.sh` removes a leftover spike bundle.

No Phase 2 leg ended blocked. Two legs were blocked mid-mission and cleared before handoff: real-scan parity was blocked at its precondition (no user scans) until 2026-12-28 and now passes (VAL-REF-003/VAL-PORT-002), and VAL-HOST-003 was blocked under the pre-amendment render-scale wording and passes under the 2026-12-28 amendment (decision 12).

### Phase 3 — NegPy Digital and paper rendering module

First establish complete integrated NegPy Digital/Print parity using fixed calibration, then split the renderer into independent nodes and verify equivalent output with no intervening edits. Make Digital profile parity a baseline acceptance criterion alongside named paper profiles. Verify toe/shoulder controls, channel-specific response, dye matrix/LUT placement and output encoding. Preserve the existing rendering math; do not conflate it with inverse film-response correction.

Audit and port existing paper curves, stock definitions, filtration, spectral/color transforms and LUT sampling. Establish the minimal subset needed for color paper first, then add other stocks, B&W, split-grade or pre-flashing if desired and supported. Start with NegPy's own render ordering. A DCTL may suffice for fixed mathematical operations/LUTs; choose OFX if profile selection, custom file import, state or cross-platform requirements warrant it. Reuse lawful data rather than fitting new paper profiles prematurely.

**Exit gate:** split negative + paper modules reproduce the pinned NegPy Print output for supported stocks with equivalent settings and output encoding. Verify no unintended gamut conversions, clipping or second contrast curve. Provide usable exposure/filtration adjustments and document the safe inter-module representation.

### Phase 4 — Reference analysis and portable roll utility

Adapt NegPy's actual analysis implementation (Python and/or Rust/native core as established by audit) rather than substitute generic histogram stretching. Separate image loading/preparation from analysis, make ROI/crop exclusions explicit, expose roll/scene/frame results and export canonical JSON. Provide a minimal CLI first; add a folder picker and review GUI after behavior is stable. Include confidence, outliers and manual regrouping where supported. Avoid reimplementing the entire NegPy application.

**Exit gate:** identical input arrays yield equivalent reference per-image statistics and roll/scene parameters; repeated runs are deterministic; JSON validates and can be consumed by the prototype OFX. Record source revision and transformations applied to the inputs.

### Phase 5 — Native single-image automatic analysis

Reuse the existing single-image statistics implementation through a shared native library where feasible; port only if necessary, with reference tests and an upstream proposal for reusable interfaces. Implement Analyze Image and locked calibration snapshots, confidence/diagnostic UI, high-precision reference sampling, and manual fallback. Reconcile the analyzed image domain with external utility input (same decoding, crop, scale and corrections). If using downsampled statistics, document and test the approximation.

**Exit gate:** one negative can be developed in Resolve without external calibration; native and external per-image analysis agree for identical pixel arrays. Auto-analysis does not change unexpectedly as downstream grades are edited. User can override or rerun it deliberately.

### Phase 6 — Performance and integration

Profile CPU processing and analysis separately. Add GPU acceleration appropriate to target hosts/platforms (e.g. Metal on macOS, CUDA/OpenCL where available) only after CPU correctness is established. Validate GPU/CPU equivalence, buffer lifetime, memory use, concurrency and full-resolution still rendering. Cache immutable calibration/results safely. Avoid repeated whole-image statistics per output pixel. Benchmark with representative high-megapixel scans and define acceptable interactive latency with users.

**Exit gate:** responsive grading on agreed target hardware, reliable full-resolution output, repeatable calibration, clear install/uninstall instructions and supported-platform matrix. A CPU fallback should fail gracefully or remain available where practical.

### Phase 7 — Optional scene reconstruction

Inspect Filmeon's original DCTL, gamma, toe, density mixing, glare and output pipeline. This phase is conditional on measured benefits beyond NegPy Digital. Glare is a separate candidate upstream enhancement, not dependent on scene mode; after baseline parity and confirmation of the gap, propose it to NegPy with measured-target tests. Treat general-purpose scene reconstruction similarly. Neither acceptance nor implementation is a release dependency. A second positive-space matrix may be supplied through a correctly placed Resolve RGB mixer or dedicated effect rather than duplicated in the core. Port only compatible, licensed components or implement documented mathematical concepts independently where appropriate. Establish required film response calibration and distinguish estimated exposure from measured data. Consider independent shoulder and flare models as extensions, not unvalidated claims of improved accuracy.

**Exit gate:** scene reconstruction has a documented output gamut/transfer function, preserves relevant highlight range without unintended clipping and matches a reference implementation on compatible inputs. Test in Resolve's grading/output pipeline; do not represent NegPy Flat as a standard log format.

### Phase 8 — Optional workflow automation and release

Add user-invoked scripts to assign calibration, construct nodes or help organize groups if the host API permits. Manual Load Calibration remains a complete supported path. Package reproducible builds, licenses, source obligations, test fixtures, sample calibration files, user documentation and migration policies. Verify the workflow on the intended Photo page and other supported pages.

**Exit gate:** a user unfamiliar with internal architecture can develop one image or a roll using documented steps without reorganizing an existing album or rendering positive intermediates.

## 9. Testing and validation plan

### 9.1 Numerical validation

Establish golden fixtures from pinned NegPy/Filmeon code and compare intermediate arrays, not just rendered screenshots. Include synthetic ramps and RGB patches, film-base samples, neutral exposure series, very dense pixels, saturated colors, clipping, near-zero/invalid values, and different image dimensions. Test density transforms, offsets, matrices, percentile conventions, LUT interpolation, output encoding and float precision individually. Use explicit tolerances chosen after measuring reference precision and platform differences; report max/mean error and color differences in a declared common color space when meaningful. Do not claim an arbitrary tolerance is already achieved.

### 9.2 Photographic validation

| Test | Evaluation |
|---|---|
| Gray card exposure bracket | Neutrality, slope, toe/shoulder and tonal relationships |
| Color target in controlled illumination | Hue, saturation, channel crossover and profile robustness |
| Daylight, tungsten, sunset and forest on a roll | Scene grouping, intentional casts, outlier handling |
| Portrait and saturated foliage | Skin, difficult colors, natural transitions |
| Underexposed negative and bright reflections | Noise, shadow response, dense-negative highlight detail |
| Repeated scans at different non-clipping exposures | Calibration and acquisition invariance where expected |
| Masked/unmasked backlight; flat field | Flare and illumination effects, acquisition limits |
| Controlled optical print (if available) | Fidelity to a defined print target, not just subjective appeal |
| NegPy Print vs. OFX + Paper | Numerical and visual equivalence with matched settings |
| Existing Resolve looks on reconstructed output | Expected creative grading behavior and highlight retention |

Use identical source data, calibration, output encoding and viewing conditions for paired tests. Compare conversion separately from creative contrast. Keep grain distinct from scanner noise. Ground accuracy claims in controlled data rather than preferences for attractive rendering.

### 9.3 Integration and regression tests

- JSON malformed/missing/version mismatch; duplicate filenames and user scope selection; reloading updates only the intended instance.
- Calibration persistence on restart, project export/import, copied/shared nodes and PowerGrades; no dependency on original calibration path after import if the host supports embedding.
- No requirement for timeline/album layout; manual workflow remains functional without scripts.
- Full-image analysis with borders excluded, crop/ROI, proxies, different resolutions, orientation and tiles; warn when source data is insufficient.
- Managed/unmanaged projects, input transform order, output transform order and bypass behavior.
- CPU/GPU agreement, thread safety, memory limits, high-resolution export, batch runs and offline use.

## 10. Deliverables and expected outcomes

### MVP

**Primary acceptance criterion:** On identical prepared input and equivalent calibration/render settings, the supported Resolve node chain reproduces the pinned NegPy reference within predefined numerical tolerances and agreed photographic review criteria. The user can bypass or adjust development and rendering separately and preserve the expected result when recombined without intervening edits. The user can continue working in their existing Resolve albums and grades. Better-looking output is not a substitute for parity, and new science is not required for release.


- A working Negative Developer OFX for the agreed Resolve/platform target, with manual parameters, JSON import and persistent calibration.
- An optional external analyzer that produces validated roll/scene/frame calibration from NegPy-derived analysis, plus a single-image fallback if native analysis is blocked.
- Native single-image analysis once host access is verified; clear diagnostic and manual modes.
- A separate NegPy-derived Digital and photographic paper rendering module and a documented density interface.
- Reference comparison fixtures, automated tests, install instructions, user workflows, calibration schema and known limitations.

### Subsequent releases

Optional measured pre-analysis glare correction (if absent in NegPy), scene reconstruction only if justified, additional paper profiles, scanner correction integration, GPU optimization, shared native analysis library, advanced diagnostics and optional Resolve automation. Add new color science only after equivalence to reference tools is established, and propose general-purpose changes upstream first under §17. Resolve-specific integration remains downstream.

### Success outcomes

1. Develop an individual negative entirely in Resolve when native image analysis is supported.
2. Retain NegPy's automatic density and roll/scene analysis rather than replacing it with manual color picking.
3. Transfer only compact calibration data; no required intermediate positive TIFF/EXR for the normal workflow.
4. Reuse one effect across rolls and persist settings non-destructively.
5. Preserve NegPy's photographic paper rendering as an independent module; offer alternative scene reconstruction rather than mandate it.
6. Retain Resolve albums, grading, shared nodes, masks, looks, color management and delivery without prescribing organization.
7. Achieve validated parity with reference implementations before claiming improvements.

## 11. Risks, open decisions and mitigations

| Risk / open decision | Mitigation |
|---|---|
| Resolve OFX file browser or dynamic choices unsupported | Prototype first; manual path or fixed scope controls; alternate import mechanisms |
| No full-source image access for analysis in Photo page | Test supported actions/ROI; external single-image analyzer fallback |
| Host passes profiled, cropped or scaled data | Document input contract; use appropriate preparation; compare exact arrays and warn |
| Density transport altered by Resolve color management | Explicit intermediate contract, matched node placement and managed/unmanaged tests |
| Paper split requires additional per-frame state | Audit dependency boundary; encode or share required parameters explicitly; keep combined reference mode if necessary |
| Auto statistics remove intentional color casts | Shared calibration, confidence, overrides, outlier review |
| Native core and host/analyzer implementations diverge | Evaluate Rust core reuse and bindings first; golden fixtures; version all analysis results |
| Digital profile confused with scene reconstruction | Exposure-bracket tests and explicit color encoding; compare numerical slopes and highlight range |
| Glare correction changes automatic calibration | Identical upstream preprocessing in both applications; zero-offset parity and measured-target tests |
| GPU complexity and platform support | CPU reference first; profile; incremental backends and support matrix |
| Arbitrary OFX parameters not writable via Resolve scripts | Manual import is first-class; optional scripts limited to verified functions |
| Source/profile license incompatibility | Audit licenses and data provenance before reuse/distribution; isolate or replace incompatible components |
| Project becomes a complete photo editor | Keep scope limited to negative development and paper/reconstruction modules |
| Existing solution already meets needs | Competitive audit and go/no-go gate before major implementation |

Do not assume a development language, GPU backend, packaging target, budget or commercial license beyond the proposed starting architecture. The handoff does not establish a delivery schedule or commitment to support every OS. The engineer should confirm these with the project owner before release planning.

## 12. Source and research register

Primary sources (pin actual versions during Phase 0; links may change):

- **Buchler, Aaron:** [Scanning Color Negative Film](https://abpy.github.io/2023/08/20/color-neg.html). Printing-oriented rationale, reciprocal inversion and density balance.
- **Filmeon:** [Original DCTL repository and theory](https://github.com/helios1138/filmeon). Scanner RGB, density mixing, film response, glare and scene reconstruction. [Web app](https://filmeon.app/); [developer announcement](https://www.reddit.com/r/AnalogCommunity/comments/1tay1fz/filmeon_free_web_app_for_rollbased_negative_film/). Web app mathematical changes and export encoding remain unverified.
- **NegPy:** [Repository](https://github.com/marcinz606/NegPy), [pipeline documentation](https://github.com/marcinz606/NegPy/blob/main/docs/PIPELINE.md), [crosstalk documentation](https://github.com/marcinz606/NegPy/blob/main/docs/CROSSTALK.md), [user guide](https://github.com/marcinz606/NegPy/blob/main/docs/USER_GUIDE.md), [releases](https://github.com/marcinz606/NegPy/releases), [changelog](https://github.com/marcinz606/NegPy/blob/main/docs/CHANGELOG.md). Primary implementation reference for analysis, roll grouping and print rendering. Earlier research identified `negpy.features.exposure.papers`, `negpy.features.exposure.processor`, `negpy/features/exposure/print_luts/`, `scripts/build_print_luts.py`, `scripts/fit_paper_profile.py` as leads; verify exact paths and dependencies at pinned revision rather than assume they still exist.
- **OpenFX:** [Official documentation](https://openfx.readthedocs.io/en/latest/), [SDK and examples](https://github.com/AcademySoftwareFoundation/openfx). File path string parameters, persistent instance state, image effect and analysis support, rendering contracts. Host-specific implementation must be verified.
- **Blackmagic Design:** [DaVinci Resolve](https://www.blackmagicdesign.com/products/davinciresolve), [support and downloads](https://www.blackmagicdesign.com/support/family/davinci-resolve-and-fusion). Use the installed version's scripting documentation and developer examples as authoritative for actual API capabilities. Confirm Photo page OFX/DCTL support, shared nodes and version/edition limitations.

Competitive and supplementary audit leads (not preapproved dependencies):

- [ColorNegInvert / Filmkorn negative grading workflow](https://www.filmkorn.org/colorgrading-of-color-negative-films-with-davinci-resolve/?lang=en) — existing negative inversion approach; check availability, architecture and analysis support.
- [OpenEmulsion](https://github.com/technomancer702/openemulsion) — potential open-source OFX implementation and film/print modeling reference.
- [Spektrafilm](https://spektrafilm.114c.de/) / [public OFX source](https://github.com/chaert-s/spektrafilm-ofx) — audited OFX commit `86476afc5b077de77e2278e3658d1ba9309892a1`. GPL-3.0 code is a possible host-infrastructure reference; profile data, official binary resources and exported LUTs have separate terms. The inspected Process Negative path implements spectral rendering, not NegPy-equivalent calibration. See [source/reuse review](phase0/spektrafilm-review.md); public-source and current binary feature parity is not assumed.
- [AgX Emulsion](https://jimmyqiu.net/work/agx-emulsion/) — photochemical modeling and GPU plugin reference; confirm access and reuse rights. Original URL currently redirects to Dyevat; exact reusable source and license remain unverified.
- [FIAF digital statement](https://www.fiafnet.org/pages/E-Resources/Digital-Statement-part-II.html) — digitization and preservation context.

### Licensing

NegPy was identified in earlier research as GPL-3.0; verify the pinned revision's actual license and dependency/profile terms. Reusing, porting and distributing covered code may require providing corresponding source and licensing derivative work appropriately. Python bindings, shared libraries, OFX modules and bundled LUTs may create additional obligations; do not assume modular separation removes them. Audit Filmeon, OFX SDK, other candidate code and underlying paper datasets individually. Choose an explicit compatible license before distributing. This is an engineering requirement, not a legal determination.

**License audit (December 17, 2026):** [Asset-specific inventory](phase0/distribution-rights.md) traces all nine NegPy stock LUTs and six ICC profiles. Five RGB ICCs match CC0 originals; the Pakon source ICC has a public-domain notice. Spektrafilm/CIE data grants and native dependency terms are recorded. Vendor-table/profile-derived transforms, the Apple-tagged grayscale ICC and some directly digitized datasheet provenance retain specific exceptions. These findings neither prohibit all paper output nor silently clear every asset; no paper-profile scope cut is approved.

## 13. Handoff checklist: first engineering sprint

- [x] Pin NegPy and Filmeon revisions; inventory analysis/rendering entry points, assets and licenses. Complete §15 audit matrix, including native Rust core reuse, Digital mode, toe/shoulder, both mixing domains and optical glare. (Phase 0: NegPy pinned and audited with entry-point/license inventory; §15 audit matrix completed — see docs/phase0/README.md. Filmeon exception, stated: encrypted DCTLs and use-only terms block source inspection at the pin, so comparison stayed at public documentation — docs/phase0/README.md and docs/phase0/filmeon-workflow-review.md.)
- [x] Review NegPy contribution guidance and issues; prepare and post the reusable-engine discussion. See [NegPy in DaVinci Resolve #1817](https://github.com/marcinz606/NegPy/discussions/1817). Response status has not been reviewed; licensing follow-up remains deferred (§17.3.2).
- [x] Verify competing plugins do not already satisfy the product goals. (Phase 0: "Alternatives and reuse rights" — ColorNegInvert, OpenEmulsion, Spektrafilm and AgX Emulsion reviewed; none establishes a ready-made NegPy frontend — docs/phase0/README.md.)
- [x] Confirm target Resolve version/edition, Photo page, OS and hardware. (Phase 1: Resolve Studio 21.2.2 build 9, Linux x86_64; Photo page works — see docs/phase1/README.md.)
- [x] Build the minimal pass-through OFX and test installation. (Phase 1: `ofx/`, install/uninstall script, harness — see docs/phase1/README.md.)
- [x] Test manual calibration file selection/import and project persistence. (Phase 1: import and persistence verified — see docs/phase1/README.md.)
- [x] Test reliable full-image access and an explicit single-image analysis action. (Phase 1: analysis access verified — see docs/phase1/README.md.)
- [x] Create reproducible NegPy reference fixtures and compare intermediate outputs. (Phase 0: synthetic goldens + `tools/phase0/reference.py --check` — docs/phase0/README.md; Phase 2: per-stage parity vs pinned NegPy bit-exact on 25 synthetic and 8 real-scan golden cases — docs/phase2/README.md. The real-scan leg was blocked at its precondition until the user scans arrived 2026-12-28 and now passes.)
- [x] Define JSON schema and a proposed density transport contract from actual code. (Phase 2: calibration schema v2 — docs/phase2/calibration-schema.md; intermediate density interface v1 — docs/phase2/density-interface.md; JSON→params→render cross-check bit-exact on all 25 golden configs — docs/phase2/README.md.)
- [x] Document blockers and select the fallback workflow if any gate fails. (Phase 1: no fallback required — all three exit-gate items verified, no fallback activated — docs/phase1/README.md. Phase 2: no leg ended blocked; the deferred items and the host render-scale limitation are recorded in the §8 deferred scope register.)

## 14. Status and limitations

This document consolidates the preceding methodological and product-design discussion. It is a proposed development specification, not a source-code audit, tested plugin, or guarantee of Resolve API support. The source links are research references collected during that discussion; the exact current code, dependency licenses and feature availability have not been independently reverified for this handoff. No numerical parity, runtime performance, file-browser behavior or native full-image access has been demonstrated. The principal architectural decision is to prefer a native OFX with optional roll analysis and separate paper rendering, conditional on the feasibility spike. The paper engine should be reused from NegPy where possible, rather than independently reinvented. Scene reconstruction is deliberately optional.


## 15. Detailed comparative audit register (retained from Revision 2)

### 15.1 Findings from the December 12 documentation review

These are research findings and implementation leads, **not a completed source-code audit**. The user identified NegPy’s toe/shoulder controls and Adobe RGB screen-oriented mode during hands-on exploration. Documentation review indicates that the relevant profile is called Digital; confirm the exact UI label and version. Earlier discussions overstated the distinction between the two engines and underestimated NegPy’s existing calibration capabilities.

| Topic | NegPy documentation indicates | Filmeon DCTL documentation indicates | Development decision / audit question |
|---|---|---|---|
| Neutral digital output | Digital profile, neutral dye matrix, default tonal response, Adobe RGB output assumptions | Explicit estimated scene exposure and output rendering | Reproduce Digital first; compare numerical exposure relationships, not flat appearance |
| Toe | Adjustable rendering compression around a midtone reference; channel-specific controls | Inverse negative toe model | Inspect direction, equations and domain; determine whether equivalent results are possible under calibrated inputs |
| Shoulder | Adjustable rendering roll-off | No independent shoulder model identified; glare control can affect highlights | Do not add another rendering shoulder merely to duplicate existing controls; distinguish negative response from output compression |
| Density crosstalk | Matrix, six mixing terms, neutral-preserving constraints, strength, stock/custom profiles and documented ColorChecker fitting | Density-space color matrix | Reuse NegPy; verify exact coefficients, ordering, constraints and fitting workflow |
| Sensor crosstalk | Separate acquisition-space correction for compatible scanning hardware | Scanner/illumination considerations | Keep sensor-space and density-space mixing distinct |
| Positive RGB mixing | Paper dye model and color transforms; equivalent independent matrix not established | Second matrix after exposure reconstruction | Audit existing controls; use Resolve RGB mixer in correct RGB domain where appropriate |
| Optical glare | No equivalent additive linear-light correction located in documentation; IR dust-related glare mentions are not equivalent | Additive stray-light compensation before density | Verify source absence; optional calibrated upstream addition if warranted |
| Scene exposure reconstruction | Not established by Digital mode or Adobe RGB encoding | Explicit film gamma and toe reconstruction | Optional extension, contingent on measurable grading/HDR benefit and preservation of physical density scale |
| Scanner preparation | Flat-field, compatible RGB/trichrome and IR workflows | Primarily external preparation | Reuse appropriate acquisition features; avoid duplicating them in host |
| Automatic analysis | Single-image, roll-wide, illumination grouping and statistical references | Manual reference-based calibration | Retain NegPy behavior as core product requirement |
| Implementation | Documentation indicates Rust `negpy_core`, GPU shaders and Python-facing application | Public DCTL code | Audit reuse/FFI before porting; do not assume Python-only architecture |

A screen-oriented RGB encoding does not define a scene-referred representation. Likewise, a toe or shoulder slider can either compensate for film response or intentionally shape an output curve. Similar visible results do not establish mathematical equivalence. A neutral matrix does not establish colorimetric accuracy.

### 15.2 Required source-level audit tasks

**Source-audit note (December 16, 2026):** NegPy's normalization uses signed log10 transmittance internally; retain its operation order and context metrics rather than substituting the illustrative physical-density expression in §5.2. Actual default profile key is `neutral`, labeled Digital (Adobe RGB). See [Phase 0 audit](phase0/README.md).

1. **Pin versions and establish provenance.** Record commit hashes, releases, documentation versions, exact UI labels, supported platforms and license terms. Use [NegPy pipeline](https://github.com/marcinz606/NegPy/blob/main/docs/PIPELINE.md), [crosstalk](https://github.com/marcinz606/NegPy/blob/main/docs/CROSSTALK.md), [user guide](https://github.com/marcinz606/NegPy/blob/main/docs/USER_GUIDE.md), [changelog](https://github.com/marcinz606/NegPy/blob/main/docs/CHANGELOG.md) and [Filmeon repository](https://github.com/helios1138/filmeon) as starting points.
2. **Trace NegPy dataflow.** Identify concrete source files, functions, inputs, outputs, units, defaults and parameter ownership for RAW preparation, scanner corrections, density conversion, statistics, normalization, roll aggregation, scene grouping, crosstalk, Digital rendering, paper curves and export. Earlier exposure-module path suggestions in §12 are leads only. Locate `negpy_core`, its bindings and shader entry points; map CPU/GPU parity and dependencies.
3. **Audit render modes.** Trace Digital, physical paper, Flat and Linear outputs. Determine actual channel basis, transfer function, ICC handling, black/white scaling, clipping, stock transforms, LUT interpolation and whether density scale is preserved. Verify which controls operate before versus after paper response. Establish if two independent effects can reproduce original output without hidden state.
4. **Audit crosstalk and color calibration.** Verify matrix coefficient constraints, normalization, strength interpolation, calibration target fitting, stock presets, sensor-space correction and any existing post-render mixing. Document which parts can be reused rather than reimplemented.
5. **Audit glare.** Search actual code for flare, glare, additive offset, black level and stray light. Distinguish scanner correction from IR dust removal and rendering controls. Trace Filmeon’s formula and reference normalization; if a gap exists, design an opt-in correction that also feeds the analyzer.
6. **Audit Filmeon reconstruction.** Trace DCTL source rather than infer from interface labels. Record film gamma, toe model, shoulder behavior, density matrix, positive matrix, reference sampling, Cineon/Pines alternatives and exact output encoding. Determine what is mathematically distinct and what is already covered by NegPy. Web application internals are outside the verified baseline unless accessible and separately tested.
7. **Evaluate shared implementation.** Test whether Rust core functionality can be called without the NegPy GUI, through existing bindings or a stable C ABI. Verify thread safety, ownership, dependencies, asset loading, GPU context interoperability and license compatibility with an OFX wrapper. Retain a source-tested port as fallback, not default.
8. **Produce evidence and scope decisions.** For each candidate feature record source path/function, observed equation, test fixture, reference output, compatibility constraints and disposition: reuse, adapt, add, defer or reject. No new implementation work should be justified merely by different terminology or unverified feature absence.

### 15.3 Additional acceptance tests

| Test | Required evidence |
|---|---|
| Digital baseline | Pixel/patch parity against pinned NegPy Digital with identical input and parameters; declared color encoding |
| Toe/shoulder | Sweep each control with gray ramps, per-channel ramps and exposure-bracketed film; distinguish rendering warping from inverse response |
| Crosstalk | Identity and nonidentity matrices, neutral preservation, strength interpolation and known reference target calibration |
| Glare | Zero-offset reproduces baseline; synthetic additive offsets and measured dense targets; analysis and rendering agree; invalid subtraction handled |
| Scene reconstruction go/no-go | Compare bracketed exposure ratios, highlight range and Resolve exposure controls against Digital; only proceed if use cases justify extra complexity |
| Native core reuse | Repeatable outputs through external utility and OFX wrapper; thread safety and project persistence tested |
| Color pipeline | No mislabeled density as RGB/log, no double tone mapping, consistent paper/Digital output and known gamut/transfer function |

Use matched inputs and output rendering when comparing visible images. Define numerical tolerances against the reference engine and precision of the chosen backend before testing; do not invent measured parity.

### 15.4 Evidence limits and revised scope

NegPy and Filmeon DCTL repositories and their technical descriptions were available during discussion; neither running application nor numerical output has been independently tested. Filmeon web interface, implementation and export behavior remain unverified. No complete function-level audit has yet occurred. Documentation findings above may change across revisions.

The revised baseline is **a modular NegPy implementation for Resolve**, with Digital and physical paper rendering, native single-image analysis when host support permits, and optional external roll analysis. Selected Filmeon-inspired additions are conditional: upstream optical glare compensation, optional scene reconstruction with explicitly defined scene-referred encoding, and positive-space color mixing only where existing Resolve tools or NegPy do not suffice. Preserve manual calibration import, project persistence and workflow independence. The original motivations, host feasibility spike, licensing gates and numerical-validation requirements remain in force.


## 16. Revision 3 — Product decision and scope guardrails

### 16.1 Confirmed user need

The user reports that NegPy's results are great after using it directly. They prefer nodes over a linear editing history and want Resolve's existing library management, rather than waiting for or contributing a node-based implementation to NegPy. This confirms the project direction: **NegPy for people who prefer nodes**. It does not demonstrate objective image-quality superiority or numerical parity.

### 16.2 Decision rules for implementation

| Candidate work | Decision |
|---|---|
| Reuse NegPy core, analysis, profiles, paper and Digital rendering | Baseline; prefer direct reuse and preserve behavior |
| Reorder, bypass and share compatible processing stages | Core product differentiator; validate node boundaries |
| Native single-image analysis and calibration loading | Required user-facing workflow, subject to host feasibility |
| Optional external roll/scene analysis | Preserve NegPy intelligence without requiring intermediate positive files |
| Resolve albums, masks, grading, PowerGrades and output | Use the host; do not duplicate |
| Glare compensation, explicit scene reconstruction, additional positive mixing | Deferred enhancements; audit, demonstrate benefit after parity, and propose general-purpose processing changes upstream |
| New paper models or a new independent color science engine | Out of initial scope |
| A node editor or library manager inside NegPy | Out of scope |

### 16.3 Parity and workflow acceptance checklist

- Pin a reference NegPy version and record its available feature set; define the supported MVP subset explicitly rather than promising every feature at launch.
- Generate golden fixtures for identical prepared pixel arrays and fixed calibration, including Digital and representative supported paper profiles. Compare in the same declared output encoding before creative grading.
- Establish tolerances before testing; record maximum and percentile errors, patch results, clipping and neutral behavior. Test split effects against the integrated reference with no intervening edits.
- Verify bypass, parameter persistence, undo/redo, grade copying, shared nodes, groups and album workflows on the intended Resolve host. Test compatible placement of creative and local corrections before and after rendering, and branch/mixer use in appropriate domains.
- Verify native single-image analysis matches external reference analysis on identical data; preserve manual and imported calibration options. Verify roll/scene/frame selection without requiring any particular library structure.
- Conduct user review using negatives already converted successfully in NegPy. The aim is equivalent results with a preferred workflow, not a forced visual improvement.
- Keep optional improvements disabled by default when introduced; maintain a reproducible NegPy-equivalent mode.

### 16.4 Status

This revision records the user's product direction and changes the milestone ordering to prioritize reference parity and node modularity before full analysis integration. It retains the comparative audit register, feasibility gates, licensing checks and existing source references. No source audit, implementation, runtime test or numerical comparison was performed as part of this revision. The scope of direct Rust/core reuse, safe node interfaces and Resolve host support remains to be established.


## 17. Revision 4 — Upstream-first collaboration and maintenance policy

### 17.1 Purpose

The user explicitly confirms that genuinely new photographic processing ideas should benefit NegPy itself. The Resolve project exists because the user prefers nodes and Resolve's library workflow, not because NegPy needs a replacement. Treat NegPy as the upstream photographic engine and the Resolve integration as a downstream host adapter. The preferred outcome is shared improvements, not competing algorithms or a permanent fork. This is a project policy, not an assertion of an existing partnership or maintainer agreement.

### 17.2 Ownership and contribution boundaries

| Area | Preferred home | Rationale |
|---|---|---|
| Automatic density analysis, neutral estimation and film base handling | NegPy upstream | Benefits every frontend |
| Roll statistics, outlier rejection and scene grouping | NegPy upstream | Shared calibration behavior |
| Scanner glare, flat-field and dye separation improvements | NegPy upstream | General photographic acquisition and processing |
| Paper models, profiles, LUTs, toe/shoulder improvements | NegPy upstream | One maintained photographic reference |
| Optional film-response/scene reconstruction | NegPy upstream proposal | General-purpose capability, only if justified and welcomed |
| Reusable core APIs, native bindings and processing boundaries | NegPy upstream where feasible | Avoid repeated ports; negotiate boundaries with maintainer |
| Portable calibration format | Joint interoperability proposal | Both applications should exchange equivalent settings; avoid competing schemas |
| OpenFX host interface, analysis actions and persistent project state | Resolve integration | Host-specific behavior |
| Node transport encoding, stage adapters and Resolve color management | Resolve integration | Host-specific domain and ordering constraints |
| Groups, shared nodes, PowerGrades and optional automation | Resolve integration | User workflow and host integration |
| Host GPU context integration, packaging and installers | Resolve integration | Platform-specific implementation; share generic kernel fixes where useful |

### 17.3 Contribution workflow

1. Audit the pinned source, check existing issues, contribution guidance, tests and maintainer priorities before proposing changes. Prefer an issue or design discussion before a large refactor.
2. Propose the smallest useful host-independent change, such as exposing an existing analysis function, returning a calibration structure, or separating an existing renderer from GUI state. Avoid requiring NegPy to adopt Resolve's node UI or release schedule.
3. For new photographic mathematics, establish the gap with reproducible evidence. Supply a reference implementation, fixtures, before/after results, failure cases, licensing/provenance notes and documentation. Preserve existing behavior by default where appropriate.
4. Submit focused changes using the upstream project's preferred contribution process. Credit NegPy, its contributors and applicable source projects. Do not claim endorsement or official affiliation without permission.
5. If accepted, consume the merged upstream implementation at a pinned version and run downstream parity and host tests. Avoid maintaining an independent copy of the same algorithm.

Suggested initial discussion: whether existing `negpy_core` functionality can be consumed independently of the GUI, what stable API or ABI is appropriate, and whether a portable calibration schema and shared reference fixtures would be useful to NegPy. Ask rather than assume the maintainer wants to support an external host. The initial discussion has now been posted; see §17.3.1. No maintainer agreement is implied.

### 17.3.1 Posted discussion

**Status recorded December 20, 2026:** The project owner reports posting [NegPy in DaVinci Resolve — discussion #1817](https://github.com/marcinz606/NegPy/discussions/1817) in NegPy's Ideas category. The post introduces the Resolve integration and asks whether contributions that make the existing engine easier to reuse in external apps would be welcome. Resolve-specific code would stay in Actinic, with generally useful changes offered back to NegPy.

The response status has not been reviewed. Posting the discussion does not establish maintainer endorsement or an agreement to support Actinic. A response is not a prerequisite for Phase 2; follow the pinned-core and downstream-adapter policy in §17.4.

### 17.3.2 Deferred licensing follow-up — draft, not posted

Revisit this separately at a later date; no posting date is scheduled. Suggested channel: NegPy Discussions → Q&A. This asks for existing provenance and notices, not a new license or a legal guarantee. Do not post without the project owner's approval.

**Draft title: Profile and data notices for reuse in another app**

> I'm working on the Resolve integration mentioned in [#1817](https://github.com/marcinz606/NegPy/discussions/1817) and want to make sure I carry over the right credits and license notices when packaging NegPy's processing and profiles.
>
> I found the Spektrafilm data attribution in `NOTICE.md`, the CC0 sources for the RGB ICC profiles, and the public-domain notice in `RGBScan.icc`. Are there any additional source or license notes for these?
>
> - `GrayGamma2.2.icc`, which carries an Apple copyright notice.
> - `fuji_ca_dpii.npz`, `fuji_ca_hd.npz`, and their related paper constants.
> - `frontier.npz` and `nikon_scan.npz`. The cool-colors license separates Nikon's tables from its MIT-licensed code, so I wasn't sure which notices apply to the generated LUT.
> - The E-4070 and H-1-2383 dye data and the directly digitized Kodak paper curves.
>
> If there are existing notes or recommended attribution files I missed, pointers would be great. I'd like to preserve NegPy's behavior and credits when reusing these.

### 17.4 Dependency and divergence policy

Prefer direct use of a compatible upstream release or pinned commit. Record the core revision, profile/LUT hashes or versions, schema version and adapter version in build metadata and calibration provenance. Maintain reproducible builds and regression fixtures; review upstream changes deliberately rather than silently updating archived grades. Verify licensing and distribution requirements at each dependency change (see §12).

If a change is declined, delayed or incompatible with upstream priorities, keep the MVP moving with the existing supported engine. Where an adapter cannot suffice, isolate the smallest necessary downstream patch or tested port; document its rationale, upstream discussion, owner and removal conditions. Keep any experimental photographic change opt-in and preserve the pinned NegPy-equivalent mode. Do not require upstream acceptance for host integration or release. Reassess the patch at each upstream upgrade. A larger fork is a last resort requiring an explicit scope and maintenance decision.

### 17.5 Acceptance gates and ongoing outcomes

- Phase 0 records actual reuse opportunities, contribution constraints and a proposed upstream interface; maintainer participation is desirable but not mandatory.
- MVP gates remain numerical parity, modular nodes, reliable native analysis or documented fallback, optional roll calibration and Resolve workflow compatibility. No novel photographic algorithm is required.
- New color science requires a demonstrated need, reference tests and an upstream-first disposition before inclusion; if shipped downstream before acceptance, it must be isolated, documented and optional.
- Upstream upgrades require a regression comparison against reference fixtures, calibration compatibility tests and a migration plan if behavior changes. Existing project snapshots must not silently change.
- Track accepted contributions, pending proposals and local patches separately; aim to reduce downstream photographic code, not maximize the number of features independently implemented.

**Desired long-term outcome:** NegPy continues to advance photographic processing; Resolve users gain an alternative node-based environment consuming that shared work. Improvements made for either community can benefit both where technically and organizationally feasible. The project's success does not require NegPy to implement its own node editor.

### 17.6 Revision status

Revision 4 adds the user-confirmed upstream-first principle to the executive summary, milestones, scope decisions and engineering checklist, while retaining the earlier audit and validation requirements. No new repository audit, maintainer outreach, licensing determination, implementation or runtime test was performed for this revision.

## 18. Revision 5 — Project identity

Revision 5 records the user-confirmed project name Actinic, repository naming convention, tagline, description and component names. Existing engineering terminology is retained throughout the specification for clarity. No architectural, scope, licensing or acceptance-gate changes are introduced. No repository or domain has been created or registered as part of this revision.
