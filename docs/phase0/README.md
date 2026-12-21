# Phase 0 — Source audit and build decision

Status: **NegPy reuse, Spektrafilm source review and asset-license inventory performed; full exit gate is not yet sealed**. The source checks support direct NegPy reuse. Specific asset-provenance exceptions remain explicit; the reusable-engine discussion is posted and the licensing follow-up is deferred. No plugin is implemented and no Phase 1 work was started. The approved findings are incorporated in the [development plan](../actinic-development-plan-v5.md).

## Decision

Proceed conditionally to an independent CPU OpenFX feasibility spike using the pinned NegPy Rust library behind a small downstream C ABI. Keep Python orchestration as the initial reference oracle. Do not rewrite photographic algorithms or start scene reconstruction. The native probe actually compiled and called the Rust core with Python features disabled. This proves one kernel can be consumed independently, not that the complete application is a standalone Rust engine.

The completed [Spektrafilm source review](spektrafilm-review.md) supports targeted infrastructure reference, not replacing NegPy or importing the whole spectral engine. The [asset inventory](distribution-rights.md) identifies documented grants and specific exceptions; no blanket paper prohibition or permission is asserted. Full Actinic parity and Resolve compatibility remain later validation requirements.

## Reproduction

Pins are in [sources.lock.json](sources.lock.json); dependency locks and manifests are available in the pinned upstream checkouts. Selected validation results and license notices are retained in [evidence](evidence/). Sources download into ignored `cache/phase0`, not the repository history. Requires network on first setup, Git, uv, and Rust 1.99; NegPy requires Python 3.13+. No scanner or GUI is required for these CPU checks.

```sh
python3 tools/phase0/fetch.py
uv sync --project cache/phase0/negpy --locked --group dev
NEGPY_USER_DIR=/tmp/actinic-reference-user cache/phase0/negpy/.venv/bin/python tools/phase0/reference.py cache/phase0/negpy fixtures/phase0 --check
```

The one-off native probe result is retained in [native-probe.txt](evidence/native-probe.txt); the experiment tooling is not part of the maintained reference harness. `reference.py` refuses a different revision or modified tracked source. Run without `--check` only for deliberate golden capture/review; comparison never rewrites expectations. Golden acceptance tolerance was set to absolute 1e-6 plus relative 1e-6 before comparison. Recorded errors are zero on this Linux x86_64 CPU; other platforms have not been tested.

Original upstream tests (run from the NegPy source directory):

```sh
NEGPY_USER_DIR=/tmp/actinic-reference-user QT_QPA_PLATFORM=offscreen .venv/bin/python -m pytest tests/test_core_normalization.py tests/test_exposure_analysis.py tests/test_physical_print.py tests/test_paper_profiles.py tests/test_print_luts.py tests/test_exposure_logic.py tests/test_normalization_unclamped.py -q -rs
```

See [validation.txt](evidence/validation.txt) for results and skip reasons. This is a relevant subset, not the full upstream suite. No GPU, Resolve, image decoding, hardware, export ICC, or full application test is represented by it.

## Source map at the pins

NegPy paths below are relative to the checkout. Functions are reusable leads, with actual exercised coverage identified separately.

