#include "develop.hpp"

#include "crosstalk_profiles.hpp"
#include "crosstalk_table.gen.h"
#include "develop_params.hpp"
#include "log.hpp"
#include "negpy_ffi.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace actinic {

NormalizationConfig configFromParams(const DevelopParams &p) {
  NormalizationConfig c;
  c.process_mode = p.process_mode;
  for (int i = 0; i < 3; ++i) {
    c.local_floors[i] = p.floors[i];
    c.local_ceils[i] = p.ceils[i];
    c.white_point_trim[i] = p.white_point_trim[i];
    c.black_point_trim[i] = p.black_point_trim[i];
    c.manual_dmax[i] = p.manual_dmax[i];
    c.manual_dmin[i] = p.manual_dmin[i];
  }
  c.has_manual_dmax = p.manual_dmax_enable;
  c.has_manual_dmin = p.manual_dmin_enable;
  c.white_point_offset = p.white_point_offset;
  c.black_point_offset = p.black_point_offset;
  c.crosstalk_strength = p.crosstalk_strength;
  if (!p.crosstalk_profile.empty() && p.crosstalk_profile != kCrosstalkNone) {
    // Import validated the name; unknown names degrade to unmix off.
    if (const auto profile = findCrosstalkProfile(p.crosstalk_profile)) {
      c.has_crosstalk_matrix = true;
      for (int i = 0; i < 9; ++i) c.crosstalk_matrix[i] = profile->matrix[i];
      // The profile's baked process drives the B&W gate exactly like NegPy's
      // crosstalk_process field (normalization.py:175-179).
      c.crosstalk_process = profile->process;
    }
  }
  return c;
}

std::string developStatus(const DevelopParams &p) {
  if (!p.fixed)
    return "Uncalibrated: calibration mode is Uncalibrated; render passes the source through";
  const NormalizationConfig cfg = configFromParams(p);
  if (!calibrationIsCalibrated(cfg)) {
    // Distinguish the two pass-through triggers for the status line.
    for (int i = 0; i < 3; ++i)
      if (!std::isfinite(p.floors[i]) || !std::isfinite(p.ceils[i]) ||
          (p.manual_dmax_enable && !std::isfinite(p.manual_dmax[i])) ||
          (p.manual_dmin_enable && !std::isfinite(p.manual_dmin[i])))
        return "Uncalibrated: non-finite bounds; render passes the source through";
    return "Uncalibrated: all-zero floors (NegPy's uninitialized sentinel); render passes the "
           "source through";
  }
  return std::string("Calibrated: Fixed, ") + processModeDisplay(cfg.process_mode);
}

std::string developSpanWarning(const DevelopParams &p) {
  if (!p.fixed) return "";
  // The span the kernel actually divides by: the f32 NormParams bounds.
  const NormParams np = makeNormParams(configFromParams(p));
  std::string chans;
  for (int c = 0; c < 3; ++c) {
    const float d = np.ceils[c] - np.floors[c];
    if (std::fabs(static_cast<double>(d)) < 1e-6) {
      if (!chans.empty()) chans += ", ";
      chans += "RGB"[c];
    }
  }
  if (chans.empty()) return "";
  return " WARNING: degenerate bounds span (< 1e-6) in channel(s) " + chans;
}

namespace {

// Bit-exact window copy: the uncalibrated output equals the input exactly
// (including -0.0, NaN and +-Inf; alpha included).
void copyWindow(const float *srcBase, int srcRowBytes, float *dstBase, int dstRowBytes,
                const PixelWindow &window) {
  const size_t bytes = static_cast<size_t>(window.width()) * 4 * sizeof(float);
  for (int y = window.y0; y < window.y1; ++y) {
    const float *src = reinterpret_cast<const float *>(reinterpret_cast<const char *>(srcBase) +
                                                       static_cast<long long>(y) * srcRowBytes) +
                       static_cast<long long>(window.x0) * 4;
    float *dst = reinterpret_cast<float *>(reinterpret_cast<char *>(dstBase) +
                                           static_cast<long long>(y) * dstRowBytes) +
                 static_cast<long long>(window.x0) * 4;
    std::memcpy(dst, src, bytes);
  }
}

} // namespace

