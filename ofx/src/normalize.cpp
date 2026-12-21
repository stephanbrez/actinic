#include "normalize.hpp"

#include "negpy_ffi.h"

#include <cmath>
#include <cstring>
#include <vector>

namespace actinic {

namespace {

// DEFAULT_CROSSTALK_MATRIX (negpy/features/process/models.py:138), used when the
// config carries no baked matrix ("Generic C41", whose get_matrix returns None,
// negpy/services/assets/crosstalk.py:212-219).
constexpr double kDefaultCrosstalkMatrix[9] = {1.0, -0.05, -0.02, -0.04, 1.0,
                                               -0.08, -0.01, -0.1, 1.0};

constexpr const char *kModeC41 = "Color Negative";
constexpr const char *kModeBW = "B&W Negative";
constexpr const char *kModeE6 = "Transparency";

} // namespace

ProcessMode processModeFromConfigValue(const std::string &value) {
  // ProcessMode._missing_ (models.py:20-31): exact display strings, then the
  // legacy codes, then the C41 fallback ("an unrecognised mode has always
  // rendered as color negative").
  if (value == kModeC41 || value == "C41") return ProcessMode::C41;
  if (value == kModeBW || value == "B&W") return ProcessMode::BW;
  if (value == kModeE6 || value == "E-6") return ProcessMode::E6;
  return ProcessMode::C41;
}

const char *processModeDisplay(ProcessMode mode) {
  switch (mode) {
  case ProcessMode::BW: return kModeBW;
  case ProcessMode::E6: return kModeE6;
  case ProcessMode::C41: return kModeC41;
  }
  return kModeC41;
}

bool calibrationIsCalibrated(const NormalizationConfig &cfg) {
  // is_local_initialized (models.py:335-337): any(v != 0.0 for v in
  // local_floors). NaN floors compare != 0.0, so a NaN floor passes here; the
  // finite check below catches it (non-finite bounds are uncalibrated).
  bool anyFloor = false;
  for (int c = 0; c < 3; ++c) {
    if (cfg.local_floors[c] != 0.0) anyFloor = true;
    if (!std::isfinite(cfg.local_floors[c]) || !std::isfinite(cfg.local_ceils[c]))
      return false;
  }
  if (cfg.has_manual_dmax)
    for (int c = 0; c < 3; ++c)
      if (!std::isfinite(cfg.manual_dmax[c])) return false;
  if (cfg.has_manual_dmin)
    for (int c = 0; c < 3; ++c)
      if (!std::isfinite(cfg.manual_dmin[c])) return false;
  return anyFloor;
}

ResolvedBounds resolveBounds(const NormalizationConfig &cfg) {
  ResolvedBounds out;
  // base = LogNegativeBounds(local_floors, local_ceils)
  // (normalization.py:1069: the is_local_initialized branch; auto-analysis and
  // the locked branches are Phase 2/4 non-goals, see the header comment).
  for (int c = 0; c < 3; ++c) {
    // manual_dmax or base.floors / manual_dmin or base.ceils
    // (normalization.py:1073): each manual end replaces only its own end.
    out.floors[c] = cfg.has_manual_dmax ? cfg.manual_dmax[c] : cfg.local_floors[c];
    out.ceils[c] = cfg.has_manual_dmin ? cfg.manual_dmin[c] : cfg.local_ceils[c];
  }
  for (int c = 0; c < 3; ++c) {
    out.pre_floors[c] = out.floors[c];
    out.pre_ceils[c] = out.ceils[c];
  }
  // per_channel_point_offsets (models.py:460-476): global offset + per-channel
  // trim.
  double wp3[3], bp3[3];
  for (int c = 0; c < 3; ++c) {
    wp3[c] = cfg.white_point_offset + cfg.white_point_trim[c];
    bp3[c] = cfg.black_point_offset + cfg.black_point_trim[c];
  }
  // processor.py:141-152: the trims apply only when any offset is nonzero, and
  // then add to the resolved bounds (NaNs keep the branch taken, like Python's
  // `v != 0.0`).
  bool anyOffset = false;
  for (int c = 0; c < 3; ++c)
    if (wp3[c] != 0.0 || bp3[c] != 0.0) anyOffset = true;
  if (anyOffset)
    for (int c = 0; c < 3; ++c) {
      out.floors[c] = out.floors[c] + wp3[c];
      out.ceils[c] = out.ceils[c] + bp3[c];
    }
  return out;
}

std::optional<std::array<double, 9>>
resolveCrosstalkMatrixF64(const NormalizationConfig &cfg) {
  // effective_crosstalk_matrix (normalization.py:175-179): profile_mode is the
  // raw baked crosstalk_process string, "" falling back to Color Negative; the
  // gate compares it to str(process_mode) with no further coercion.
  const std::string profileMode =
      cfg.crosstalk_process.empty() ? kModeC41 : cfg.crosstalk_process;
  if (profileMode != processModeDisplay(cfg.process_mode)) return std::nullopt;

  // resolve_crosstalk_matrix (normalization.py:191-205).
  if (cfg.crosstalk_strength <= 0.0) return std::nullopt;
  const double *m =
      cfg.has_crosstalk_matrix ? cfg.crosstalk_matrix : kDefaultCrosstalkMatrix;
  const double s = cfg.crosstalk_strength;
  std::array<double, 9> applied;
  double rowSums[3];
  for (int r = 0; r < 3; ++r) {
    double sum = 0.0;
    for (int c = 0; c < 3; ++c) {
      // np.eye(3) * (1-s) + cal * s: off-diagonals are exactly cal*s because
      // 0.0*(1-s) == 0.0 and 0.0 + v == v.
      applied[static_cast<size_t>(r) * 3 + c] =
          (r == c ? (1.0 - s) : 0.0) + m[r * 3 + c] * s;
      // np.sum(axis=1) over 3 elements: left-to-right.
      sum += applied[static_cast<size_t>(r) * 3 + c];
    }
    rowSums[r] = sum;
  }
  for (int r = 0; r < 3; ++r) {
    const double d = rowSums[r] < 1e-6 ? 1e-6 : rowSums[r]; // np.maximum(row_sums, 1e-6)
    for (int c = 0; c < 3; ++c) applied[static_cast<size_t>(r) * 3 + c] /= d;
  }
  return applied;
}

NormParams makeNormParams(const ResolvedBounds &bounds,
                          const std::optional<std::array<double, 9>> &unmix_f64) {
  NormParams p{};
  for (int c = 0; c < 3; ++c) {
    // normalize_log_image's bounds cast (normalization.py:655-656).
    p.floors[c] = static_cast<float>(bounds.floors[c]);
    p.ceils[c] = static_cast<float>(bounds.ceils[c]);
  }
  p.unmix = unmix_f64.has_value();
  if (p.unmix)
    for (int i = 0; i < 9; ++i)
      // unmix_log_image's matrix cast (normalization.py:211).
      p.matrix[i] = static_cast<float>((*unmix_f64)[static_cast<size_t>(i)]);
  return p;
}

NormParams makeNormParams(const NormalizationConfig &cfg) {
  return makeNormParams(resolveBounds(cfg), resolveCrosstalkMatrixF64(cfg));
}

int normalizeStages(const float *rgb, size_t n3, const NormParams &p, float *openLog,
                    float *unmixed, float *normalized) {
  if (!rgb || !openLog || !unmixed || !normalized || n3 == 0) return NEGPY_ERR_NULL_PTR;

  // processor.py:74: log_density_open on the linear RGB.
  int st = negpy_log_density_open(rgb, n3, openLog, n3);
  if (st != NEGPY_OK) return st;

  // processor.py:86-87: unmix on the log densities; the identity path returns
  // the input unchanged (normalization.py:209-210).
  const float *cur = openLog;
  if (p.unmix) {
    st = negpy_unmix_log(openLog, n3, p.matrix, 9, unmixed, n3);
    if (st != NEGPY_OK) return st;
    cur = unmixed;
  }

  // processor.py:154: normalize with the final bounds.
  return negpy_normalize_log_image(cur, n3, p.floors, 3, p.ceils, 3, normalized, n3);
}

int normalizeRGBA(const float *src, float *dst, unsigned long n, const NormParams &p) {
  if (!src || !dst || n == 0) return NEGPY_ERR_NULL_PTR;
  const size_t n3 = static_cast<size_t>(n) * 3;
  // One scratch block: RGB gather / open log, unmix output, normalize output.
  std::vector<float> scratch(n3 * 4);
  float *rgb = scratch.data();
  float *openLog = scratch.data() + n3;
  float *unmixed = scratch.data() + 2 * n3;
  float *normalized = scratch.data() + 3 * n3;

  for (size_t i = 0; i < n; ++i) {
    rgb[i * 3 + 0] = src[i * 4 + 0];
    rgb[i * 3 + 1] = src[i * 4 + 1];
    rgb[i * 3 + 2] = src[i * 4 + 2];
  }

  const int st = normalizeStages(rgb, n3, p, openLog, unmixed, normalized);
  if (st != NEGPY_OK) return st;

  for (size_t i = 0; i < n; ++i) {
    dst[i * 4 + 0] = normalized[i * 3 + 0];
    dst[i * 4 + 1] = normalized[i * 3 + 1];
    dst[i * 4 + 2] = normalized[i * 3 + 2];
    dst[i * 4 + 3] = src[i * 4 + 3]; // alpha untouched
  }
  return NEGPY_OK;
}

} // namespace actinic
