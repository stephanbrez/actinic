# One-time `.drp` template protocol (VAL-HOST-005)

Status: Phase 2 (2026-12-21). The calibrated host checks (W-HOST-B) render
with a fixed calibration that only a human can enter once, through Resolve's
GUI: the scripting API cannot set OFX params. The user imports the committed
host calibration once into a helper-built template project and exports the
project as a `.drp`; every later headless run re-imports that template.

## What the helper does vs what the user does

One command prepares everything scripted and then asks for exactly **5 GUI
steps** (the contract allows ≤ 6):

```
uv run tools/phase2/drp_template_helper.py create
```

Scripted by the helper (no GUI interaction):

1. Refuses if any Resolve is already running (it never touches a session it
   did not launch; use `--connect` to attach to a Resolve you started
   yourself — the helper then does not quit it).
2. Launches Resolve (GUI) and creates project `actinic-p2-template-template`
   with fixed unmanaged settings (davinciYRGB, Full data levels, timeline
   640x512@24, superScale 1).
3. Imports the committed host fixture
   `fixtures/phase2/host/host-fixture-640x512-16bit.tif` (Data Level Full),
   creates the `main` timeline, appends the clip, and attaches
   `org.actinic.Develop` (`Actinic Develop`) at defaults.
4. Prints the exact committed calibration path to paste (below) and the GUI
   steps.
5. Waits (up to 30 min) for the plugin-log `import ok` line whose path is the
   committed calibration and whose sha256 equals the committed file's; import
   rejections are printed with the plugin's reason so the path can be fixed
   and Import pressed again.
 6. Quits the import session. The OFX param values reach the project model
    only when the importing session ends: a same-session `ExportProject`
    writes a truncated effect blob (249 vs 947 bytes observed) and every later
    re-import of the `.drp` renders uncalibrated (found 2026-12-28,
    VAL-HOST-002).
 7. Launches a fresh Resolve session, loads the template project from the
    local database, exports one preview frame and reads the render log line to
    bind the template: build id, `paramSchema` version, `provSha256` (must
    equal the committed calibration sha256), exports the project to
    `cache/phase2-host/template.drp`, writes the manifest
    `cache/phase2-host/template.manifest.json` (drp sha256, build id,
    render-logged param-schema version, calibration path+sha256, fixture
    path+sha256, layout, probe reference), and quits.

Recovery — a `.drp` exported before the param flush (all re-imports render
uncalibrated while the project in the local database still renders
calibrated) is re-exported without any GUI step; the user's Import lives in
the database project:

```
uv run tools/phase2/drp_template_helper.py re-export [--name NAME] [--project NAME]
```

User GUI steps (all in the opened Resolve):

1. Select the fixture clip on the `main` timeline (click it).
2. Open the Inspector (top-left `Inspector` button), `Effects` section.
3. Click into the `Calibration JSON` field of `Actinic Develop` and paste the
   path the helper printed:
   `<repo>/fixtures/phase2/host/host-calibration.json`
4. Click the `Import` button.
5. Check the plugin `Status` reads
   `Calibrated: Fixed, Color Negative (imported from ...)`.

The helper detects the Import and finishes automatically.

## Verify the template

```
uv run tools/phase2/verify_template.py cache/phase2-host/template.drp
```

Records `cache/phase2-host/template.verified.json` with the template binding:
`.drp` sha256, installed plugin build id, render-logged `paramSchema` version,
calibration sha256, fixture sha256. Refuses (exit 2, clear message) when the
template is stale or uncalibrated:

- the `.drp` file no longer matches the manifest's recorded sha256;
- the installed build id differs from the one recorded at creation (any
  `ofx/` change produces a new build id — regenerate the template);
- `fixtures/phase2/host/host-calibration.json` changed;
- `fixtures/phase2/host/host-fixture-640x512-16bit.tif` changed;
- the template is uncalibrated (no Import happened — e.g. a helper dry-run);
- values readable inside the `.drp` disagree with the manifest or the
  committed files (the `.drp` stores OFX params in binary blobs, so the
  manifest — recorded from the render log at creation — is the binding
  record; the calibrated harness additionally compares fresh render-log
  `paramSchema`/`provSha256` lines against it).

Any change to the param ids/param-schema version, the host calibration or the
fixture after the template was made requires the user to remake the template
(re-run `create`; the helper replaces the old project).

## Template layout (decided by the resolution probe)

`tools/phase2/resolution_probe.py` (headless, run before any user GUI step)
sets the timeline resolution to native 640x512, 2x (1280x1024) and 0.5x
(320x256) through the scripting API and checks readback + exported frame
dimensions. Outcome on Resolve Studio 21.2.2 build 9
(`docs/phase2/evidence/probe-20261221T215123Z/probe.json`):

- `Timeline.SetSetting("timelineResolutionWidth", ...)` returns `False` on
  this host (recorded per target as `timelineAttempt`);
- `Project.SetSettings({"timelineResolutionWidth": ..., ...})` works: readback
  matches and exports follow (640x512, 1280x1024, 320x256);
- verdict: **"scripted change works"** → template layout is a **single
  timeline**; the calibrated harness changes the resolution per run with
  `Project.SetSettings` and does not need per-resolution timelines. The probe
  also confirms 0.5x = 320x256 is exactly at Resolve's height clamp boundary
  and renders.

The helper reads the newest `docs/phase2/evidence/probe-*/probe.json` and
falls back to per-resolution timelines (not implemented — would need scripted
grade copy) only if a future probe records "scripted change does not work".

## Dry run (no user steps)

```
uv run tools/phase2/drp_template_helper.py dry-run
```

Performs the identical scripted setup headlessly (GUI fallback), performs
none of the GUI steps, exports the still-uncalibrated project to
`cache/phase2-host/template-dryrun.drp` + manifest, prints the GUI steps it
would have asked for, and quits Resolve. Verifying that export must refuse:

```
$ uv run tools/phase2/verify_template.py cache/phase2-host/template-dryrun.drp
REFUSED: template is uncalibrated (no calibration was imported when it was
exported; helper dry-run?); run drp_template_helper.py create and press
Import, then re-verify
```

## Artifacts

- Committed: `fixtures/phase2/host/` (fixture TIFF + `patches.json` +
  `expected.json` + `SHA256SUMS`), `tools/phase2/host_fixture.py`,
  `tools/phase2/host_expected.py`, `tools/phase2/resolution_probe.py`,
  `tools/phase2/drp_template_helper.py`, `tools/phase2/verify_template.py`,
  this document.
- Local (`cache/phase2-host/`, gitignored): `template.drp` +
  `template.manifest.json` (+ `verified.json`), dry-run equivalents, launch
  logs, preview frames, `*-prebind-plugin-log.json` (the import session's
  plugin log, rotated before the fresh-session binding).
- Local evidence (`docs/phase2/evidence/`, gitignored): probe JSON, harness
  `result.json`, helper dry-run log, verify/refusal demonstrations.
