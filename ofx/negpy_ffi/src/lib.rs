//!
//! # Rayon choice (VAL-FFI-003)
//!
//! Every kernel runs through one dedicated, fixed-size rayon pool built on
//! first use (`ThreadPoolBuilder::build()`, one worker per logical CPU) via
//! `ThreadPool::install`. Rationale:
//!
//! - bounded concurrency: the pool size never grows with the number of
//!   concurrent host render threads; the worst case is N pool workers plus M
//!   blocked host threads, both bounded;
//! - isolation: other rayon users in the host process keep the global pool to
//!   themselves and cannot starve the kernels (or be starved by them);
//! - deadlock-free: the kernels are pure fork-join compute (elementwise
//!   `par_chunks`/`par_zip` loops, nothing blocks on external
//!   synchronization) and rayon supports any number of concurrent `install`
//!   calls into one pool;
//! - deterministic: work is partitioned into fixed `1 << 14`-float blocks, so
//!   results are bit-identical regardless of scheduling — proven by the
//!   concurrency ctest (`ofx/tests/test_negpy_ffi.cpp`), bit-exact vs a serial
//!   run, zero TSan reports.
//!
//! A serial pool would be trivially safe but wastes cores on full frames; the
//! global pool has the same guarantees except isolation.
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::slice;
use std::sync::LazyLock;

use negpy_core::analysis;

/// Error codes returned by every entry point; mirrored in
/// `include/negpy_ffi.h`.
pub const NEGPY_OK: i32 = 0;
pub const NEGPY_ERR_NULL_PTR: i32 = 1;
pub const NEGPY_ERR_EMPTY: i32 = 2;
/// `img_len != dst_len` (negpy_core would truncate silently).
pub const NEGPY_ERR_LENGTH_MISMATCH: i32 = 3;
pub const NEGPY_ERR_BAD_SHAPE: i32 = 4;
pub const NEGPY_ERR_PANIC: i32 = 5;

fn pool() -> &'static rayon::ThreadPool {
    static POOL: LazyLock<rayon::ThreadPool> = LazyLock::new(|| {
        rayon::ThreadPoolBuilder::new()
            .build()
            .expect("negpy_ffi: rayon pool construction failed")
    });
    &POOL
}

