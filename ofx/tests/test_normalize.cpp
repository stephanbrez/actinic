// VAL-PORT-003 (bounds precedence + f32 cast), VAL-PORT-004 (matrix resolve,
// gating, neutral preservation), VAL-PORT-005 (edge-value table vs the NegPy
// goldens, alpha pass-through), VAL-PORT-006 (affine fit, no clamp).
#include "normalize.hpp"
#include "render_core.hpp"
#include "test_util.hpp"
#include "npz.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <vector>

using namespace actinic;

namespace {

bool bitEqual(float a, float b) {
  if (std::isnan(a) && std::isnan(b)) return true;
  return std::memcmp(&a, &b, sizeof(float)) == 0;
}

bool bitEqual(double a, double b) {
  if (std::isnan(a) && std::isnan(b)) return true;
  return std::memcmp(&a, &b, sizeof(double)) == 0;
}

// The golden "base" config (tools/phase2/reference.py _build_cases).
NormalizationConfig baseConfig() {
  NormalizationConfig c;
  double floors[3] = {-3.2, -3.1, -3.0};
  double ceils[3] = {0.0, -0.06, -0.12};
  std::memcpy(c.local_floors, floors, sizeof floors);
  std::memcpy(c.local_ceils, ceils, sizeof ceils);
  return c;
}

// ---------- VAL-PORT-003: bounds resolution ----------

void testBoundsNoOverrides() {
  const NormalizationConfig c = baseConfig();
  const ResolvedBounds b = resolveBounds(c);
  for (int i = 0; i < 3; ++i) {
    CHECK(bitEqual(b.pre_floors[i], c.local_floors[i]));
    CHECK(bitEqual(b.pre_ceils[i], c.local_ceils[i]));
    CHECK(bitEqual(b.floors[i], c.local_floors[i]));
    CHECK(bitEqual(b.ceils[i], c.local_ceils[i]));
  }
}

void testManualDminReplacesCeilsOnly() {
  NormalizationConfig c = baseConfig();
  const double dmin[3] = {0.02, -0.04, -0.08};
  c.has_manual_dmin = true;
  std::memcpy(c.manual_dmin, dmin, sizeof dmin);
  const ResolvedBounds b = resolveBounds(c);
  for (int i = 0; i < 3; ++i) {
    CHECK(bitEqual(b.floors[i], c.local_floors[i])); // floors untouched
    CHECK(bitEqual(b.ceils[i], dmin[i]));
  }
}

void testManualDmaxReplacesFloorsOnly() {
  NormalizationConfig c = baseConfig();
  const double dmax[3] = {-3.4, -3.3, -3.2};
  c.has_manual_dmax = true;
  std::memcpy(c.manual_dmax, dmax, sizeof dmax);
  const ResolvedBounds b = resolveBounds(c);
  for (int i = 0; i < 3; ++i) {
    CHECK(bitEqual(b.floors[i], dmax[i]));
    CHECK(bitEqual(b.ceils[i], c.local_ceils[i])); // ceils untouched
  }
}

void testManualBothAndTrims() {
  NormalizationConfig c = baseConfig();
  const double dmax[3] = {-3.4, -3.3, -3.2};
  const double dmin[3] = {0.02, -0.04, -0.08};
  c.has_manual_dmax = true;
  c.has_manual_dmin = true;
  std::memcpy(c.manual_dmax, dmax, sizeof dmax);
  std::memcpy(c.manual_dmin, dmin, sizeof dmin);
  c.white_point_offset = -0.05;
  c.black_point_offset = 0.04;
  c.white_point_trim[0] = 0.03;  // red
  c.white_point_trim[2] = -0.02; // blue
  c.black_point_trim[1] = 0.02;  // green
  const ResolvedBounds b = resolveBounds(c);
  const double wp3[3] = {-0.05 + 0.03, -0.05 + 0.0, -0.05 + -0.02};
  const double bp3[3] = {0.04 + 0.0, 0.04 + 0.02, 0.04 + 0.0};
  for (int i = 0; i < 3; ++i) {
    // pre-trim = the manual-replaced ends (processor.py:135); final = +trims
    // (processor.py:142-152); per_channel_point_offsets, models.py:460-476.
    CHECK(bitEqual(b.pre_floors[i], dmax[i]));
    CHECK(bitEqual(b.pre_ceils[i], dmin[i]));
    CHECK(bitEqual(b.floors[i], dmax[i] + wp3[i]));
    CHECK(bitEqual(b.ceils[i], dmin[i] + bp3[i]));
  }
}

void testTrimGate() {
  // All-zero offsets leave the bounds alone (processor.py:141); a NaN offset
  // keeps the branch taken, like Python's `v != 0.0`.
  NormalizationConfig c = baseConfig();
  c.white_point_offset = 0.0;
  const ResolvedBounds b = resolveBounds(c);
  for (int i = 0; i < 3; ++i) CHECK(bitEqual(b.floors[i], c.local_floors[i]));
  c.white_point_offset = std::numeric_limits<double>::quiet_NaN();
  const ResolvedBounds bn = resolveBounds(c);
  for (int i = 0; i < 3; ++i) CHECK(std::isnan(bn.floors[i]));
}

void testF32CastOfBounds() {
  // makeNormParams casts the resolved bounds to f32 exactly like
  // normalize_log_image (normalization.py:655-656).
  NormalizationConfig c = baseConfig();
  const ResolvedBounds b = resolveBounds(c);
  const NormParams p = makeNormParams(b, std::nullopt);
  for (int i = 0; i < 3; ++i) {
    CHECK(bitEqual(p.floors[i], static_cast<float>(b.floors[i])));
    CHECK(bitEqual(p.ceils[i], static_cast<float>(b.ceils[i])));
    CHECK(!p.unmix);
  }
}

void testCalibrationPredicate() {
  CHECK(!calibrationIsCalibrated(NormalizationConfig{})); // all-zero floors
  CHECK(calibrationIsCalibrated(baseConfig()));
  NormalizationConfig c = baseConfig();
  c.local_ceils[1] = std::numeric_limits<double>::quiet_NaN();
  CHECK(!calibrationIsCalibrated(c)); // non-finite bounds are uncalibrated
  c = baseConfig();
  c.has_manual_dmax = true;
  c.manual_dmax[2] = std::numeric_limits<double>::infinity();
  CHECK(!calibrationIsCalibrated(c));
}

// ---------- VAL-PORT-004: crosstalk matrix resolution ----------

std::array<double, 9> expectedResolve(const double m[9], double s) {
  // The normalization.py:196-201 arithmetic, written out independently.
  std::array<double, 9> out{};
  for (int r = 0; r < 3; ++r) {
    double row[3];
    for (int c = 0; c < 3; ++c) row[c] = (r == c ? 1.0 - s : 0.0) + m[r * 3 + c] * s;
    const double sum = row[0] + row[1] + row[2];
    const double d = sum < 1e-6 ? 1e-6 : sum;
    for (int c = 0; c < 3; ++c) out[static_cast<size_t>(r) * 3 + c] = row[c] / d;
  }
  return out;
}

void testStrengthZeroIsIdentity() {
  NormalizationConfig c = baseConfig();
  c.crosstalk_strength = 0.0;
  c.has_crosstalk_matrix = true;
  for (int i = 0; i < 9; ++i) c.crosstalk_matrix[i] = 0.5; // even a baked matrix
  CHECK(!resolveCrosstalkMatrixF64(c).has_value()); // strength <= 0 -> none
  const NormParams p = makeNormParams(c);
  CHECK(!p.unmix);
}

void testResolveMatchesFormula() {
  // Generic C41 (no baked matrix -> DEFAULT_CROSSTALK_MATRIX) and a baked stock
  // profile, at partial and full strength.
  const double stock[9] = {1.0, -0.0739, -0.0004, -0.0972, 1.0, -0.0692, -0.1037, 0.0157, 1.0};
  for (int variant = 0; variant < 2; ++variant) {
    NormalizationConfig c = baseConfig();
    if (variant == 1) {
      c.has_crosstalk_matrix = true;
      std::memcpy(c.crosstalk_matrix, stock, sizeof stock);
    }
    static const double kGeneric[9] = {1.0, -0.05, -0.02, -0.04, 1.0,
                                       -0.08, -0.01, -0.1, 1.0};
    for (double s : {0.25, 0.5, 1.0}) {
      c.crosstalk_strength = s;
      const auto got = resolveCrosstalkMatrixF64(c);
      CHECK(got.has_value());
      const double *m = variant == 0 ? kGeneric : stock;
      const auto want = expectedResolve(m, s);
      for (int i = 0; i < 9; ++i) CHECK(bitEqual((*got)[i], want[i]));
    }
  }
}

void testRowSumFloor() {
  // A row summing to <= 1e-6 divides by 1e-6 (np.maximum(row_sums, 1e-6)).
  NormalizationConfig c = baseConfig();
  c.crosstalk_strength = 1.0;
  const double m[9] = {1.0, 1.0, -2.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
  c.has_crosstalk_matrix = true;
  std::memcpy(c.crosstalk_matrix, m, sizeof m);
  const auto got = resolveCrosstalkMatrixF64(c);
  CHECK(got.has_value());
  CHECK(bitEqual((*got)[0], 1.0e6));
  CHECK(bitEqual((*got)[1], 1.0e6));
  CHECK(bitEqual((*got)[2], -2.0e6));
}

void testProcessGate() {
  // Bundled profiles are Color Negative (services/assets/crosstalk.py
  // _scan_processes), so B&W Negative gates them to none
  // (normalization.py:175-179); the gate compares the raw baked string.
  NormalizationConfig c = baseConfig();
  c.crosstalk_strength = 1.0;
  c.crosstalk_process = "Color Negative";
  CHECK(resolveCrosstalkMatrixF64(c).has_value());
  c.process_mode = ProcessMode::BW;
  CHECK(!resolveCrosstalkMatrixF64(c).has_value());
  c.crosstalk_process = "B&W Negative";
  CHECK(resolveCrosstalkMatrixF64(c).has_value());
  c.crosstalk_process = ""; // falsy baked string falls back to Color Negative
  c.process_mode = ProcessMode::C41;
  CHECK(resolveCrosstalkMatrixF64(c).has_value());
  c.process_mode = ProcessMode::BW;
  CHECK(!resolveCrosstalkMatrixF64(c).has_value());
  // Legacy code "C41" is NOT coerced on crosstalk_process (no __post_init__
  // rename for that field): it fails the display-string comparison.
  c.crosstalk_process = "C41";
  c.process_mode = ProcessMode::C41;
  CHECK(!resolveCrosstalkMatrixF64(c).has_value());
}

void testNeutralPreservation() {
  // Equal-log inputs stay equal after the unmix: row-normalized matrices
  // redistribute channel differences only (normalization.py:191-194). Checked
  // on the unmixed stage -- the normalize stage then applies per-channel
  // bounds, which legitimately differ per channel.
  NormalizationConfig c = baseConfig();
  c.crosstalk_strength = 1.0;
  c.has_crosstalk_matrix = true;
  const double ektar[9] = {1.0, -0.0739, -0.0004, -0.0972, 1.0, -0.0692, -0.1037, 0.0157, 1.0};
  std::memcpy(c.crosstalk_matrix, ektar, sizeof ektar);
  const NormParams p = makeNormParams(c);
  CHECK(p.unmix);
  for (float v : {1e-6f, 1e-3f, 0.25f, 0.5f, 1.0f, 2.0f}) { // logs -6..0.3
    const float in[4] = {v, v, v, 1.0f};
    float openLog[3], unmixed[3], normalized[3];
    CHECK(normalizeStages(in, 3, p, openLog, unmixed, normalized) == 0);
    CHECK(openLog[0] == openLog[1] && openLog[1] == openLog[2]);
    const float spread = std::max({std::fabs(unmixed[0] - unmixed[1]),
                                   std::fabs(unmixed[1] - unmixed[2]),
                                   std::fabs(unmixed[0] - unmixed[2])});
    CHECK(spread <= 1e-6f * std::max(1.0f, std::fabs(unmixed[0])));
  }
}

// ---------- VAL-PORT-005: edge values vs the NegPy goldens ----------

const char *fixtureDir() {
  const char *d = std::getenv("ACTINIC_FIXTURE_DIR");
  return d ? d : ".";
}

void testEdgeValueTable() {
  std::map<std::string, NpyArray> npz;
  std::string err;
  CHECK(loadNpz(std::string(fixtureDir()) + "/goldens.npz", npz, &err));
  const NpyArray &in = npz.at("edge_values_input");
  const NpyArray &open = npz.at("edge_values_open_log");
  const NpyArray &norm = npz.at("edge_values_normalized");
  CHECK(in.shape == (std::vector<size_t>{8, 8, 3}));
  CHECK(open.shape == in.shape);
  CHECK(norm.shape == in.shape);

  // The first 12 pixels of the edge case are the special values
  // (tools/phase2/reference.py _build_cases).
  const float *gIn = in.data.data();
  const float *gOpen = open.data.data();
  const float *gNorm = norm.data.data();
  // Branch-forced open-log constants (analysis.rs log_density_open_block:
  // NaN/-inf/<=0/1e-8 fall to the 1e-6 floor, +inf maps to 1 first, no upper
  // clamp). The NegPy golden must equal the documented mapping.
  const float expectedOpen[] = {-6.0f, -6.0f, -6.0f, 0.0f, 0.0f, 0.0f, -6.0f, 0.0f, -6.0f};
  const int expectedPx[] = {0, 1, 2, 3, 3, 3, 6, 7, 8}; // px 4/5 (1.2/4.0): only "> 0" below
  for (int i = 0; i < 9; ++i) {
    const int px = expectedPx[i];
    for (int c = 0; c < 3; ++c) CHECK(gOpen[px * 3 + c] == expectedOpen[i]);
  }
  for (int px : {4, 5}) // T > 1 -> positive log, no upper clamp
    for (int c = 0; c < 3; ++c) CHECK(gOpen[px * 3 + c] > 0.0f);
  for (int px = 0; px < 12; ++px)
    for (int c = 0; c < 3; ++c) CHECK(std::isfinite(gNorm[px * 3 + c]));

  // The port reproduces every special pixel bit-exactly, per stage.
  const NormParams p = makeNormParams(baseConfig());
  const size_t n3 = in.data.size();
  std::vector<float> openLog(n3), unmixed(n3), normalized(n3);
  CHECK(normalizeStages(in.data.data(), n3, p, openLog.data(), unmixed.data(),
                        normalized.data()) == 0);
  // Crosstalk off: the unmixed stage carries the open-log values (the identity
  // path leaves the buffer untouched, like unmix_log_image, normalization.py:209-210).
  const std::vector<float> &portUnmixed = p.unmix ? unmixed : openLog;
  for (size_t i = 0; i < n3; ++i) {
    CHECK(bitEqual(openLog[i], open.data[i]));
    CHECK(bitEqual(portUnmixed[i], open.data[i]));
    CHECK(bitEqual(normalized[i], norm.data[i]));
  }
}

void testAlphaPassThrough() {
  // Alpha is untouched by every stage (NegPy images have no alpha; the port
  // copies the source channel verbatim).
  const NormParams p = makeNormParams(baseConfig());
  const float src[16] = {0.0f, 0.5f, 4.0f, 0.25f,     std::nanf(""), -0.1f, 1.0f, -3.0f,
                         1e-8f, 2.0f, 0.99f, 1e30f,    0.0f, 1.0f, 0.5f, std::nanf("")};
  float dst[16] = {};
  CHECK(normalizeRGBA(src, dst, 4, p) == 0);
  for (int i = 0; i < 4; ++i) CHECK(bitEqual(dst[i * 4 + 3], src[i * 4 + 3]));
  // And through the window seam.
  std::vector<float> big(5 * 4 * 4);
  for (size_t i = 0; i < big.size(); i += 4) {
    big[i] = 0.3f; big[i + 1] = 0.2f; big[i + 2] = 0.1f; big[i + 3] = -7.5f;
  }
  std::vector<float> out(big.size(), 0.0f);
  PixelWindow w{1, 1, 4, 4};
  CHECK(renderWindow(big.data(), 5 * 4 * 4, out.data(), 5 * 4 * 4, w, p, 1.0) == 0);
  for (int y = 1; y < 4; ++y)
    for (int x = 1; x < 4; ++x)
      CHECK(bitEqual(out[(y * 5 + x) * 4 + 3], -7.5f));
}

// ---------- VAL-PORT-006: affine in log10 T, no clamp ----------

void testAffineFit() {
  // >= 1000 samples spanning 1e-5..10 (transmittance), crosstalk off: each
  // channel is (log10 T - floor)/(ceil - floor), slope 1/(ceil - floor).
  const int kN = 1001;
  std::vector<float> rgb(static_cast<size_t>(kN) * 3);
  for (int i = 0; i < kN; ++i) {
    const double t = 1e-5 * std::pow(10.0 / 1e-5, static_cast<double>(i) / (kN - 1));
    const float v = static_cast<float>(t);
    rgb[i * 3 + 0] = v;
    rgb[i * 3 + 1] = v;
    rgb[i * 3 + 2] = v;
  }
  const NormalizationConfig c = baseConfig();
  const ResolvedBounds b = resolveBounds(c);
  const NormParams p = makeNormParams(b, std::nullopt);
  std::vector<float> openLog(rgb.size()), unmixed(rgb.size()), normalized(rgb.size());
  CHECK(normalizeStages(rgb.data(), rgb.size(), p, openLog.data(), unmixed.data(),
                        normalized.data()) == 0);
  // The kernel's denominator: f32 difference of the f32-cast bounds with the
  // |span| < 1e-6 guard (analysis.rs normalize_log_image).
  auto kernelDenom = [&](int ch) {
    const float d = p.ceils[ch] - p.floors[ch];
    if (std::fabs(static_cast<double>(d)) < 1e-6) return d >= 0.0f ? 1e-6 : -1e-6;
    return static_cast<double>(d);
  };

  double minY = std::numeric_limits<double>::infinity();
  double maxY = -std::numeric_limits<double>::infinity();
  for (int ch = 0; ch < 3; ++ch) {
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int i = 0; i < kN; ++i) {
      const double x = openLog[i * 3 + ch];
      const double y = normalized[i * 3 + ch];
      sx += x; sy += y; sxx += x * x; sxy += x * y;
      minY = std::min(minY, y);
      maxY = std::max(maxY, y);
    }
    const double denom = kernelDenom(ch);
    const double slope = (kN * sxy - sx * sy) / (kN * sxx - sx * sx);
    const double intercept = (sy - slope * sx) / kN;
    // Residual against the fitted line, max over all samples.
    double worst = 0.0;
    for (int i = 0; i < kN; ++i) {
      const double x = openLog[i * 3 + ch];
      const double y = normalized[i * 3 + ch];
      worst = std::max(worst, std::fabs(y - (slope * x + intercept)));
    }
    CHECK(worst <= 1e-6);
    CHECK(std::fabs(slope - 1.0 / denom) <= 1e-6 * (1.0 / denom));
    CHECK(std::fabs(intercept - (-static_cast<double>(b.floors[ch]) / denom)) <=
          1e-6 * std::max(1.0, std::fabs(-static_cast<double>(b.floors[ch]) / denom)));
  }
  // Outputs observed outside [0, 1]: no clamp anywhere in the render path.
  CHECK(minY < 0.0);
  CHECK(maxY > 1.0);
}

void testAffineFitWithCrosstalk() {
  // With crosstalk on, the output is affine in the UNMIXED log.
  const int kN = 501;
  std::vector<float> rgb(static_cast<size_t>(kN) * 3);
  for (int i = 0; i < kN; ++i) {
    const double t = 1e-5 * std::pow(10.0 / 1e-5, static_cast<double>(i) / (kN - 1));
    // Give the channels different densities so the unmix actually mixes.
    const float v = static_cast<float>(t);
    rgb[i * 3 + 0] = v;
    rgb[i * 3 + 1] = static_cast<float>(t * 0.8);
    rgb[i * 3 + 2] = static_cast<float>(t * 0.6);
  }
  NormalizationConfig c = baseConfig();
  c.crosstalk_strength = 0.5;
  c.has_crosstalk_matrix = true;
  const double ektar[9] = {1.0, -0.0739, -0.0004, -0.0972, 1.0, -0.0692, -0.1037, 0.0157, 1.0};
  std::memcpy(c.crosstalk_matrix, ektar, sizeof ektar);
  const NormParams p = makeNormParams(c);
  CHECK(p.unmix);
  std::vector<float> openLog(rgb.size()), unmixed(rgb.size()), normalized(rgb.size());
  CHECK(normalizeStages(rgb.data(), rgb.size(), p, openLog.data(), unmixed.data(),
                        normalized.data()) == 0);
  const NormParams p2 = makeNormParams(resolveBounds(c), std::nullopt);
  for (int ch = 0; ch < 3; ++ch) {
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int i = 0; i < kN; ++i) {
      const double x = unmixed[i * 3 + ch];
      const double y = normalized[i * 3 + ch];
      sx += x; sy += y; sxx += x * x; sxy += x * y;
    }
    const double slope = (kN * sxy - sx * sy) / (kN * sxx - sx * sx);
    const double intercept = (sy - slope * sx) / kN;
    double worst = 0.0;
    for (int i = 0; i < kN; ++i)
      worst = std::max(worst, std::fabs(normalized[i * 3 + ch] -
                                        (slope * unmixed[i * 3 + ch] + intercept)));
    CHECK(worst <= 1e-6);
    const float d = p2.ceils[ch] - p2.floors[ch];
    const double denom =
        std::fabs(static_cast<double>(d)) < 1e-6 ? (d >= 0.0f ? 1e-6 : -1e-6) : static_cast<double>(d);
    CHECK(std::fabs(slope - 1.0 / denom) <= 1e-6 * (1.0 / denom));
  }
}

} // namespace

int main() {
  testBoundsNoOverrides();
  testManualDminReplacesCeilsOnly();
  testManualDmaxReplacesFloorsOnly();
  testManualBothAndTrims();
  testTrimGate();
  testF32CastOfBounds();
  testCalibrationPredicate();
  testStrengthZeroIsIdentity();
  testResolveMatchesFormula();
  testRowSumFloor();
  testProcessGate();
  testNeutralPreservation();
  testEdgeValueTable();
  testAlphaPassThrough();
  testAffineFit();
  testAffineFitWithCrosstalk();
  std::printf("test_normalize: all checks passed\n");
  return 0;
}
