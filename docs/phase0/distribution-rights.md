# Distribution-rights audit

Updated December 17, 2026. **The source/license investigation is complete as an inventory and release decision record; it is not blanket clearance of every third-party asset.** NegPy remains the Digital/paper engine. None of its profiles have been removed or replaced, and this audit does not silently reduce the requested paper coverage.

The earlier broad statement that paper assets must all be withheld was unsupported. There are documented license paths for code and much of the data, and specific residual provenance questions. All LUT/ICC files discussed below are already in the pinned NegPy tree; they are not a proposed separate Spektrafilm rendering engine.

## Reproducible evidence

[review-sources.lock.json](review-sources.lock.json) pins NegPy, Spektrafilm model/OFX, Compact-ICC-Profiles and cool-colors. [asset-provenance.json](evidence/asset-provenance.json) records hashes, original LUT source tags, exact ICC matches and embedded copyright fields. Original license files are in [evidence/licenses](evidence/licenses/).

The one-off asset audit checked clean source revisions, six bundled ICC files, all nine stock LUTs, and the Pakon source ICC. Its results are retained in the evidence JSON; its experiment tooling is not part of the maintained reference harness. Hash matches establish file identity, not legal permission.

## Code and package obligations

| Component | Finding | Distribution action |
|---|---|---|
| NegPy/Rust core | Root GPL v3; Cargo explicitly GPL-3.0-only | A documented reuse/distribution path exists. Ship applicable notices, modified-source notices, corresponding source and build instructions under compatible terms. Final project license selection still requires an explicit release decision. |
| Native dependencies | Existing `evidence/rust-metadata.json`, upstream Cargo.lock and NOTICE identify permissive MIT/Apache/BSD/Zlib/0BSD alternatives; OpenCV ports carry Apache-2.0 attribution | Preserve selected dependency licenses and OpenCV notices, not just NegPy's root LICENSE. No incompatible declared native dependency license was identified in the recorded graph. This is declared-license inspection, not a fresh audit of every dependency's source. |
| OpenFX SDK | Pinned BSD-3-Clause | Retain SDK notices. Standard API availability still requires Resolve runtime validation. |
| Python reference environment | Locked in earlier evidence; includes rawpy, PyQt/Qt, wgpu and other runtime packages | Reference harness only. Do not equate installing these for local tests with deciding to bundle the whole GUI environment in OFX. Audit actual release contents when packaging. |
| Optional Spektrafilm OFX code | Public source GPL-3.0, separate binary/resource notices | Reuse of selected public code is possible with GPL obligations. No code selected or copied. Official exported LUT restrictions do not authorize taking those LUTs as Actinic assets. See [source review](spektrafilm-review.md). |

## All nine bundled NegPy LUTs

| File | Traced source / license evidence | Audit disposition |
|---|---|---|
| `pakon.npz` | Generator reads `tests/fixtures/RGBScan.icc`; its actual embedded copyright field states **No copyright, public domain**. Hash and field captured. | Previously missing explicit declaration found. Preserve provenance; no separate permission request identified for this source profile. |
| `kodak_e4021.npz` | NegPy NOTICE credits Andrea Volpato's Spektrafilm spectral traces under CC BY-SA 4.0; generator uses CIE observer/D50 data. | Documented reuse path with attribution, license and modification information; preserve both Spektrafilm and CIE provenance. |
| `kodak_2393.npz` | NegPy NOTICE credits Spektrafilm H-1-2393t traces under CC BY-SA 4.0; generator uses CIE and Kinoton spectrum from Colour v0.4.6. | Same attribution/share-alike path; retain Colour's BSD notice for the spectrum source. |
| `kodak_e4070.npz` | Generator/NPZ tags identify Kodak E-4070 dye data; dye CSV has no separate grant. NegPy's root GPL covers its contributions, but no separate original-datasheet grant was located. | Record numerical-data provenance for release review. Do not mislabel this as a proven Spektrafilm trace or declare the measurements unusable solely because the datasheet is copyrighted. |
| `kodak_2383.npz` | Generator/NPZ tags identify Kodak H-1-2383 dye data; same CIE/Colour integration. | Same residual original-data question as E-4070. No claim of prohibited use or independent clearance. |
| `fuji_ca_dpii.npz` | Frontier-PD CA-DPII V3 printer profile, not included as source; NOTICE identifies vendor-derived parameters as well as LUT. | No explicit original-profile derivative-redistribution grant found in pinned materials or targeted public searches. Clarify that specific provenance before final packaging; this is not a finding against every paper. |
| `fuji_ca_hd.npz` | Frontier-PD CA-HD V3a printer profile, same provenance class | Same specific open question as DPII. |
| `frontier.npz` | A1 v7.6 Frontier 350/370 ColorData tables, source not included | No original-table derivative-distribution grant established. A generated LUT need not carry the same rights as raw tables, but this audit does not decide that legal question. |
| `nikon_scan.npz` | Nikon Scan CML4/LS-5000 tables, with cool-colors as provenance lead | **Concrete exception found:** cool-colors LICENSE explicitly excludes Nikon tables from its MIT grant and reserves Nikon rights. This does not itself decide rights in NegPy's generated transform; it prevents using the MIT label as clearance for those tables. |