fn guarded(
    img: *const f32,
    len: usize,
    dst: *mut f32,
    body: impl FnOnce(&[f32], &mut [f32]) + Send,
) -> i32 {
    if img.is_null() || dst.is_null() {
        return NEGPY_ERR_NULL_PTR;
    }
    if len == 0 {
        return NEGPY_ERR_EMPTY;
    }
    // SAFETY: C contract in include/negpy_ffi.h — non-null, valid for `len`
    // float reads (`img`) / writes (`dst`), non-overlapping.
    let img = unsafe { slice::from_raw_parts(img, len) };
    let dst = unsafe { slice::from_raw_parts_mut(dst, len) };
    match catch_unwind(AssertUnwindSafe(|| pool().install(|| body(img, dst)))) {
        Ok(()) => NEGPY_OK,
        Err(_) => NEGPY_ERR_PANIC,
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn negpy_log_density_open(
    img: *const f32,
    img_len: usize,
    dst: *mut f32,
    dst_len: usize,
) -> i32 {
    if img_len != dst_len {
        return NEGPY_ERR_LENGTH_MISMATCH;
    }
    guarded(img, img_len, dst, |img, dst| {
        analysis::log_density_open(img, dst)
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn negpy_unmix_log(
    img: *const f32,
    img_len: usize,
    matrix: *const f32,
    matrix_len: usize,
    dst: *mut f32,
    dst_len: usize,
) -> i32 {
    if img_len != dst_len {
        return NEGPY_ERR_LENGTH_MISMATCH;
    }
    if matrix.is_null() {
        return NEGPY_ERR_NULL_PTR;
    }
    if img_len % 3 != 0 || matrix_len != 9 {
        return NEGPY_ERR_BAD_SHAPE;
    }
    // SAFETY: C contract — `matrix` points to 9 readable floats, row-major.
    let m = unsafe { slice::from_raw_parts(matrix, 9) };
    let m = [
        [m[0], m[1], m[2]],
        [m[3], m[4], m[5]],
        [m[6], m[7], m[8]],
    ];
    guarded(img, img_len, dst, |img, dst| analysis::unmix_log(img, m, dst))
}

#[unsafe(no_mangle)]
pub extern "C" fn negpy_normalize_log_image(
    img: *const f32,
    img_len: usize,
    floors: *const f32,
    floors_len: usize,
    ceils: *const f32,
    ceils_len: usize,
    dst: *mut f32,
    dst_len: usize,
) -> i32 {
    if img_len != dst_len {
        return NEGPY_ERR_LENGTH_MISMATCH;
    }
    if floors.is_null() || ceils.is_null() {
        return NEGPY_ERR_NULL_PTR;
    }
    if img_len % 3 != 0 || floors_len != 3 || ceils_len != 3 {
        return NEGPY_ERR_BAD_SHAPE;
    }
    // SAFETY: C contract — `floors`/`ceils` point to 3 readable floats each.
    let floors = unsafe { slice::from_raw_parts(floors, 3) };
    let ceils = unsafe { slice::from_raw_parts(ceils, 3) };
    let floors = [floors[0], floors[1], floors[2]];
    let ceils = [ceils[0], ceils[1], ceils[2]];
    guarded(img, img_len, dst, |img, dst| {
        analysis::normalize_log_image(img, floors, ceils, dst)
    })
}

/// Test-only: verifies catch_unwind returns NEGPY_ERR_PANIC across the C ABI.
#[unsafe(no_mangle)]
pub extern "C" fn negpy_test_force_panic() -> i32 {
    match catch_unwind(AssertUnwindSafe(|| panic!("negpy_ffi test-only forced panic"))) {
        Ok(()) => NEGPY_OK,
        Err(_) => NEGPY_ERR_PANIC,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const M: [[f32; 3]; 3] = [
        [1.0, 0.0, 0.0],
        [0.25, 0.75, 0.0],
        [0.1, 0.05, 0.85],
    ];
    const M_FLAT: [f32; 9] = [1.0, 0.0, 0.0, 0.25, 0.75, 0.0, 0.1, 0.05, 0.85];
    const FLOORS: [f32; 3] = [-2.5, -2.0, -3.0];
    const CEILS: [f32; 3] = [0.0, -0.5, 1.0];

    fn sample(i: usize) -> f32 {
        let v = ((i * 2654435761 % 2001) as f32) / 1000.0 - 1.0;
        match i % 7 {
            0 => -1.0,
            1 => 1e-8,
            2 => 100.0,
            3 => f32::INFINITY,
            4 => f32::NEG_INFINITY,
            5 => f32::NAN,
            _ => v,
        }
    }

    fn img(len: usize) -> Vec<f32> {
        (0..len).map(sample).collect()
    }

    #[test]
    fn parity_log_density() {
        let img = img(3 * 777);
        let mut ffi = vec![-1.0f32; img.len()];
        let mut direct = vec![-1.0f32; img.len()];
        assert_eq!(
            negpy_log_density_open(img.as_ptr(), img.len(), ffi.as_mut_ptr(), ffi.len()),
            NEGPY_OK
        );
        analysis::log_density_open(&img, &mut direct);
        assert_eq!(
            ffi.iter().map(|v| v.to_bits()).collect::<Vec<_>>(),
            direct.iter().map(|v| v.to_bits()).collect::<Vec<_>>()
        );
    }

    #[test]
    fn parity_unmix() {
        let img = img(3 * 777);
        let mut ffi = vec![-1.0f32; img.len()];
        let mut direct = vec![-1.0f32; img.len()];
        let flat = M_FLAT;
        assert_eq!(
            negpy_unmix_log(
                img.as_ptr(),
                img.len(),
                flat.as_ptr(),
                flat.len(),
                ffi.as_mut_ptr(),
                ffi.len()
            ),
            NEGPY_OK
        );
        analysis::unmix_log(&img, M, &mut direct);
        assert_eq!(
            ffi.iter().map(|v| v.to_bits()).collect::<Vec<_>>(),
            direct.iter().map(|v| v.to_bits()).collect::<Vec<_>>()
        );
    }

    #[test]
    fn parity_normalize() {
        let img = img(3 * 777);
        let mut ffi = vec![-1.0f32; img.len()];
        let mut direct = vec![-1.0f32; img.len()];
        let fl = FLOORS;
        let ce = CEILS;
        assert_eq!(
            negpy_normalize_log_image(
                img.as_ptr(),
                img.len(),
                fl.as_ptr(),
                3,
                ce.as_ptr(),
                3,
                ffi.as_mut_ptr(),
                ffi.len()
            ),
            NEGPY_OK
        );
        analysis::normalize_log_image(&img, FLOORS, CEILS, &mut direct);
        assert_eq!(
            ffi.iter().map(|v| v.to_bits()).collect::<Vec<_>>(),
            direct.iter().map(|v| v.to_bits()).collect::<Vec<_>>()
        );
    }

    #[test]
    fn parity_normalize_degenerate_span() {
        let img = img(3 * 33);
        let floors = [0.5f32; 3];
        let ceils = [0.5f32; 3];
        let mut ffi = vec![-1.0f32; img.len()];
        let mut direct = vec![-1.0f32; img.len()];
        assert_eq!(
            negpy_normalize_log_image(
                img.as_ptr(),
                img.len(),
                floors.as_ptr(),
                3,
                ceils.as_ptr(),
                3,
                ffi.as_mut_ptr(),
                ffi.len()
            ),
            NEGPY_OK
        );
        analysis::normalize_log_image(&img, floors, ceils, &mut direct);
        assert_eq!(
            ffi.iter().map(|v| v.to_bits()).collect::<Vec<_>>(),
            direct.iter().map(|v| v.to_bits()).collect::<Vec<_>>()
        );
    }

    #[test]
    fn null_pointers_are_rejected() {
        let img = img(9);
        let mut dst = vec![0.0f32; 9];
        let flat = M_FLAT;
        assert_eq!(
            negpy_log_density_open(std::ptr::null(), 9, dst.as_mut_ptr(), 9),
            NEGPY_ERR_NULL_PTR
        );
        assert_eq!(
            negpy_log_density_open(img.as_ptr(), 9, std::ptr::null_mut(), 9),
            NEGPY_ERR_NULL_PTR
        );
        assert_eq!(
            negpy_unmix_log(
                std::ptr::null(),
                9,
                flat.as_ptr(),
                9,
                dst.as_mut_ptr(),
                9
            ),
            NEGPY_ERR_NULL_PTR
        );
        assert_eq!(
            negpy_unmix_log(img.as_ptr(), 9, std::ptr::null(), 9, dst.as_mut_ptr(), 9),
            NEGPY_ERR_NULL_PTR
        );
        assert_eq!(
            negpy_unmix_log(img.as_ptr(), 9, flat.as_ptr(), 9, std::ptr::null_mut(), 9),
            NEGPY_ERR_NULL_PTR
        );
        assert_eq!(
            negpy_normalize_log_image(
                img.as_ptr(),
                9,
                std::ptr::null(),
                3,
                CEILS.as_ptr(),
                3,
                dst.as_mut_ptr(),
                9
            ),
            NEGPY_ERR_NULL_PTR
        );
        assert_eq!(
            negpy_normalize_log_image(
                img.as_ptr(),
                9,
                FLOORS.as_ptr(),
                3,
                std::ptr::null(),
                3,
                dst.as_mut_ptr(),
                9
            ),
            NEGPY_ERR_NULL_PTR
        );
        assert_eq!(
            negpy_normalize_log_image(
                img.as_ptr(),
                9,
                FLOORS.as_ptr(),
                3,
                CEILS.as_ptr(),
                3,
                std::ptr::null_mut(),
                9
            ),
            NEGPY_ERR_NULL_PTR
        );
    }

    #[test]
    fn zero_length_is_rejected() {
        let mut dst = vec![0.0f32; 3];
        let flat = M_FLAT;
        assert_eq!(
            negpy_log_density_open(img(1).as_ptr(), 0, dst.as_mut_ptr(), 0),
            NEGPY_ERR_EMPTY
        );
        assert_eq!(
            negpy_unmix_log(img(3).as_ptr(), 0, flat.as_ptr(), 9, dst.as_mut_ptr(), 0),
            NEGPY_ERR_EMPTY
        );
        assert_eq!(
            negpy_normalize_log_image(
                img(3).as_ptr(),
                0,
                FLOORS.as_ptr(),
                3,
                CEILS.as_ptr(),
                3,
                dst.as_mut_ptr(),
                0
            ),
            NEGPY_ERR_EMPTY
        );
    }

    #[test]
    fn length_mismatch_is_rejected_and_dst_untouched() {
        let img = img(6);
        let mut dst = vec![7.5f32; 12];
        let flat = M_FLAT;
        assert_eq!(
            negpy_log_density_open(img.as_ptr(), 6, dst.as_mut_ptr(), 12),
            NEGPY_ERR_LENGTH_MISMATCH
        );
        assert_eq!(
            negpy_unmix_log(img.as_ptr(), 6, flat.as_ptr(), 9, dst.as_mut_ptr(), 12),
            NEGPY_ERR_LENGTH_MISMATCH
        );
        assert_eq!(
            negpy_normalize_log_image(
                img.as_ptr(),
                6,
                FLOORS.as_ptr(),
                3,
                CEILS.as_ptr(),
                3,
                dst.as_mut_ptr(),
                12
            ),
            NEGPY_ERR_LENGTH_MISMATCH
        );
        assert_eq!(
            negpy_log_density_open(img.as_ptr(), 12, dst.as_mut_ptr(), 6),
            NEGPY_ERR_LENGTH_MISMATCH
        );
        assert!(dst.iter().all(|&v| v == 7.5));
    }

    #[test]
    fn wrong_shapes_are_rejected() {
        let src4 = img(4);
        let mut dst = vec![0.0f32; 4];
        let flat = M_FLAT;
        assert_eq!(
            negpy_unmix_log(src4.as_ptr(), 4, flat.as_ptr(), 9, dst.as_mut_ptr(), 4),
            NEGPY_ERR_BAD_SHAPE
        );
        assert_eq!(
            negpy_normalize_log_image(
                src4.as_ptr(),
                4,
                FLOORS.as_ptr(),
                3,
                CEILS.as_ptr(),
                3,
                dst.as_mut_ptr(),
                4
            ),
            NEGPY_ERR_BAD_SHAPE
        );
        assert_eq!(
            negpy_unmix_log(img(9).as_ptr(), 9, flat.as_ptr(), 8, dst.as_mut_ptr(), 9),
            NEGPY_ERR_BAD_SHAPE
        );
        assert_eq!(
            negpy_unmix_log(img(9).as_ptr(), 9, flat.as_ptr(), 10, dst.as_mut_ptr(), 9),
            NEGPY_ERR_BAD_SHAPE
        );
        assert_eq!(
            negpy_normalize_log_image(
                img(9).as_ptr(),
                9,
                FLOORS.as_ptr(),
                2,
                CEILS.as_ptr(),
                3,
                dst.as_mut_ptr(),
                9
            ),
            NEGPY_ERR_BAD_SHAPE
        );
        assert_eq!(
            negpy_normalize_log_image(
                img(9).as_ptr(),
                9,
                FLOORS.as_ptr(),
                3,
                CEILS.as_ptr(),
                4,
                dst.as_mut_ptr(),
                9
            ),
            NEGPY_ERR_BAD_SHAPE
        );
        assert_eq!(
            negpy_log_density_open(src4.as_ptr(), 4, dst.as_mut_ptr(), 4),
            NEGPY_OK
        );
    }

    #[test]
    fn forced_panic_returns_error_code() {
        assert_eq!(negpy_test_force_panic(), NEGPY_ERR_PANIC);
    }
}
