/* C ABI over the pinned negpy_core kernels (VAL-FFI-001..003).
 *
 * The Rust side is ofx/negpy_ffi (staticlib libnegpy_ffi.a, built and linked
 * by ofx/CMakeLists.txt with `cargo build --locked --release`). The NEGPY_*
 * error codes are mirrored as pub consts in the Rust crate.
 *
 * Buffer contract for every entry point:
 *  - `img`/`dst` must be non-null and valid for img_len/dst_len float
 *    reads/writes; they must not overlap (the kernels read img while writing
 *    dst).
 *  - img_len must equal dst_len: negpy_core's par_zip would silently truncate
 *    mismatched lengths; the wrapper rejects them instead (lib.rs:94-100).
 *  - lengths are total float counts: an HxWx3 image is H*W*3 floats and must
 *    be a multiple of 3 for the 3-channel kernels.
 *  - All functions are thread-safe and deterministic: concurrent calls from
 *    any number of host threads produce results bit-identical to a serial
 *    call (dedicated fixed-size rayon pool; rationale in
 *    ofx/negpy_ffi/src/lib.rs).
 */
#ifndef NEGPY_FFI_H
#define NEGPY_FFI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Error codes returned by every entry point. */
enum negpy_status {
  NEGPY_OK = 0,                  /* success */
  NEGPY_ERR_NULL_PTR = 1,        /* a required pointer argument was NULL */
  NEGPY_ERR_EMPTY = 2,           /* img_len or dst_len was 0 */
  NEGPY_ERR_LENGTH_MISMATCH = 3, /* img_len != dst_len */
  NEGPY_ERR_BAD_SHAPE = 4,       /* img_len not a multiple of 3, matrix_len
                                    != 9, floors_len != 3, ceils_len != 3 */
  NEGPY_ERR_PANIC = 5            /* a Rust panic was caught (catch_unwind) */
};

/* log_density_open: log10(max(v, 1e-6)) per element, with +inf mapped to 1
 * first (so 0.0) and NaN/-inf falling to the 1e-6 floor; no upper clamp
 * otherwise (negpy_core analysis.rs:127). Elementwise: no channel constraint
 * on img_len. */
int32_t negpy_log_density_open(const float *img, size_t img_len, float *dst,
                               size_t dst_len);

/* unmix_log: per pixel of an HxWx3 log image,
 * out[c] = sum_k m[c][k] * v[k], f32 products summed in channel order, no
 * clip (negpy_core analysis.rs:149). `matrix` is 9 floats, row-major
 * (m[row][col], row = output channel). */
int32_t negpy_unmix_log(const float *img, size_t img_len, const float *matrix,
                        size_t matrix_len, float *dst, size_t dst_len);

/* normalize_log_image: (v - floor[c]) / (ceil[c] - floor[c]) per channel,
 * unclamped f32; a span under 1e-6 divides by +-1e-6 by the span's sign
 * (negpy_core analysis.rs:256). `floors`/`ceils` are 3 floats each, positive
 * log10 T. */
int32_t negpy_normalize_log_image(const float *img, size_t img_len,
                                  const float *floors, size_t floors_len,
                                  const float *ceils, size_t ceils_len,
                                  float *dst, size_t dst_len);

/* Test-only: forces a panic inside the guarded body to prove that
 * catch_unwind contains Rust panics (returns NEGPY_ERR_PANIC, no unwind
 * across the FFI boundary). Never called by the plugin. */
int32_t negpy_test_force_panic(void);

#ifdef __cplusplus
}
#endif

#endif /* NEGPY_FFI_H */
