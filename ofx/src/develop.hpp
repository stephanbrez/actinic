#ifndef ACTINIC_DEVELOP_H
#define ACTINIC_DEVELOP_H

#include <string>
#include <vector>

#include "calibration.hpp"
#include "normalize.hpp"
#include "render_core.hpp"

namespace actinic {

struct DevelopParams {
  bool fixed = false;
  ProcessMode process_mode = ProcessMode::C41;
  double floors[3] = {0.0, 0.0, 0.0};
  double ceils[3] = {0.0, 0.0, 0.0};
  bool manual_dmax_enable = false;
  double manual_dmax[3] = {0.0, 0.0, 0.0};
  bool manual_dmin_enable = false;
  double manual_dmin[3] = {0.0, 0.0, 0.0};
  double white_point_offset = 0.0;
  double black_point_offset = 0.0;
  double white_point_trim[3] = {0.0, 0.0, 0.0};
  double black_point_trim[3] = {0.0, 0.0, 0.0};
  // Crosstalk profile choice: "" (or kCrosstalkNone) = None = unmix off
  // regardless of strength; otherwise a bundled display name.
  std::string crosstalk_profile;
  double crosstalk_strength = 0.0;
};

NormalizationConfig configFromParams(const DevelopParams &p);

std::string developStatus(const DevelopParams &p);

// " WARNING: ..." text for degenerate final bounds spans (|ceil - floor| < 1e-6
// in f32, the normalize_log_image guard denominator, analysis.rs:256-266), or "".
std::string developSpanWarning(const DevelopParams &p);

int renderDevelopWindow(const float *srcBase, int srcRowBytes, float *dstBase, int dstRowBytes,
                        const PixelWindow &window, const DevelopParams &p, double renderScale);

std::string developRenderLogPayload(const DevelopParams &p, const std::string &paramSchema,
                                    const std::string &provSha256, const PixelWindow &window,
                                    const PixelWindow &clippedWindow, double scaleX,
                                    double scaleY);

std::vector<std::string> crosstalkProfileChoices();
int crosstalkProfileIndex(const std::string &name);

struct DevelopParamValues {
  DevelopParams dev;
  std::string prov_source_path;
  std::string prov_schema_version;
  std::string prov_import_time;
  std::string prov_content_sha256;
  std::string prov_meta;
  std::string carried_metrics;
};

DevelopParamValues mapCalibrationToParams(const CalibrationV2 &cal, const std::string &sourcePath,
                                          const std::string &importTimeIso,
                                          const std::string &contentSha256);

}

#endif
