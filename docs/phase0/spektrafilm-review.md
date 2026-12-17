# Spektrafilm OFX source/reuse review

Completed December 17, 2026 against public source commit **86476afc5b077de77e2278e3658d1ba9309892a1**. Pins for this review and supporting projects are in [review-sources.lock.json](review-sources.lock.json). This supersedes the earlier unresolved-source finding.

## Build decision

**Continue Actinic using NegPy. Use Spektrafilm OFX as a targeted host-integration reference; do not fork its whole renderer or substitute its photographic engine.** No Spektrafilm code or assets have been incorporated into Actinic.

Its source contains a real scanned-negative rendering route, not just film emulation. It does not establish NegPy-equivalent analysis, roll/scene calibration, rendering or interchangeable parameters. A hands-on visual comparison is not necessary to answer whether this source supplies the required NegPy integration: it does not. Attractive alternative output would be a separate user product choice, not numerical parity.

The checked public source is not necessarily the current official binary. Its CMake defaults are macOS 0.2.8 and Windows/Linux 0.1.9, with plugin API version 0.2. Do not assign website binary features/versions to this pin without tracing them.

## Concrete reuse opportunities

Paths and line numbers below refer to the pinned `chaert-s/spektrafilm-ofx` repository.

| Surface | Source evidence | Actinic disposition |
|---|---|---|
| OFX action dispatch and suites | `src/SpektraFilmPlugin.cpp::onLoad` (5191), `pluginMain` (5205), `setHost`, exported `OfxGetPlugin` | Useful lifecycle examples. Prefer the already pinned SDK/support examples for the initial small CPU effect; adapt specific patterns only when they solve a demonstrated host problem. |
| Instance lifecycle and parameters | `createInstance` (3886), `destroyInstance` (4074), `readParams`, `instanceChanged` (4102) | Host-owned numeric parameters and explicit user actions are relevant. Reusing the entire large parameter schema would import unrelated film-emulation features. Project persistence still requires a real Resolve test. |
| Host image access | `mapPixelDepth` (897), `fetchImageView` (926), `fetchMutableImageView`, `releaseImage` (981), `render` (4807) | Handles half/float RGBA, row bytes, bounds, image acquisition/release and error returns. Review channel/stride/ROI assumptions when adapting; source reading does not certify this code as safe for every host. |
| ROI and threading | `getRegionOfDefinition` (4763), `getRegionOfInterest` (4773), `render` (4807), `InstanceData::rendererMutex` | Useful source-expansion and resource-lifetime examples. Plugin advertises no host tiles in `describe` (5169); renderer's own tiling is a separate mechanism. No proof that full-frame analysis can safely mutate parameters. |
| Renderer boundary | `src/SpektraRenderer.h::Renderer`, `ImageView`/`MutableImageView` in `SpektraParameters.h` | Small abstract render interface is useful architectural reference. Spektrafilm-specific RenderParams and generated data remain coupled to its engine. Actinic needs NegPy calibration/context and a Rust ownership/error boundary. |
| GPU integration | `src/SpektraVulkanRenderer.cpp::VulkanSharedBackend`, `VulkanRenderer::render`; `src/SpektraMetalRenderer.mm`; `probeMetalGpuBufferRender` | Native Vulkan device creation and CPU image staging are not equivalent to zero-copy Resolve CUDA/OpenCL interoperability. Metal host-buffer support is a separate path. Defer GPU adaptation until CPU NegPy parity exists. CPU host-buffer support is not proof of a pure CPU mathematical renderer. |
| Presets/import | `writePresetFile` (3439), `readPresetSnapshot` (3495), `refreshPresetDropdown` (3612) | Examples for user-triggered persistence, not a portable NegPy calibration schema. Do not copy the ad hoc JSON parsing as a general parser. |
| Linux/Windows packaging | `CMakeLists.txt` platform selection (14–27), runtime-linking option (60), bundle generation; `build_windows.ps1` | Linux x86_64 Vulkan source target and Windows packaging are present. No need to import table generation, release branding or installers into the CPU spike. |

Source links: [OFX wrapper](https://github.com/chaert-s/spektrafilm-ofx/blob/86476afc5b077de77e2278e3658d1ba9309892a1/src/SpektraFilmPlugin.cpp), [renderer boundary](https://github.com/chaert-s/spektrafilm-ofx/blob/86476afc5b077de77e2278e3658d1ba9309892a1/src/SpektraRenderer.h), [build configuration](https://github.com/chaert-s/spektrafilm-ofx/blob/86476afc5b077de77e2278e3658d1ba9309892a1/CMakeLists.txt).

## Negative-specific processing and missing equivalence

`ProcessMode` in `src/SpektraParameters.h` distinguishes PrintSimulation, ScanNegative and ProcessNegative. In `shaders/vulkan/SpektraPrintScan.comp::timedPrintRawFromNegativeLight` (1278), input is decoded, converted to reference XYZ, passed to `processNegativeHanatosRaw`, scaled using a synthetic middle-gray reference and printer timing/exposure, and combined with preflash. The final ProcessNegative branch (1462) develops print density and scans/encodes the result. This is a concrete spectral-print route, not NegPy's block statistics/neutral-axis calibration plus its Digital/paper curve.

Searches of `src/` and the host parameters found no NegPy dependency, roll analyzer, illumination grouping or NegPy calibration import. Percentile uses in the parity scripts measure comparison errors; they do not establish negative auto-analysis. Auto-exposure enums/controls exist, so the conclusion is specifically **no established NegPy-equivalent calibration**, not absence of all automation.

## License disposition

The root code license is GPL-3.0. The pinned official-binary notice explicitly preserves GPL rights for builds made from public GPL source and redistributable resources. This gives a code-reuse path for a GPL-compatible Actinic distribution with original copyright/license notices, modification notices and corresponding source/build materials.

Separate terms cover official binary archives, their non-GPL bundled resources and exported LUTs. They are not a blanket prohibition on GPL source reuse, nor permission to copy every asset from an installed plugin. Do not import official exported LUTs or binary-only resources into Actinic. If code is selected later, audit its actual dependencies and preserve the applicable third-party notices; this review selects no such code yet.

Original notices are preserved under [evidence/licenses](evidence/licenses/). The underlying Python model/data are a separate pinned repository: GPL code and CC BY-SA 4.0 profile data. Neither its license nor the OFX code license changes the requirement to preserve NegPy's photographic behavior.

## Validation and limits

Ran all three existing portable Python test files selected for this source review together: **22 passed**, no skips. [Command/result](evidence/spektrafilm-checks.txt). Eleven cover SDR transfer math/source branches; eleven cover performance-runner orchestration. They do not validate photographic parity, a compiled native plugin, Vulkan/Metal execution, or Resolve installation. No binary was installed, no Resolve project was changed, and no Phase 1 work was started.