[Spektrafilm's data license](https://github.com/andreavolpato/spektrafilm/blob/3bb2c2d2801ff68b92019cf1dbcbb133d60832bc/SPEKTRAFILM_LICENSE.txt) distinguishes CC obligations from additional requests. Retain author, canonical source, CC notice and modification history. [CC's compatibility list](https://creativecommons.org/compatible-licenses/) permits GPLv3 contributions to adaptations of BY-SA 4.0, one way, with special considerations. Preserve the original CC material/attribution rather than declaring all original assets relicensed by repository location.

The spectral LUT generator explicitly uses CIE XYZ 1931, D50 and D65 datasets. Their official metadata each declares CC BY-SA 4.0: [observer](https://files.cie.co.at/Publications-datasets/CIE_xyz_1931_2deg.csv_metadata.json), [D50](https://files.cie.co.at/Publications-datasets/CIE_std_illum_D50.csv_metadata.json), [D65](https://files.cie.co.at/Publications-datasets/CIE_std_illum_D65.csv_metadata_v2.json). Colour v0.4.6's [license](https://github.com/colour-science/colour/blob/v0.4.6/LICENSE) is BSD-3-Clause. These grants resolve those generation-input questions; they do not resolve an unrelated vendor table's rights.

## All six bundled NegPy ICC files

| File | Finding | Disposition |
|---|---|---|
| `AdobeCompat-v4.icc` | SHA256 exactly matches Compact-ICC-Profiles `profiles/AdobeCompat-v4.icc` | CC0 source verified |
| `sRGB-v4.icc` | Exact matching original | CC0 source verified |
| `DisplayP3-v4.icc` | Exact matching original | CC0 source verified |
| `ProPhoto-v4.icc` | Exact matching original | CC0 source verified |
| `Rec2020-v4.icc` | Exact matching original | CC0 source verified |
| `GrayGamma2.2.icc` | Embedded Apple copyright, no match in Compact ICC set; introduced in NegPy commit 770c1b1c; no additional grant found | Specific unresolved redistribution provenance; not CC0 by association. It is an export-profile question, not a missing paper-renderer license. |

The CC0 match is against commit `bdd84663061bc4ae95ca70decff54f581e27f702`; full hashes are in the evidence. Digital `neutral` uses no stock LUT. OFX numeric output need not bundle any export ICC profile; Resolve can handle declared RGB output encoding. That is a feasible integration route, not a decision to remove physical-paper support.

## Other profile data and final disposition

`papers.py` constants and `crosstalk/` remain upstream processing assets. NOTICE attributes Status A/Kodak 2393/consumer-film crosstalk fits to Spektrafilm data; carry its CC attribution and modifications. Ultra Endura and Ektacolor Edge constants are fitted from Kodak datasheet paths (`scripts/digitize_datasheet_curves.py`), and Fuji paper constants share the printer-profile provenance above. The release review must cover derived constants as well as `.npz` files, so removing a LUT alone would not settle provenance. No automatic removal is implemented.

The public code route is established, five ICC questions and Pakon are resolved, and the remaining questions have specific sources and dispositions. A blanket statement that all paper output is unlicensed would be wrong. A blanket statement that repository GPL overrides explicitly reserved third-party rights would also be wrong.

For Phase 0, the inventory/check is now performed with documented exceptions. An unconditional full-profile redistribution verdict is **not established**. The [development plan](../actinic-development-plan-v5.md#1732-deferred-licensing-follow-up--draft-not-posted) includes a focused provenance question for a later date; that licensing message has not been posted. The separate engine-reuse discussion is already posted at [#1817](https://github.com/marcinz606/NegPy/discussions/1817). Without clarification or an explicit user-approved packaging/risk decision, those exceptions cannot honestly be called cleared. This report does not change scope or the main plan, and does not start Phase 1.
