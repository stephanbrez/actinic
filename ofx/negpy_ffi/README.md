# negpy_ffi

C-ABI staticlib (`libnegpy_ffi.a`) over the pinned `negpy_core` kernels used by
the Phase 2 normalization path: `log_density_open`, `unmix_log`,
`normalize_log_image`. C header: `include/negpy_ffi.h`. Built and linked by
`ofx/CMakeLists.txt` with a plain `cargo build --locked --release` custom
command (no Corrosion).

- `negpy_core` is pinned to upstream rev
  `95003af8f82a1f9e2fc284b3456f0b4cbff2e667` (git dependency, committed
  `Cargo.lock`); the `python` feature stays off.
- Toolchain 1.99 via `rust-toolchain.toml` (rustup has no default here).
- First build needs network access to clone the pinned NegPy rev; later builds
  are offline (cargo caches the checkout).
- Rayon: one dedicated fixed-size pool built on first use; rationale in
  `src/lib.rs` (VAL-FFI-003).
- TSan (VAL-FFI-003): the C++ concurrency harness runs under
  `-fsanitize=thread` against this uninstrumented staticlib. Rust internals
  (std/rayon/crossbeam atomics) are invisible to TSan in mixed mode, so their
  allocator side effects are suppressed via
  `ofx/tests/tsan-negpy-ffi.supp` (rayon/crossbeam frames only — negpy_core
  or C++ frames still fail the test). `-Zsanitizer=thread` would need a
  nightly rustc; only stable 1.99 is installed here.
- Rust panics are contained by `catch_unwind` and reported as
  `NEGPY_ERR_PANIC`; `negpy_test_force_panic` is the test-only hook proving
  it (VAL-FFI-002).

Tests: `cargo test --locked` (bad-input + parity vs the kernels, bit-exact).
The C++-side ctest is `ofx/tests/test_negpy_ffi.cpp` (bad inputs + 8-thread
concurrency, bit-exact vs serial), also run under the TSan build.
