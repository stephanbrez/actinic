// Calibration JSON schema v2 (Actinic Develop): documented strict validation,
// safe file access. Schema and ranges are documented with NegPy citations in
// docs/phase2/calibration-schema.md.
//
// File access rules (unchanged from Phase 1):
//   - the ONLY path ever opened is the one passed in; no path from inside the
//     JSON is used for any IO (provenance/metrics strings are carried verbatim);
//   - the path is stat()ed and must be a regular file BEFORE open, so FIFOs,
//     directories and devices are rejected without ever blocking on open();
//   - the read is bounded by kMaxFileBytes even if the file grows between
//     stat and read.
#ifndef ACTINIC_CALIBRATION_H
#define ACTINIC_CALIBRATION_H

#include <cstddef>
#include <stdexcept>
#include <string>

#include "normalize.hpp"

namespace actinic {

inline constexpr std::size_t kMaxFileBytes = 64 * 1024;
inline constexpr int kSupportedSchemaVersion = 2;

// Documented sanity ranges. Densities (floors/ceils/manual Dmax/Dmin) are
// log10 transmittance: NegPy imposes no numeric limit (plain dataclass fields,
// negpy/features/process/models.py), so this bound is a recorded safety net far
// outside every reachable value (analysis floor 1e-6 -> -6, real film Dmax < 7,
// and the golden span_tiny case uses +0.5).
inline constexpr double kDensityMin = -20.0;
inline constexpr double kDensityMax = 20.0;
// White/black point offsets and per-channel trims: NegPy's UI slider range
// (negpy/desktop/view/sidebar/process.py:258-263, trims share the slider,
// process.py:369-380).
inline constexpr double kPointOffsetMin = -0.25;
inline constexpr double kPointOffsetMax = 0.25;
// Crosstalk strength: NegPy's slider range
// (negpy/desktop/view/sidebar/sensor.py:119-120; negatives render as off, the
// schema rejects them as a typo guard -- recorded reason, see the schema doc).
inline constexpr double kCrosstalkStrengthMin = 0.0;
inline constexpr double kCrosstalkStrengthMax = 1.0;

// Metering metrics carried from the NegPy analysis (mission decision 3: carried
// only, never computed or used by the Phase 2 render).
struct CarriedMetrics {
  bool has_pre_trim = false;
  double pre_trim_floors[3] = {0.0, 0.0, 0.0};
  double pre_trim_ceils[3] = {0.0, 0.0, 0.0};
  bool has_anchor = false;
  double anchor[3] = {0.0, 0.0, 0.0};
  bool has_textural_range = false;
  double textural_range[2] = {0.0, 0.0};
  bool has_shadow_point = false;
  double shadow_point[3] = {0.0, 0.0, 0.0};
  bool has_highlight_point = false;
  double highlight_point[3] = {0.0, 0.0, 0.0};
};

// One parsed schema-v2 document. Floors are the dense end (Dmax side, more
// negative log10 T), ceils the thin end (Dmin side, closer to 0); manual_dmax
// replaces the floors, manual_dmin the ceils (normalization.py:1073).
struct CalibrationV2 {
  ProcessMode process_mode = ProcessMode::C41;
  double floors[3] = {0.0, 0.0, 0.0};
  double ceils[3] = {0.0, 0.0, 0.0};
  bool has_manual_dmax = false;
  double manual_dmax[3] = {0.0, 0.0, 0.0};
  bool has_manual_dmin = false;
  double manual_dmin[3] = {0.0, 0.0, 0.0};
  double white_point_offset = 0.0;
  double black_point_offset = 0.0;
  double white_point_trim[3] = {0.0, 0.0, 0.0};
  double black_point_trim[3] = {0.0, 0.0, 0.0};
  // Upstream display name with CROSSTALK_PROFILE_RENAMES already applied
  // (models.py:304-305); "Generic C41" is NegPy's default.
  std::string crosstalk_profile = "Generic C41";
  double crosstalk_strength = 0.0;
  CarriedMetrics metrics;      // carried only; the render never reads these
  std::string metrics_json;    // serialized metrics object, "" when absent
  std::string provenance_json; // serialized provenance object, "" when absent
};

// Distinct error classes for the contract's case list (v2 + the file layer).
enum class CalErrCode {
  Io,                     // stat/open/read failure (missing path, permission, ...)
  NotRegularFile,         // FIFO, directory, device, socket, ...
  Oversize,
  EmptyFile,
  Bom,
  Malformed,              // JSON syntax errors
  DuplicateKey,
  WrongType,
  WrongLength,
  MissingField,
  UnknownField,
  UnsupportedVersion,     // schema_version 1 = "unsupported Phase 1 spike format"
  NotFinite,              // non-finite numbers (JSON overflow, defensive checks)
  OutOfBounds,            // outside the documented ranges
  UnsupportedProcessMode, // E6/"Transparency": Phase 2 non-goal
  AllZeroFloors,          // NegPy's "uninitialized" sentinel
  UnknownCrosstalkProfile,
};

struct CalibrationError : std::runtime_error {
  CalibrationError(CalErrCode c, const std::string &msg) : std::runtime_error(msg), code(c) {}
  CalErrCode code;
};

struct LoadedCalibrationV2 {
  CalibrationV2 cal;
  std::string content; // raw file bytes (for provenance hashing)
};

// Parses and validates the file at `path`, returning values plus raw content.
// Throws CalibrationError with a distinct code + message for every rejected case.
LoadedCalibrationV2 loadCalibrationFileDetailedV2(const std::string &path);

// Validates an already-read document (exposed for tests and the same rules).
CalibrationV2 parseCalibrationV2(const std::string &text);

} // namespace actinic

#endif
