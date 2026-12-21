// Pure C++ port of NegPy's normalization stage (Phase 2 render path, milestone
// CORE). OFX-free; part of actinic_core. The Rust kernels
// (log_density_open, unmix_log, normalize_log_image) run through the pinned
// negpy_ffi wrapper, so per-element math is bit-identical to NegPy by
// construction; this file ports only the Python orchestration:
//
//   NormalizationProcessor.process (negpy/features/exposure/processor.py:71-185):
//     open log -> crosstalk unmix -> resolve bounds -> WP/BP trims -> normalize
//
// Phase 2 renders with FIXED calibration only: automatic bounds analysis is not
// ported (mission scope; analyze_fn is never called because
// is_local_initialized holds for every calibration, models.py:335-337), and the
// locked/roll-average bounds mixing (use_luma_average / use_color_average) is a
// non-goal, so resolve_bounds_detailed (normalization.py:1059-1076) reduces to
// its unlocked base path here.
#ifndef ACTINIC_NORMALIZE_H
#define ACTINIC_NORMALIZE_H

#include <array>
#include <cstddef>
#include <optional>
#include <string>

namespace actinic {

// negpy.features.process.models.ProcessMode (models.py:14-18); only the display
// strings and the legacy-name fallback matter to the render path.
enum class ProcessMode { C41, BW, E6 };

// ProcessMode(value) with _missing_ (models.py:20-31): display strings match
// exactly, the legacy codes "C41"/"B&W"/"E-6" map, anything else (including "")
// falls back to C41.
ProcessMode processModeFromConfigValue(const std::string &value);

// str(ProcessMode) as used in the crosstalk gate comparison
// (normalization.py:176-179).
const char *processModeDisplay(ProcessMode mode);

// The ProcessConfig subset the normalization render path reads
// (negpy/features/process/models.py ProcessConfig). All densities are positive
// log10 transmittance; floors are the dense end (Dmax side), ceils the thin end
// (Dmin side). Arithmetic happens in double like NegPy's Python floats; the f32
// casts NegPy applies at the kernels happen in makeNormParams.
struct NormalizationConfig {
  // local_floors/local_ceils (models.py:220-221); all-zero floors is NegPy's
  // "uninitialized" sentinel (models.py:335-337) = uncalibrated for Phase 2.
  double local_floors[3] = {0.0, 0.0, 0.0};
  double local_ceils[3] = {0.0, 0.0, 0.0};
  // manual_dmin/manual_dmax (models.py:206-207): manual_dmax replaces the
  // floors, manual_dmin the ceils; each replaces only its own end
  // (normalization.py:1073: `manual_dmax or base.floors`,
  // `manual_dmin or base.ceils`).
  bool has_manual_dmax = false;
  double manual_dmax[3] = {0.0, 0.0, 0.0};
  bool has_manual_dmin = false;
  double manual_dmin[3] = {0.0, 0.0, 0.0};
  // Global offsets + per-channel trims (models.py:228-236, applied via
  // per_channel_point_offsets, models.py:460-476).
  double white_point_offset = 0.0;
  double black_point_offset = 0.0;
  double white_point_trim[3] = {0.0, 0.0, 0.0}; // red, green, blue
  double black_point_trim[3] = {0.0, 0.0, 0.0}; // red, green, blue
  // Crosstalk (models.py:243-249): strength, the baked 9-float row-major matrix
  // (None for "Generic C41" -> DEFAULT_CROSSTALK_MATRIX), and the film process
  // the matrix was derived for, as the raw display string NegPy bakes
  // (crosstalk_process; "" falls back to Color Negative in the gate).
  double crosstalk_strength = 0.0;
  bool has_crosstalk_matrix = false;
  double crosstalk_matrix[9] = {0.0}; // row-major, m[row][col]
  std::string crosstalk_process = "Color Negative";
  // The frame's process mode (context.process_mode).
  ProcessMode process_mode = ProcessMode::C41;
};

// Resolved bounds as NegPy stores them in metrics: pre-trim
// (resolve_bounds_detailed result, processor.py:135) and final
// (after the WP/BP trims, processor.py:174).
struct ResolvedBounds {
  double pre_floors[3];
  double pre_ceils[3];
  double floors[3];
  double ceils[3];
};

// True when the calibration renders at all in Phase 2: any local floor nonzero
// (is_local_initialized, models.py:335-337) and all bounds finite. Everything
// else is the uncalibrated pass-through state (mission decision; all-zero
// floors would make NegPy auto-analyze, which the port never does).
bool calibrationIsCalibrated(const NormalizationConfig &cfg);

// resolve_bounds_detailed (normalization.py:1059-1076) + the WP/BP trim
// application (processor.py:140-152, offsets from per_channel_point_offsets,
// models.py:460-476). Ignores the locked/roll-average branches: use_luma_average
// / use_color_average are Phase 4 non-goals and false in Phase 2, which makes
// mix_luma_color_bounds(base, base) the identity (normalization.py:842-843).
ResolvedBounds resolveBounds(const NormalizationConfig &cfg);

// effective_crosstalk_matrix (normalization.py:168-186) + resolve_crosstalk_matrix
// (normalization.py:189-205), in f64 exactly like the numpy computation:
// strength <= 0 -> none; profile process must equal the frame's process mode
// (bundled profiles are Color Negative, so B&W Negative gates to none);
// M_s = (1-s)I + sM; each row divided by max(row_sum, 1e-6). Returns nullopt for
// the identity path (unmix_log_image returns its input unchanged then).
std::optional<std::array<double, 9>> resolveCrosstalkMatrixF64(const NormalizationConfig &cfg);

// Per-pixel render parameters: the f32 casts NegPy feeds its kernels --
// bounds via np.asarray(bounds.floors, dtype=np.float32)
// (normalization.py:655-656), matrix via
// np.ascontiguousarray(matrix, dtype=np.float32) (normalization.py:211).
struct NormParams {
  float floors[3];
  float ceils[3];
  bool unmix;          // false: no crosstalk (values pass through unchanged)
  float matrix[9];     // row-major, only read when unmix
};

// resolveBounds + resolveCrosstalkMatrixF64 + the f32 casts, in one call.
NormParams makeNormParams(const ResolvedBounds &bounds,
                          const std::optional<std::array<double, 9>> &unmix_f64);

// Convenience: resolve everything from a config.
NormParams makeNormParams(const NormalizationConfig &cfg);

// The three stages over contiguous RGB triple buffers (n3 = 3 * pixel count).
// All four buffers must be distinct (the kernels read their input while writing
// their output). Returns 0 on success or the negpy_ffi error code.
//
// Order and exactness per NormalizationProcessor.process
// (negpy/features/exposure/processor.py:71-185):
//   1. log_density_open on the RGB channels (processor.py:74);
//   2. unmix_log with the f32 matrix, or an exact pass-through when the
//      effective matrix is None (processor.py:86-87, normalization.py:209-210
//      returns the input unchanged; then *unmixed is left untouched and the
//      caller treats the open-log values as the unmixed stage);
//   3. normalize_log_image with the f32 bounds (processor.py:154,
//      normalization.py:652-658).
// Every kernel is elementwise/per-pixel, so results are bit-identical whether
// NegPy runs on the whole image or the port runs on any window of it.
int normalizeStages(const float *rgb, size_t n3, const NormParams &p, float *openLog,
                    float *unmixed, float *normalized);

// Stage calls over a contiguous float RGBA buffer of n pixels (stride 4; the
// RGB triples are gathered, processed, and written back, alpha untouched).
// Returns 0 on success or the negpy_ffi error code. Scratch is O(n).
int normalizeRGBA(const float *src, float *dst, unsigned long n, const NormParams &p);

} // namespace actinic

#endif