int renderDevelopWindow(const float *srcBase, int srcRowBytes, float *dstBase, int dstRowBytes,
                        const PixelWindow &window, const DevelopParams &p, double renderScale) {
  if (!srcBase || !dstBase) return NEGPY_ERR_NULL_PTR;
  if (window.width() <= 0 || window.height() <= 0) return 0;
  if (!p.fixed) {
    copyWindow(srcBase, srcRowBytes, dstBase, dstRowBytes, window);
    return 0;
  }
  const NormalizationConfig cfg = configFromParams(p);
  if (!calibrationIsCalibrated(cfg)) {
    copyWindow(srcBase, srcRowBytes, dstBase, dstRowBytes, window);
    return 0;
  }
  // The port is strictly per-pixel from the param snapshot; renderScale cannot
  // change results (VAL-PORT-007).
  return renderWindow(srcBase, srcRowBytes, dstBase, dstRowBytes, window, makeNormParams(cfg),
                      renderScale);
}

std::string developRenderLogPayload(const DevelopParams &p, const std::string &paramSchema,
                                    const std::string &provSha256, const PixelWindow &window,
                                    const PixelWindow &clippedWindow, double scaleX,
                                    double scaleY) {
  const NormalizationConfig cfg = configFromParams(p);
  const bool calibrated = p.fixed && calibrationIsCalibrated(cfg);
  char buf[256];
  std::snprintf(buf, sizeof(buf), "\"scale\":[%.6f,%.6f]", scaleX, scaleY);
  std::string out = "\"paramSchema\":\"" + actinic::log::jsonEscape(paramSchema) + "\"";
  out += ",\"provSha256\":\"" +
         (provSha256.empty() ? std::string("none") : actinic::log::jsonEscape(provSha256)) + "\"";
  out += ",\"window\":[" + std::to_string(window.x0) + "," + std::to_string(window.y0) + "," +
         std::to_string(window.x1) + "," + std::to_string(window.y1) + "]";
  out += ",\"clippedWindow\":[" + std::to_string(clippedWindow.x0) + "," +
         std::to_string(clippedWindow.y0) + "," + std::to_string(clippedWindow.x1) + "," +
         std::to_string(clippedWindow.y1) + "]";
  out += "," + std::string(buf);
  out += std::string(",\"calibrated\":") + (calibrated ? "true" : "false");
  return out;
}

std::vector<std::string> crosstalkProfileChoices() {
  std::vector<std::string> out;
  out.reserve(bundledCrosstalkProfileCount() + 2);
  out.push_back(kCrosstalkNone);
  out.push_back(kCrosstalkDefaultName);
  for (size_t i = 0; i < bundledCrosstalkProfileCount(); ++i)
    out.push_back(kCrosstalkProfiles[i].name);
  return out;
}

int crosstalkProfileIndex(const std::string &name) {
  const std::vector<std::string> choices = crosstalkProfileChoices();
  for (size_t i = 0; i < choices.size(); ++i)
    if (choices[i] == name) return static_cast<int>(i);
  return -1;
}

DevelopParamValues mapCalibrationToParams(const CalibrationV2 &cal, const std::string &sourcePath,
                                          const std::string &importTimeIso,
                                          const std::string &contentSha256) {
  DevelopParamValues out;
  out.dev.fixed = true; // an imported calibration is always Fixed (VAL-CAL-002)
  out.dev.process_mode = cal.process_mode;
  for (int i = 0; i < 3; ++i) {
    out.dev.floors[i] = cal.floors[i];
    out.dev.ceils[i] = cal.ceils[i];
    out.dev.manual_dmax[i] = cal.manual_dmax[i];
    out.dev.manual_dmin[i] = cal.manual_dmin[i];
    out.dev.white_point_trim[i] = cal.white_point_trim[i];
    out.dev.black_point_trim[i] = cal.black_point_trim[i];
  }
  out.dev.manual_dmax_enable = cal.has_manual_dmax;
  out.dev.manual_dmin_enable = cal.has_manual_dmin;
  out.dev.white_point_offset = cal.white_point_offset;
  out.dev.black_point_offset = cal.black_point_offset;
  out.dev.crosstalk_profile = cal.crosstalk_profile;
  out.dev.crosstalk_strength = cal.crosstalk_strength;
  out.prov_source_path = sourcePath;
  out.prov_schema_version = std::to_string(kSupportedSchemaVersion);
  out.prov_import_time = importTimeIso;
  out.prov_content_sha256 = contentSha256;
  out.prov_meta = cal.provenance_json;
  out.carried_metrics = cal.metrics_json;
  return out;
}

} // namespace actinic
