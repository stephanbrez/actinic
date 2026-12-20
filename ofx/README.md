# Actinic Develop Spike — Phase 1 OFX plugin (CPU only)

One documented build (VAL-BUILD-001):

```sh
cmake -S ofx -B ofx/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ofx/build
```

Outputs `ofx/build/ActinicDevelopSpike.ofx.bundle/Contents/Linux-x86-64/ActinicDevelopSpike.ofx`.

Unit tests (VAL-JSON-*, VAL-XFORM-001, VAL-STATS-001, VAL-RENDER-001/003):

```sh
ctest --test-dir ofx/build --output-on-failure
```

Thread-sanitizer build (VAL-RENDER-003):

```sh
cmake -S ofx -B ofx/build-tsan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DACTINIC_TSAN=ON
cmake --build ofx/build-tsan
ctest --test-dir ofx/build-tsan --output-on-failure
```

Install / uninstall (VAL-BUILD-002), no sudo needed (`/usr/OFX/Plugins` is user-owned):

```sh
ofx/install.sh [BUILD_DIR]      # default: ofx/build
ofx/uninstall.sh
```

Build id: `ACTINIC_BUILD_ID = actinic-p1-<git sha8>+<sha256-8 of the plugin sources>`,
computed at configure time from `git rev-parse HEAD` and the SHA-256 of every
source file under `ofx/src/`; it is embedded in the binary (visible via
`strings .../ActinicDevelopSpike.ofx | grep actinic-p1-`) and in the read-only
**Build ID** param. The configure step re-runs whenever a source file changes,
so the id always matches the built code.

Action log: one JSON line per load/describe, instance create, Import, Analyze
and render call, written to `$XDG_DATA_HOME/actinic/phase1.log`
(default `~/.local/share/actinic/phase1.log`), mutex-guarded, never throws.

Layout: `src/` plugin + pure core (no OFX headers in
`json/calibration/transform/stats/render_core/log`), `tests/` ctest binaries.