| Stage | Actual file and symbols | Domain and ownership / decision |
|---|---|---|
| RAW preparation | `negpy/infrastructure/loaders/rawpy_loader.py`; `negpy/infrastructure/capture/raw_demosaic.py` | Decode/acquisition upstream; receiving an already decoded OFX image cannot reproduce all RAW operations. Hardware and ICC assumptions need user-specific validation. |
| Scanner mixing | `negpy/features/process/sensor.py::_log_unmix_kernel`; `negpy_core/src/sensor.rs::{unmix,log_unmix,film_base}` | Sensor/capture correction; `log_unmix` exponentiates matrix-mixed log values with offsets/floors. These offsets are not proof of a calibrated optical flare subtraction. Keep distinct from dye unmix. |
| Log conversion | `negpy_core/src/analysis.rs::{to_log_density,log_density_open}`; `NormalizationProcessor.process` in `negpy/features/exposure/processor.py` | **Positive log10(T), not -log10(T)** internally. `to_log_density` clamps to [1e-6,1]; open normalization permits T>1, maps NaN/-infinity to the low floor and +infinity to 1. The native probe exercises the open variant. Do not substitute the plan's illustrative optical-density formula. |
| Statistics | `negpy/features/exposure/normalization.py::{prefilter_log_grid,analyze_log_exposure_bounds_from_log,_sample_log_bounds,_same_pixel_color_floor_refs}` | Block-median log grid; separate luma/channel percentile passes, same-pixel chroma-gated floor references with fallback, shared fractional extension of color spans. Not generic auto-levels. Automatic analysis exercised in fixtures. |
| Manual/base references | `normalization.py::{measure_base_log,density_above_base,measure_neutral_axis_from_log}`; `negpy_core/src/process.rs::chart_patches` | Border/base measurement and inferred bounds remain distinct. Chart reads use per-channel medians. Confidence/neutral-axis measurements do not establish colorimetric accuracy. |
| Negative dye mixing | `normalization.py::{resolve_crosstalk_matrix,unmix_log_image,effective_crosstalk_matrix}`; `negpy_core/src/analysis.rs::{unmix_log,unmix_log_anchored}` | Before metering and normalization, applied to both full log image and analysis grid. Strength and neutral-preserving constraints must come from upstream; do not reuse a scanner-space matrix in this domain. |
| Normalization | `NormalizationProcessor.process`; `normalization.py::{resolve_bounds_detailed,normalize_log_image}`; Rust `analysis::normalize_log_image` | Bounds, neutral axis, anchor, texture/shadow/highlight measurements are stored in `PipelineContext.metrics`. Exchanging just three density channels loses required renderer context. Exercised in fixtures. |
| Roll calibration | `normalization.py::{pool_frame_bounds,pool_neutral_axis,detect_light_groups,_complete_linkage}`; `negpy/services/assets/rolls.py` | Whole-frame outliers from luma-free color distance (N>=3); median inlier luminance plus mean inlier chroma. Scene groups use confident neutral-axis residuals and complete linkage in scan order; largest group remains baseline. Reuse Python, no semantic clustering rewrite. Source traced; roll runtime fixtures remain to be added. |
| Render parameter resolution | `PhotometricProcessor.process`; `negpy/features/exposure/logic.py::{per_channel_curve_params,print_knees,filtration_offsets,apply_characteristic_curve}` | ExposureConfig plus paper constants plus context metrics resolve pivots/slopes, CMY, knees, local maps and output parameters. Python orchestration is still required even though kernels are Rust. |
| Paper/Digital | `negpy/features/exposure/papers.py::{PAPER_PROFILES,resolve_paper,resolve_print_color}`; Rust `print_curve::{PrintCurve,apply_print_curve,tetra}` | Actual default key `neutral`, label **Digital (Adobe RGB)**, identity dye matrix. Paper LUTs use tetrahedral interpolation. Toe/shoulder bound the print density curve, then reflectance is 10^-D. These are rendering knees, not an inverse negative-film toe. Three profiles exercised with original processors. |
| Flat | `PhotometricProcessor._process_flat`; `logic.py::{flat_curve_params,apply_flat_curve}` | Custom normalized-density positive curve, with compatible stock density matrix. Not Cineon or calibrated scene-linear. Traced but not captured in this fixture set. |
| Linear and output | `negpy/services/rendering/engine.py::{base_processor,exposure_processor,process}`; `negpy/kernel/image/logic.py::{working_oetf_encode,working_oetf_decode}`; `negpy/infrastructure/display/color_spaces.py::WORKING_COLOR_SPACE` | Engine stage selection and final OETF must be respected for each intent. Adobe RGB primaries/D65 with 563/256 working gamma at boundary; RAW scanner values are not thereby characterized. Fixtures store renderer-linear and OETF-only arrays, **not full engine/ICC exports**. |
| GPU | `negpy/features/exposure/shaders/{normalization,exposure,output_encode}.wgsl`; `negpy/services/rendering/gpu_engine.py` | Separate WGSL implementation and GPU resource orchestration. CPU success does not prove GPU equivalence or Resolve CUDA/Metal/OpenCL interoperability. |
| Target fitting | `scripts/fit_paper_profile.py`, `scripts/build_print_luts.py`; `crosstalk/`, `docs/CROSSTALK.md` | Keep fitting and generated assets upstream. Asset hashes are recorded; complete fitting-target numerical validation remains open. |

## §15 audit dispositions

