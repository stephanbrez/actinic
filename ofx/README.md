# Actinic Develop — Phase 2 OFX plugin (CPU only)

One documented build (VAL-BUILD-001 convention):

```sh
cmake -S ofx -B ofx/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ofx/build
```

Outputs `ofx/build/ActinicDevelop.ofx.bundle/Contents/Linux-x86-64/ActinicDevelop.ofx`
(plugin id `org.actinic.Develop`, label "Actinic Develop", grouping "Actinic").

Unit tests (VAL-OFX-001..004, VAL-CAL-001/002, VAL-CROSS-001 plus the port
suite):

```sh
ctest --test-dir ofx/build --output-on-failure
```

Thread-sanitizer build (VAL-OFX-003 render path):

```sh
cmake -S ofx -B ofx/build-tsan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DACTINIC_TSAN=ON
cmake --build ofx/build-tsan
ctest --test-dir ofx/build-tsan --output-on-failure
```

Install / uninstall (VAL-OFX-001), no sudo needed (`/usr/OFX/Plugins` is
user-owned); install removes a leftover Phase 1 `ActinicDevelopSpike.ofx.bundle`:

```sh
ofx/install.sh [BUILD_DIR]      # default: ofx/build
ofx/uninstall.sh
```

Build id: `ACTINIC_BUILD_ID = actinic-p2-<git sha8>+<sha256-8 of the plugin sources>`,
computed at CMake configure time from `git rev-parse HEAD` and the SHA-256 of every
source file under `ofx/src/`; it is embedded in the binary (visible via
`strings .../ActinicDevelop.ofx | grep actinic-p2-`) and in the read-only
**Build ID** param. The configure step re-runs whenever a source file changes,
so the id always matches the built code.

Layout: `src/` plugin + pure core (no OFX headers in
`json/calibration/develop/stats/render_core/normalize/crosstalk_profiles/log/sha256`),
`negpy_ffi/` the Rust staticlib over the pinned negpy_core kernels, `tests/`
ctest binaries, `tools/` the differential (`port_diff`), cross-check
(`cross_check`) and param-doc (`param_doc`) tools.

Calibration schema v2 and the frozen param table:
`docs/phase2/calibration-schema.md`.

Action log: one JSON line per load/describe, instance create, Import, Analyze
and render call, written to `$XDG_DATA_HOME/actinic/phase1.log`
(default `~/.local/share/actinic/phase1.log`), mutex-guarded, never throws.
Each render line carries the build id, param-schema version, calibration
provenance sha256 (or `none`), render scale and render window.
