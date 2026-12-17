# Filmeon README and first demonstration review

Reviewed December 16, 2026. README pin: `d10d646899601f58ce92b9dbb21d82e3f744d461`. This records documentation and visual evidence, not inspection of encrypted DCTL code.

- README: https://github.com/helios1138/filmeon/blob/d10d646899601f58ce92b9dbb21d82e3f744d461/README.md
- First demo: https://github.com/user-attachments/assets/8d962736-88d7-4b16-8974-ef2e7b3b3076
- YouTube alternative: https://youtu.be/zlM8PYuJGP0
- Download SHA256: `753d95db3b2ea65b8faeb489143ec21b19f349dcf5fcb98fb9fe0bafb8775b60`
- Video: 391.5 seconds, 2612×1628, 30 fps; no audio track reported. Inspected ten overview frames at 0,40,…,360 seconds and a higher-resolution frame at 220 seconds. These samples establish the observations below; this is not continuous frame-by-frame review.
- Video Understanding skill used: `/home/stephan/.local/share/codex/plugins/cache/openai-curated-remote/video-tool/0.3.5/skills/video-understanding/SKILL.md`.
- Fusion demo excluded at the user's direction. No further inspection of it is needed.

## README interpretation

The workflow separates preparation, scan calibration, exposure conversion, color adjustment and output. The README describes raw scanner input; it does not establish the user's scan encoding. Base sampling and reference selection precede density processing. Conversion offers Cineon and Pines approaches with different anchors. Calibration can be shared while exposure and output choices vary by image. This makes the entire node chain, its domain boundaries and settings the comparison unit; comparing a single DCTL alone would omit necessary processing.

## Direct video observations

| Sample | Visible evidence |
|---|---|
| 00:40 | Eight labeled nodes: Zoom → Blur → Base → Scan → Lin → Gamut → CA → ODT. Base is selected; scopes and film border are visible. |
| 01:20 | Scan lower controls include T scale, adjustment toggles, reference options, balance mode and neutral pickers. |
| 02:00 / 02:40 | Scan displays glare, toe, temperature/tint, gamma and per-channel scale controls. |
| 03:20 / 03:40 | Six mixing controls are visible above Scan's other parameters; the viewer/scopes show the current calibration result. These are example settings, not universal defaults. |
| 04:00 / 04:40 | The recording switches images; at 04:40 the graph shows shared-node badges on Base, Scan and Gamut. |
| 05:20 | Lin uses `FilmeonConvert_v1`, `D to E (Pines)`, with DI TF and Film Ref (DWG) enabled; gamma and exposure/white-balance controls are visible. |
| 06:00 | ODT accepts DaVinci Wide Gamut / DaVinci Intermediate; output uses timeline settings. DaVinci tone mapping, a custom input maximum and Forward OOTF are visible. The sampled frame alone does not identify the timeline's output encoding. |

## Implication for Phase 0

The controls and graph are sufficiently documented to stop requesting duplicate screenshots. Use the existing sources to design a matched-input experiment when a real scan and its NegPy settings are available. The recording supports the relevance of independent calibration, conversion and output stages; it does not prove Actinic host feasibility or numerical equivalence. No development-plan changes were made during this review.
