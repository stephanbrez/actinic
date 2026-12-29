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

enum class ProcessMode { C41, BW, E6 };

ProcessMode processModeFromConfigValue(const std::string &value);

const char *processModeDisplay(ProcessMode mode);

struct NormalizationConfig {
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
  double white_point_offset = 0.0;
  double black_point_offset = 0.0;
  double white_point_trim[3] = {0.0, 0.0, 0.0};
  double black_point_trim[3] = {0.0, 0.0, 0.0};
  // Crosstalk (models.py:243-249): strength, the baked 9-float row-major matrix
  // (None for "Generic C41" -> DEFAULT_CROSSTALK_MATRIX), and the film process
  // the matrix was derived for, as the raw display string NegPy bakes
  // (crosstalk_process; "" falls back to Color Negative in the gate).
  double crosstalk_strength = 0.0;
  bool has_crosstalk_matrix = false;
  double crosstalk_matrix[9] = {0.0}; // row-major, m[row][col]
  std::string crosstalk_process = "Color Negative";
  ProcessMode process_mode = ProcessMode::C41;
};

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

ResolvedBounds resolveBounds(const NormalizationConfig &cfg);

std::optional<std::array<double, 9>> resolveCrosstalkMatrixF64(const NormalizationConfig &cfg);

struct NormParams {
  float floors[3];
  float ceils[3];
  bool unmix;
  float matrix[9];     // row-major, only read when unmix
};

NormParams makeNormParams(const ResolvedBounds &bounds,
                          const std::optional<std::array<double, 9>> &unmix_f64);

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

int normalizeRGBA(const float *src, float *dst, unsigned long n, const NormParams &p);

}

#endif
