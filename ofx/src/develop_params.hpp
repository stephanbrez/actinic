// Frozen OFX param ids, ranges and the param spec table for Actinic Develop
// (VAL-OFX-002).
//
// Single source of truth: the plugin descriptor (actinic_plugin.cpp) and the
// generated param table (ofx/tools/param_doc.cpp ->
// docs/phase2/calibration-schema.md) both iterate paramSpecs().
//
// The user's .drp template binds these ids: any change to an id, a default, a
// range or a choice option/order requires a param-schema version bump
// (kParamSchemaVersionValue, logged per render; see VAL-HOST-005 and
// docs/phase2/calibration-schema.md).
#ifndef ACTINIC_DEVELOP_PARAMS_H
#define ACTINIC_DEVELOP_PARAMS_H

#include "develop.hpp"

#include <string>
#include <vector>

namespace actinic {

// --- buttons / path ---------------------------------------------------------
inline constexpr const char *kParamCalibPath = "calibrationPath";
inline constexpr const char *kParamImportBtn = "importCalibration";
inline constexpr const char *kParamAnalyzeBtn = "analyzeSource";

// --- frozen param ids (the spec table below and the plugin both use these) --
inline constexpr const char *kParamCalibrationMode = "calibrationMode";
inline constexpr const char *kParamProcessMode = "processMode";
inline constexpr const char *kParamFloors[3] = {"floorsR", "floorsG", "floorsB"};
inline constexpr const char *kParamCeils[3] = {"ceilsR", "ceilsG", "ceilsB"};
inline constexpr const char *kParamManualDmaxEnable = "manualDmaxEnable";
inline constexpr const char *kParamManualDmax[3] = {"manualDmaxR", "manualDmaxG", "manualDmaxB"};
inline constexpr const char *kParamManualDminEnable = "manualDminEnable";
inline constexpr const char *kParamManualDmin[3] = {"manualDminR", "manualDminG", "manualDminB"};
inline constexpr const char *kParamWhitePointOffset = "whitePointOffset";
inline constexpr const char *kParamBlackPointOffset = "blackPointOffset";
inline constexpr const char *kParamWpTrim[3] = {"wpTrimR", "wpTrimG", "wpTrimB"};
inline constexpr const char *kParamBpTrim[3] = {"bpTrimR", "bpTrimG", "bpTrimB"};
inline constexpr const char *kParamCrosstalkProfile = "crosstalkProfile";
inline constexpr const char *kParamCrosstalkStrength = "crosstalkStrength";
inline constexpr const char *kParamProvSourcePath = "provSourcePath";
inline constexpr const char *kParamProvSchemaVersion = "provSchemaVersion";
inline constexpr const char *kParamProvImportTime = "provImportTime";
inline constexpr const char *kParamProvContentSha256 = "provContentSha256";
inline constexpr const char *kParamProvMeta = "provMeta";
inline constexpr const char *kParamCarriedMetrics = "carriedMetrics";
inline constexpr const char *kParamAnalysisMeta = "analysisMeta";
inline constexpr const char *kParamAnalysisStatus = "analysisStatus";
inline constexpr const char *kParamStatus = "status";
inline constexpr const char *kParamDiagNonFinite = "diagNonFinite";
inline constexpr const char *kParamDiagLeZero = "diagLeZero";
inline constexpr const char *kParamDiagGtOne = "diagGtOne";
inline constexpr const char *kParamDiagClip[3] = {"diagClipR", "diagClipG", "diagClipB"};

// --- read-only info not in the spec table -----------------------------------
inline constexpr const char *kParamBuildId = "buildId";
inline constexpr const char *kParamParamSchemaVersion = "paramSchemaVersion";

// Bumped whenever a param id, default, range or choice option changes.
inline constexpr const char *kParamSchemaVersionValue = "1";

// Choice option values. calibrationMode/processMode are fixed two-option
// lists; the crosstalk profile list is "None" + the bundled profiles in table
// order (crosstalkProfileChoices) and must never be reordered.
inline constexpr const char *kCalibrationModeUncalibrated = "Uncalibrated";
inline constexpr const char *kCalibrationModeFixed = "Fixed";
inline constexpr const char *kProcessModeC41 = "Color Negative";
inline constexpr const char *kProcessModeBW = "B&W Negative";
inline constexpr const char *kCrosstalkNone = "None";

// Ranges (kDensity*, kPointOffset*, kCrosstalkStrength*) live in
// calibration.hpp next to the schema validation that enforces them.

enum class ParamKind { Choice, Double, Bool, StringRO, IntRO, DoubleRO };

struct ParamSpec {
  std::string id;
  std::string label;
  ParamKind kind;
  std::vector<std::string> options; // Choice
  int defIndex = 0;                 // Choice
  double defValue = 0.0;            // Double
  double rangeMin = 0.0;            // Double (min == max == 0: no range)
  double rangeMax = 0.0;
  double dispMin = 0.0; // Double display range (defaults to range)
  double dispMax = 0.0;
  std::string defString; // StringRO
};

namespace detail {

inline ParamSpec density(const char *id, const char *label) {
  ParamSpec s;
  s.id = id;
  s.label = label;
  s.kind = ParamKind::Double;
  s.rangeMin = kDensityMin;
  s.rangeMax = kDensityMax;
  s.dispMin = -6.0;
  s.dispMax = 1.0;
  return s;
}

inline ParamSpec point(const char *id, const char *label) {
  ParamSpec s;
  s.id = id;
  s.label = label;
  s.kind = ParamKind::Double;
  // Range kept wide on purpose: schema-v2 imports may carry values outside
  // NegPy's UI slider range, and a host may clamp setValue to the range.
  s.rangeMin = kDensityMin;
  s.rangeMax = kDensityMax;
  s.dispMin = kPointOffsetMin;
  s.dispMax = kPointOffsetMax;
  return s;
}

inline ParamSpec ro(const char *id, const char *label, ParamKind kind) {
  ParamSpec s;
  s.id = id;
  s.label = label;
  s.kind = kind;
  return s;
}

inline ParamSpec choice(const char *id, const char *label, std::vector<std::string> options,
                        int defIndex) {
  ParamSpec s;
  s.id = id;
  s.label = label;
  s.kind = ParamKind::Choice;
  s.options = std::move(options);
  s.defIndex = defIndex;
  return s;
}

} // namespace detail

// The calibration controls (editable; also written by Import), the carried
// read-only params, and the Analyze diagnostics. buildId/paramSchemaVersion and
// the path/buttons are declared explicitly in the descriptor.
inline const std::vector<ParamSpec> &paramSpecs() {
  using namespace detail;
  static const std::vector<ParamSpec> specs = {
      choice(kParamCalibrationMode, "Calibration mode",
             {kCalibrationModeUncalibrated, kCalibrationModeFixed}, 0),
      choice(kParamProcessMode, "Process mode", {kProcessModeC41, kProcessModeBW}, 0),
      density(kParamFloors[0], "Floor R (dense, Dmax side)"),
      density(kParamFloors[1], "Floor G (dense, Dmax side)"),
      density(kParamFloors[2], "Floor B (dense, Dmax side)"),
      density(kParamCeils[0], "Ceil R (thin, Dmin side)"),
      density(kParamCeils[1], "Ceil G (thin, Dmin side)"),
      density(kParamCeils[2], "Ceil B (thin, Dmin side)"),
      ro(kParamManualDmaxEnable, "Manual Dmax", ParamKind::Bool),
      density(kParamManualDmax[0], "Manual Dmax R"),
      density(kParamManualDmax[1], "Manual Dmax G"),
      density(kParamManualDmax[2], "Manual Dmax B"),
      ro(kParamManualDminEnable, "Manual Dmin", ParamKind::Bool),
      density(kParamManualDmin[0], "Manual Dmin R"),
      density(kParamManualDmin[1], "Manual Dmin G"),
      density(kParamManualDmin[2], "Manual Dmin B"),
      point(kParamWhitePointOffset, "White point offset"),
      point(kParamBlackPointOffset, "Black point offset"),
      point(kParamWpTrim[0], "WP trim R"),
      point(kParamWpTrim[1], "WP trim G"),
      point(kParamWpTrim[2], "WP trim B"),
      point(kParamBpTrim[0], "BP trim R"),
      point(kParamBpTrim[1], "BP trim G"),
      point(kParamBpTrim[2], "BP trim B"),
      // Options = the frozen choice list (None + bundled profiles), default
      // "Generic C41" (NegPy's default profile).
      choice(kParamCrosstalkProfile, "Crosstalk profile", crosstalkProfileChoices(),
             crosstalkProfileIndex("Generic C41")),
      {"crosstalkStrength", "Crosstalk strength", ParamKind::Double, {}, 0, 0.0,
       kCrosstalkStrengthMin, kCrosstalkStrengthMax, kCrosstalkStrengthMin, kCrosstalkStrengthMax,
       ""},
      ro(kParamProvSourcePath, "Source path", ParamKind::StringRO),
      ro(kParamProvSchemaVersion, "Schema version", ParamKind::StringRO),
      ro(kParamProvImportTime, "Import time", ParamKind::StringRO),
      ro(kParamProvContentSha256, "Content sha256", ParamKind::StringRO),
      ro(kParamProvMeta, "Provenance", ParamKind::StringRO),
      ro(kParamCarriedMetrics, "Carried metrics", ParamKind::StringRO),
      ro(kParamAnalysisMeta, "Analysis metadata", ParamKind::StringRO),
      ro(kParamAnalysisStatus, "Analysis status", ParamKind::StringRO),
      // The status default is the uncalibrated state's own text.
      {kParamStatus, "Status", ParamKind::StringRO, {}, 0, 0.0, 0.0, 0.0, 0.0, 0.0,
       developStatus(DevelopParams{})},
      ro(kParamDiagNonFinite, "Non-finite samples", ParamKind::IntRO),
      ro(kParamDiagLeZero, "Samples <= 0", ParamKind::IntRO),
      ro(kParamDiagGtOne, "Samples > 1", ParamKind::IntRO),
      ro(kParamDiagClip[0], "Clip fraction R", ParamKind::DoubleRO),
      ro(kParamDiagClip[1], "Clip fraction G", ParamKind::DoubleRO),
      ro(kParamDiagClip[2], "Clip fraction B", ParamKind::DoubleRO),
  };
  return specs;
}

} // namespace actinic

#endif
