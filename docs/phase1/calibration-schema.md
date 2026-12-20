# Actinic Phase 1 calibration schema + core behaviour

Status: Phase 1 spike (2026-12-18). Everything here is implemented in `ofx/src/`
and exercised by the ctest suite in `ofx/tests/`.

## Calibration JSON (VAL-JSON-001/002)

Schema version 1 — a UTF-8 JSON object with exactly three fields:

```json
{
  "schema_version": 1,
  "gain":   [r, g, b],
  "offset": [r, g, b]
}
```

- `schema_version`: the number `1` (integer-valued). Anything else → unsupported.
- `gain`, `offset`: arrays of exactly 3 finite JSON numbers.
- Bounds: `gain` in `[0.01, 100.0]`, `offset` in `[-10.0, 10.0]` (bounds inclusive).
- No other top-level fields are allowed (typos must fail loudly).
- File size limit: 65536 bytes; larger files are rejected.
- The parser reads the file once, fully, into memory; nothing from inside the
  JSON is ever opened, included or executed — the only path accessed is the one
  the user picked in the `calibrationPath` param.

### File access policy

- `stat()` first; only regular files (`S_ISREG`) are opened, so FIFOs,
  directories and devices (`/dev/zero`, …) are rejected without ever blocking.
- The read is bounded at 65537 bytes even if the file grows after `stat`.
- Symlinks are followed (`stat`): a symlink to a regular file is accepted, a
  symlink to a FIFO/device is rejected, a broken symlink reports "cannot access".
- UTF-8 BOM: rejected with a specific error (strip it and retry).
- Duplicate keys: rejected with a specific error.
- Nesting deeper than 64 levels: rejected (stack-safety).
- Numbers: strict JSON grammar; `NaN`/`Infinity` literals and values outside
  double range are rejected with specific messages.

### Error report

Every rejection throws `actinic::CalibrationError` with one of these codes and a
human-readable message naming the field, value and line where applicable:
`Io` (missing/unreadable path), `NotRegularFile` (FIFO/dir/device, with the type),
`Oversize`, `EmptyFile`, `Bom`, `Malformed` (syntax, incl. NaN/Infinity tokens and
overflow), `DuplicateKey`, `WrongType`, `WrongLength`, `MissingField`,
`UnknownField`, `UnsupportedVersion`, `NotFinite`, `OutOfBounds`.
On any rejection no snapshot value is produced (no partial results).

## Transform (VAL-XFORM-001)

Per channel c ∈ {R,G,B}: `out[c] = in[c] * gain[c] + offset[c]`, alpha copied
bit-exactly. Computed in double, rounded once to float.

- At the default `gain=1, offset=0` the buffer is memcpy'd: bit-exact identity,
  including `-0.0`, NaN and ±Inf (no `x*1+0` round-trip that would flip `-0.0`).
- Non-finite and out-of-range inputs are not clamped: IEEE-754 semantics apply
  (NaN propagates, ±Inf propagates, `out = in*gain+offset` may leave [0,1]).
- Supported pixel format: float RGBA (4 floats/pixel). Other depths/components
  are refused at render with `kOfxStatErrUnsupported` (no crash).

## Statistics (VAL-STATS-001)

`actinic::imageStats(base, rowBytes, x0, y0, x1, y1)` over float RGBA:

- Per channel: min, max, mean (double accumulation, row-major, deterministic).
- `pixelCount`: finite pixels counted.
- A pixel with a non-finite R, G or B component is excluded from **all**
  channel statistics and counted in `nonFiniteCount`.
- Alpha is ignored.
- Empty window: `pixelCount = 0`, min=max=mean=0.
- Pure function of its arguments; identical across repeats and concurrent runs.

## Render core (VAL-RENDER-001)

`actinic::renderWindow(srcBase, srcRowBytes, dstBase, dstRowBytes, window, g)`
writes exactly the pixels of the inclusive-exclusive window `[x0,x1)×[y0,y1)`
(pixel coords, origins may be negative); per-pixel independent, so any
stitching of sub-windows is bit-identical to one full-window render.

## Build id (VAL-HOST-005)

`actinic-p1-<git sha8>+<sha256-8 of all ofx/src/*.{cpp,hpp,h.in}>`, computed at
CMake configure time, embedded in the binary and shown by the read-only
**Build ID** param. Rebuilding the same tree reproduces it; any source change
changes it.

## Action log (VAL-HOST-005)

One JSON line per load/describe, instance create, Import, Analyze and render:

```json
{"ts":"2026-12-18T20:11:02.123Z","pid":1234,"tid":567,"build":"actinic-p1-…",
 "instance":"inst-1","action":"render","status":"ok", ...extra fields...}
```

Destination: `$XDG_DATA_HOME/actinic/phase1.log`, default
`~/.local/share/actinic/phase1.log`. Mutex-guarded, append-only, never throws
into the host.