| Required audit area | Finding and disposition |
|---|---|
| Provenance | Five exact commits recorded, including OFX SDK/examples. NegPy reports version 0.71.1. Dependency locks and asset hashes retained. Live issues are a dated snapshot, not versioned by the code commit. |
| Dataflow/render modes | Source map above; reuse upstream Python orchestration and Rust kernels. Density interface must include immutable calibration/context, not only RGB pixels. |
| Crosstalk | Both domains exist; preserve ordering and strength/constraints. Original print/normalization tests run; complete calibration fitting and matrix sweeps remain unproven. |
| Glare | Targeted searches of processing/core sensor paths found no clearly equivalent additive optical flare API. Scanner offsets, IR repair and rendering knees are different. Absence is not established across all code paths. Defer enhancement; zero-addition NegPy behavior remains baseline. |
| Filmeon reconstruction | At `d10d646…`, `Filmeon/` contains three encrypted `.dctle` files. `LICENSE.md` allows only use in provided form, forbidding modification, decryption, redistribution and derivative works. No permissible source-level formula audit at this pin; no copying/translation/decryption performed. README discussion of glare, density, gamma, toe and scene reconstruction is documentation evidence only. Executable outputs require a licensed Resolve installation and are not captured. |
| Digital grading go/no-go | Digital is print reflectance plus working encoding, not proven scene exposure. Useful baseline without a second engine; defer reconstruction. The user already accepts NegPy output. A Digital-versus-Filmeon comparison concerns an optional enhancement, not a prerequisite for this integration; real scans remain necessary later to validate Actinic against NegPy. |
| Shared implementation | Original Python bindings and external native Rust caller work without GUI. No existing stable C ABI identified in `src/lib.rs`; introduce a small owned-buffer/error-checked adapter downstream after host spike. Thread safety of pure slice kernels is promising; concurrent host lifecycle, bounds safety and ABI panics are untested. |
| Evidence/scope | Synthetic outputs and upstream test results support starting the spike only. No algorithm innovation or full parity claim is justified. |

## Alternatives and reuse rights

