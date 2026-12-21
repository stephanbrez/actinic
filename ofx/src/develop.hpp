// The plugin's render path as pure library code (VAL-OFX-002/003): the param
// snapshot <-> port config mapping, the uncalibrated pass-through predicate and
// the render entry the OFX render action (and the cross-check runner and the
// tests) call. OFX-free; part of actinic_core.
//
// NegPy mapping is documented per field in docs/phase2/calibration-schema.md;
// the port math itself lives in normalize.{hpp,cpp}.
#ifndef ACTINIC_DEVELOP_H
#define ACTINIC_DEVELOP_H

#include <string>
#include <vector>

#include "calibration.hpp"
#include "normalize.hpp"
#include "render_core.hpp"

namespace actinic {

// The calibration params, as read from the plugin's param snapshot (raw param
// values; the OFX ids are in develop_params.hpp).
struct DevelopParams {
  bool fixed = false; // calibrationMode: Uncalibrated(false) / Fixed(true)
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

// params -> the port config. Unknown profile names degrade to unmix off (the
// choice param can only carry listed options; Import validates the name).
NormalizationConfig configFromParams(const DevelopParams &p);

// Status text for the current param state (written by changedParam/Import;
// render never writes params, VAL-OFX-003).
std::string developStatus(const DevelopParams &p);

// " WARNING: ..." text for degenerate final bounds spans (|ceil - floor| < 1e-6
// in f32, the normalize_log_image guard denominator, analysis.rs:256-266), or "".
std::string developSpanWarning(const DevelopParams &p);

// The render entry the OFX render action calls: uncalibrated -> exact
// pass-through (bit-exact copy of the window, alpha included); calibrated ->
// the port over the window. Returns 0, or an FFI error code (failed render:
// the caller logs and fails, never garbage pixels). Scratch is O(window.width).
int renderDevelopWindow(const float *srcBase, int srcRowBytes, float *dstBase, int dstRowBytes,
                        const PixelWindow &window, const DevelopParams &p, double renderScale);

// The per-render log payload (one line per render; the logger adds build id,
// ts/pid/tid). Fields: paramSchema, provSha256 ("none" when uncalibrated/no
// import), window, clippedWindow, scale, calibrated.
std::string developRenderLogPayload(const DevelopParams &p, const std::string &paramSchema,
                                    const std::string &provSha256, const PixelWindow &window,
                                    const PixelWindow &clippedWindow, double scaleX,
                                    double scaleY);

// The crosstalk profile choice options in frozen order: None, Generic C41,
// then every bundled profile in table order.
std::vector<std::string> crosstalkProfileChoices();
// Index of `name` in that list, or -1.
int crosstalkProfileIndex(const std::string &name);

// Everything Import writes, as a pure mapping from the parsed calibration
// (VAL-CAL-002). Provenance path/time/sha are inputs (computed by the caller);
// the mapping itself never touches the filesystem.
struct DevelopParamValues {
  DevelopParams dev;
  std::string prov_source_path;
  std::string prov_schema_version; // "2"
  std::string prov_import_time;    // ISO-8601, caller-supplied
  std::string prov_content_sha256; // hex sha256 of the imported file content
  std::string prov_meta;           // carried provenance strings (JSON), "" when absent
  std::string carried_metrics;     // carried metrics (JSON), "" when absent
};

DevelopParamValues mapCalibrationToParams(const CalibrationV2 &cal, const std::string &sourcePath,
                                          const std::string &importTimeIso,
                                          const std::string &contentSha256);

} // namespace actinic

#endif