| Candidate | Verified evidence | Decision / remaining check |
|---|---|---|
| ColorNegInvert | [Filmkorn workflow](https://www.filmkorn.org/colorgrading-of-color-negative-films-with-davinci-resolve/?lang=en) describes mask sampling and manual filtration; pinned `fwachsmuth/kaliscope` source includes `ofxPlugins/colorNegInvert`, GPL v3 root license, and `ColorNegInvertAnalyzingProcess<View>::multiThreadProcessImages` selecting the brightest YUV sample for mask estimation. | Existing inversion is real; mask analysis is present, but differs from NegPy statistical bounds/neutral analysis; runtime quality is untested. No established NegPy paper/roll parity. No code selected; this is not a replacement for the required NegPy engine. |
| OpenEmulsion | Pinned source README: Windows x64 experimental film/print emulation, CPU/OpenCL, MPL-2.0 root license. | Potential host implementation reference. No scanned-negative auto-calibration/NegPy engine parity established; do not substitute because it has a negative emulation stage. Per-file/vendor licenses must be reviewed if code is selected. |
| Spektrafilm | Public OFX commit `86476afc5b077de77e2278e3658d1ba9309892a1` has GPL source, real ProcessNegative spectral rendering and Linux/Windows build paths. | [Completed source review](spektrafilm-review.md): infrastructure reference only; no established NegPy-equivalent calibration/engine. 22 portable checks passed; no host/GPU runtime claim. Official binaries/exported LUTs have separate terms. |
| AgX Emulsion | [Original project URL](https://jimmyqiu.net/work/agx-emulsion/) redirects to Dyevat, described as C++17/CUDA OFX with Python profile tools and film/print stages. Its source link leads to a GitHub user profile. | Source repository and reuse license not established. No scanned-negative analysis parity demonstrated. Do not take code/assets under an assumed open-source license. |

No reviewed candidate establishes a ready-made NegPy frontend. Keep NegPy as the engine and the SDK as the small CPU wrapper starting point; consult selected Spektrafilm infrastructure if useful. Do not require an aesthetic alternative-engine trial or silently reduce photographic scope.

## Dependency and asset distribution inventory

- NegPy: root GPL v3, Cargo package explicitly GPL-3.0-only. Treat downstream engine integration as GPL-covered for planning; choose an explicit project license before distribution. This report is not legal clearance.
- Native dependency graph: [rust-metadata.json](evidence/rust-metadata.json) records versions, dependency edges and declared licenses for the external native caller. Core direct crates: rayon, multiversion, libm, rustfft, realfft, miniz_oxide, crc32fast, adler2; Python adds optional pyo3/numpy. Upstream Cargo.lock captures the larger Python-feature graph. Runtime native allocations/Rayon pools remain separate from host GPU buffers.
- Python environment: [python-dependencies.json](evidence/python-dependencies.json) records installed distribution versions and license metadata, including missing declarations. Upstream `pyproject.toml`/`uv.lock` preserve dependencies/edges. rawpy/LibRaw, Qt/PyQt, ONNX Runtime and wgpu bring binary/native dependencies; these are reference-harness dependencies, not a commitment to bundle the GUI stack in OFX. Missing/incomplete package metadata needs verification before shipping.
- OpenFX SDK and examples: pinned root BSD-3-Clause; retain attribution/notices and inspect any selected support/example files individually. Use `Examples/` and `Support/` for the Phase 1 CPU wrapper; standard support does not establish Resolve support.
- NegPy `NOTICE.md` attributes spectral data to Spektrafilm under CC BY-SA 4.0, discusses GPL-compatible distribution, and identifies Fuji Frontier printer profiles/tables, Nikon Scan tables, and other derived LUTs. Their upstream packaging is **not independent clearance** for Actinic distribution. Record and review original terms before bundling. [assets.sha256.json](assets.sha256.json) fingerprints crosstalk, print LUTs, print curves/dyes and ICC files.
- The [completed asset review](distribution-rights.md) supersedes the earlier blanket withholding statement. Five RGB ICCs match CC0 originals exactly; Pakon has an explicit public-domain notice. Vendor-derived data and the grayscale ICC have specific unresolved provenance. No profiles were removed or declared cleared without evidence. No upstream binaries, encrypted DCTLs or original scan media are vendored here.

## Targets and outstanding gates

The user confirms a Linux development machine with Resolve and a separate Windows machine connected to a Nikon Coolscan 8000 ED. The latest local startup record identifies **DaVinci Resolve Studio 21.2.0 build 6, Linux x86_64** (November 14, 2026); see [host evidence](evidence/resolve-host.txt). Python is 3.13.5. Start the CPU host spike on Linux, then require Windows installation, persistence and matched-array parity checks before claiming Windows support. Scanner access remains on Windows; copy suitable prepared scans to Linux for development without requiring scanner hardware there. Windows Resolve version/edition, Windows architecture, capture software/settings, illumination, and input encoding remain unconfirmed. Photo page/Color page support must be tested in the installed host. User scan media and exposure brackets have not been supplied.

| Exit requirement | Verdict |
|---|---|
| Source functions/files and pinned revisions | Implemented for NegPy and OFX; Filmeon source inspection blocked by encryption/license |
| Dependency/license inventory | Checked with exact matches and license evidence; specific asset-provenance exceptions recorded, unconditional all-profile release verdict not established |
| Reproducible original results | Passed for bounded CPU fixtures; real scans, Filmeon, full engine exports and GPU untested |
| Alternative integration decision | Source review complete: retain NegPy; Spektrafilm is an infrastructure reference, no replacement trial prerequisite |
| User deployment targets | Linux development host and Windows/Coolscan capture machine identified; Windows host details and scan encoding pending |
| Upstream coordination | [Ideas discussion #1817](https://github.com/marcinz606/NegPy/discussions/1817) posted, as reported by the project owner; response not reviewed; licensing follow-up deferred |

The reusable-engine discussion is posted at [#1817](https://github.com/marcinz606/NegPy/discussions/1817). The response has not been reviewed and no maintainer endorsement is assumed. The [development plan](../actinic-development-plan-v5.md#1732-deferred-licensing-follow-up--draft-not-posted) includes the separate licensing draft for a later date; it has not been posted. Upstream acceptance is not required for Phase 2.

## Filmeon user-assisted follow-up

The pinned README and first demonstration have now been reviewed; see [workflow review](filmeon-workflow-review.md). The generic controls/node screenshot request is withdrawn. Real scan preparation and matched outputs will be needed for later Actinic parity validation. The Fusion demonstration is excluded at the user's direction. No user-generated executable comparison has been received.

## Distribution-rights follow-up

[License audit](distribution-rights.md), [reproducible asset evidence](evidence/asset-provenance.json), [Spektrafilm review](spektrafilm-review.md), and [22 source-check results](evidence/spektrafilm-checks.txt) record the completed follow-up. Specific unresolved provenance is recorded in the license audit; the deferred licensing draft is included in the development plan. The user-approved main-plan corrections are applied. No paper scope cut, external outreach or release clearance is claimed.
