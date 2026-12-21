#include "calibration.hpp"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <vector>

#include "crosstalk_profiles.hpp"
#include "json.hpp"

namespace actinic {
namespace {

[[noreturn]] void fail(CalErrCode code, const std::string &msg) { throw CalibrationError(code, msg); }

std::string errStr() { return std::string(strerror(errno)); }

std::string fileTypeOf(mode_t m) {
  if (S_ISFIFO(m)) return "FIFO";
  if (S_ISDIR(m)) return "directory";
  if (S_ISCHR(m)) return "character device";
  if (S_ISBLK(m)) return "block device";
  if (S_ISSOCK(m)) return "socket";
  return "non-regular file";
}

std::string numText(const Json &v) {
  return v.isNumber() ? std::to_string(v.number) : std::string("(not a number)");
}

// ---- field helpers ---------------------------------------------------------

const Json &requiredField(const Json &doc, const char *key) {
  const Json *v = doc.find(key);
  if (!v) fail(CalErrCode::MissingField, std::string("missing required field '") + key + "'");
  return *v;
}

double finiteNumber(const Json &v, const char *key) {
  if (!v.isNumber())
    fail(CalErrCode::WrongType, std::string("field '") + key + "' must be a number, got " +
                                    numText(v));
  if (!std::isfinite(v.number))
    fail(CalErrCode::NotFinite, std::string("field '") + key + "' is not a finite number");
  return v.number;
}

double rangedNumber(const Json &doc, const char *key, double lo, double hi) {
  const double x = finiteNumber(requiredField(doc, key), key);
  if (x < lo || x > hi)
    fail(CalErrCode::OutOfBounds, std::string("field '") + key + "' value " + std::to_string(x) +
                                      " is outside the documented range [" + std::to_string(lo) +
                                      ", " + std::to_string(hi) + "]");
  return x;
}

double optionalRangedNumber(const Json &doc, const char *key, double lo, double hi, double def) {
  const Json *v = doc.find(key);
  return v ? rangedNumber(doc, key, lo, hi) : def;
}

void arrayNumbers(const Json &v, const char *key, double *out, int n, double lo, double hi) {
  if (v.type != JsonType::Array)
    fail(CalErrCode::WrongType, std::string("field '") + key + "' must be an array of " +
                                    std::to_string(n) + " numbers");
  if (static_cast<int>(v.arr.size()) != n)
    fail(CalErrCode::WrongLength, std::string("field '") + key + "' must have exactly " +
                                      std::to_string(n) + " elements, got " +
                                      std::to_string(v.arr.size()));
  for (int i = 0; i < n; ++i) {
    const Json &e = v.arr[static_cast<size_t>(i)];
    if (!e.isNumber())
      fail(CalErrCode::WrongType, std::string("field '") + key + "' element " + std::to_string(i) +
                                      " is " + numText(e) + ", expected a number");
    if (!std::isfinite(e.number))
      fail(CalErrCode::NotFinite, std::string("field '") + key + "' element " + std::to_string(i) +
                                      " is not a finite number");
    if (e.number < lo || e.number > hi)
      fail(CalErrCode::OutOfBounds, std::string("field '") + key + "' element " +
                                        std::to_string(i) + " value " + std::to_string(e.number) +
                                        " is outside the documented range [" + std::to_string(lo) +
                                        ", " + std::to_string(hi) + "]");
    out[i] = e.number;
  }
}

void requiredArray(const Json &doc, const char *key, double *out, int n, double lo, double hi) {
  arrayNumbers(requiredField(doc, key), key, out, n, lo, hi);
}

bool optionalArray(const Json &doc, const char *key, double *out, int n, double lo, double hi) {
  const Json *v = doc.find(key);
  if (!v) return false;
  arrayNumbers(*v, key, out, n, lo, hi);
  return true;
}

// A numbers-only recursive check for the carried neutral axis: elements are
// numbers (finite), null, or nested arrays (NegPy's neutral_axis_tuple:
// mid, shadow, highlight-or-null, then scalars -- models.py:296-300). Only the
// top level must carry the mid/shadow/highlight entries; nested entries are the
// coordinate tuples.
void checkNeutralAxis(const Json &v, const char *key, int depth) {
  if (v.type != JsonType::Array)
    fail(CalErrCode::WrongType, std::string("field '") + key + "' must be an array");
  if (depth > 3)
    fail(CalErrCode::WrongLength, std::string("field '") + key + "' nests too deep");
  if (depth == 0 && v.arr.size() < 3)
    fail(CalErrCode::WrongLength, std::string("field '") + key + "' must carry mid, shadow and "
                                                           "highlight entries");
  for (const Json &e : v.arr) {
    if (e.type == JsonType::Null) continue;
    if (e.type == JsonType::Array) {
      checkNeutralAxis(e, key, depth + 1);
      continue;
    }
    if (!e.isNumber())
      fail(CalErrCode::WrongType, std::string("field '") + key + "' carries a non-number entry");
    if (!std::isfinite(e.number))
      fail(CalErrCode::NotFinite, std::string("field '") + key + "' carries a non-finite number");
  }
}

// ---- document validation ---------------------------------------------------

constexpr const char *kTopLevelFields[] = {
    "schema_version", "process_mode", "bounds",         "white_point_offset",
    "black_point_offset", "white_point_trim", "black_point_trim",
    "crosstalk",      "metrics",      "provenance"};

constexpr const char *kMetricsFields[] = {"pre_trim_floors", "pre_trim_ceils", "anchor",
                                          "textural_range", "shadow_point", "highlight_point",
                                          "neutral_axis"};

CarriedMetrics validateMetrics(const Json &metrics) {
  if (metrics.type != JsonType::Object)
    fail(CalErrCode::WrongType, "field 'metrics' must be an object");
  for (const auto &kv : metrics.obj) {
    bool known = false;
    for (const char *f : kMetricsFields)
      if (kv.first == f) known = true;
    if (!known)
      fail(CalErrCode::UnknownField,
           "unknown field 'metrics." + kv.first + "' (allowed: pre_trim_floors, pre_trim_ceils, "
           "anchor, textural_range, shadow_point, highlight_point, neutral_axis)");
  }
  CarriedMetrics m;
  m.has_pre_trim = optionalArray(metrics, "pre_trim_floors", m.pre_trim_floors, 3,
                                 kDensityMin, kDensityMax);
  if (m.has_pre_trim)
    optionalArray(metrics, "pre_trim_ceils", m.pre_trim_ceils, 3, kDensityMin, kDensityMax);
  else if (metrics.find("pre_trim_ceils"))
    fail(CalErrCode::MissingField,
         "field 'metrics.pre_trim_ceils' without 'metrics.pre_trim_floors'");
  m.has_anchor = optionalArray(metrics, "anchor", m.anchor, 3, kDensityMin, kDensityMax);
  m.has_textural_range =
      optionalArray(metrics, "textural_range", m.textural_range, 2, kDensityMin, kDensityMax);
  m.has_shadow_point =
      optionalArray(metrics, "shadow_point", m.shadow_point, 3, kDensityMin, kDensityMax);
  m.has_highlight_point =
      optionalArray(metrics, "highlight_point", m.highlight_point, 3, kDensityMin, kDensityMax);
  const Json *axis = metrics.find("neutral_axis");
  if (axis) checkNeutralAxis(*axis, "metrics.neutral_axis", 0);
  return m;
}

std::string validateProvenance(const Json &prov) {
  if (prov.type != JsonType::Object)
    fail(CalErrCode::WrongType, "field 'provenance' must be an object of strings");
  for (const auto &kv : prov.obj)
    if (kv.second.type != JsonType::String)
      fail(CalErrCode::WrongType,
           "field 'provenance." + kv.first + "' must be a string (provenance carries no paths "
           "that the plugin would ever open)");
  return serializeJson(prov);
}

CalibrationV2 validateDoc(const Json &doc) {
  if (doc.type != JsonType::Object)
    fail(CalErrCode::Malformed, "top-level JSON value must be an object");
  // The version check comes first: a v1 document must hit the "unsupported
  // Phase 1 spike format" error, not a generic unknown-field error.
  const Json &ver = requiredField(doc, "schema_version");
  if (!ver.isNumber())
    fail(CalErrCode::WrongType, "field 'schema_version' must be the number " +
                                    std::to_string(kSupportedSchemaVersion));
  if (ver.number == 1.0)
    fail(CalErrCode::UnsupportedVersion,
         "unsupported Phase 1 spike format (schema_version 1); Actinic Develop imports "
         "schema_version 2 only");
  if (ver.number != static_cast<double>(kSupportedSchemaVersion))
    fail(CalErrCode::UnsupportedVersion,
         "unsupported schema_version " + numText(ver) + " (supported: " +
             std::to_string(kSupportedSchemaVersion) + ")");

  for (const auto &kv : doc.obj) {
    bool known = false;
    for (const char *f : kTopLevelFields)
      if (kv.first == f) known = true;
    if (!known)
      fail(CalErrCode::UnknownField,
           "unknown field '" + kv.first + "' (allowed: schema_version, process_mode, bounds, "
           "white_point_offset, black_point_offset, white_point_trim, black_point_trim, "
           "crosstalk, metrics, provenance)");
  }

  CalibrationV2 out;
  const Json &mode = requiredField(doc, "process_mode");
  if (mode.type != JsonType::String)
    fail(CalErrCode::WrongType, "field 'process_mode' must be a string");
  // E6/Transparency is a user-accepted Phase 2 non-goal (mission decision);
  // rejected distinctly so a slide calibration never silently renders as C41.
  if (mode.str == "Transparency" || mode.str == "E6" || mode.str == "E-6")
    fail(CalErrCode::UnsupportedProcessMode,
         "process_mode '" + mode.str +
             "' (E6/Transparency) is not supported in Phase 2; use Color Negative or B&W Negative");
  if (mode.str != "Color Negative" && mode.str != "B&W Negative")
    fail(CalErrCode::WrongType,
         "field 'process_mode' must be \"Color Negative\" or \"B&W Negative\", got \"" + mode.str +
             "\"");
  out.process_mode = processModeFromConfigValue(mode.str);

  const Json &bounds = requiredField(doc, "bounds");
  if (bounds.type != JsonType::Object)
    fail(CalErrCode::WrongType, "field 'bounds' must be an object");
  for (const auto &kv : bounds.obj)
    if (kv.first != "floors" && kv.first != "ceils" && kv.first != "manual_dmax" &&
        kv.first != "manual_dmin")
      fail(CalErrCode::UnknownField,
           "unknown field 'bounds." + kv.first +
               "' (allowed: floors, ceils, manual_dmax, manual_dmin)");
  requiredArray(bounds, "floors", out.floors, 3, kDensityMin, kDensityMax);
  requiredArray(bounds, "ceils", out.ceils, 3, kDensityMin, kDensityMax);
  // All-zero floors is NegPy's "uninitialized" sentinel (models.py:335-337):
  // the plugin would pass through uncalibrated, so the schema rejects it.
  if (out.floors[0] == 0.0 && out.floors[1] == 0.0 && out.floors[2] == 0.0)
    fail(CalErrCode::AllZeroFloors,
         "bounds.floors are all zero: NegPy treats that as an uninitialized calibration "
         "(models.py:335-337); import a real calibration or set bounds by hand");
  out.has_manual_dmax =
      optionalArray(bounds, "manual_dmax", out.manual_dmax, 3, kDensityMin, kDensityMax);
  out.has_manual_dmin =
      optionalArray(bounds, "manual_dmin", out.manual_dmin, 3, kDensityMin, kDensityMax);

  out.white_point_offset =
      optionalRangedNumber(doc, "white_point_offset", kPointOffsetMin, kPointOffsetMax, 0.0);
  out.black_point_offset =
      optionalRangedNumber(doc, "black_point_offset", kPointOffsetMin, kPointOffsetMax, 0.0);
  optionalArray(doc, "white_point_trim", out.white_point_trim, 3, kPointOffsetMin, kPointOffsetMax);
  optionalArray(doc, "black_point_trim", out.black_point_trim, 3, kPointOffsetMin, kPointOffsetMax);

  if (const Json *ct = doc.find("crosstalk")) {
    if (ct->type != JsonType::Object)
      fail(CalErrCode::WrongType, "field 'crosstalk' must be an object");
    for (const auto &kv : ct->obj)
      if (kv.first != "profile" && kv.first != "strength")
        fail(CalErrCode::UnknownField,
             "unknown field 'crosstalk." + kv.first + "' (allowed: profile, strength)");
    if (const Json *name = ct->find("profile")) {
      if (name->type != JsonType::String)
        fail(CalErrCode::WrongType, "field 'crosstalk.profile' must be a string");
      // Renames first, like ProcessConfig.__post_init__ (models.py:304-305).
      std::string display = name->str;
      if (const char *renamed = renamedCrosstalkProfile(display)) display = renamed;
      if (!findCrosstalkProfile(display))
        fail(CalErrCode::UnknownCrosstalkProfile,
             "unknown crosstalk profile '" + name->str +
                 "' (see docs/phase2/calibration-schema.md for the bundled names)");
      out.crosstalk_profile = display;
    }
    if (const Json *s = ct->find("strength")) {
      out.crosstalk_strength = finiteNumber(*s, "crosstalk.strength");
      if (out.crosstalk_strength < kCrosstalkStrengthMin ||
          out.crosstalk_strength > kCrosstalkStrengthMax)
        fail(CalErrCode::OutOfBounds,
             "field 'crosstalk.strength' value " + std::to_string(out.crosstalk_strength) +
                 " is outside the documented range [0, 1]");
    }
  }

  if (const Json *metrics = doc.find("metrics")) {
    out.metrics = validateMetrics(*metrics);
    out.metrics_json = serializeJson(*metrics);
  }
  if (const Json *prov = doc.find("provenance")) out.provenance_json = validateProvenance(*prov);
  return out;
}

std::string readFileBounded(const std::string &path) {
  struct stat st {};
  if (::stat(path.c_str(), &st) != 0)
    fail(CalErrCode::Io, "cannot access calibration path '" + path + "': " + errStr());
  if (!S_ISREG(st.st_mode))
    fail(CalErrCode::NotRegularFile, "calibration path '" + path + "' is a " + fileTypeOf(st.st_mode) +
                                         ", not a regular file");
  if (static_cast<unsigned long long>(st.st_size) > kMaxFileBytes)
    fail(CalErrCode::Oversize, "calibration file '" + path + "' is " + std::to_string(st.st_size) +
                                   " bytes, over the " + std::to_string(kMaxFileBytes) + " byte limit");

  FILE *f = std::fopen(path.c_str(), "rb");
  if (!f) fail(CalErrCode::Io, "cannot open calibration path '" + path + "': " + errStr());
  std::string data;
  data.resize(kMaxFileBytes + 1);
  size_t got = std::fread(data.data(), 1, kMaxFileBytes + 1, f);
  bool ioError = std::ferror(f) != 0;
  std::fclose(f);
  if (ioError) fail(CalErrCode::Io, "error reading calibration path '" + path + "'");
  if (got > kMaxFileBytes)
    fail(CalErrCode::Oversize, "calibration file '" + path + "' grew beyond the " +
                                   std::to_string(kMaxFileBytes) + " byte limit while reading");
  data.resize(got);
  return data;
}

} // namespace

CalibrationV2 parseCalibrationV2(const std::string &text) {
  if (text.empty()) fail(CalErrCode::EmptyFile, "calibration file is empty");
  if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
      static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
    fail(CalErrCode::Bom, "calibration file starts with a UTF-8 BOM, which is not accepted");
  Json doc;
  try {
    doc = parseJson(text);
  } catch (const JsonError &e) {
    CalErrCode code = std::strstr(e.what(), "duplicate key")   ? CalErrCode::DuplicateKey
                      : std::strstr(e.what(), "number overflow") ? CalErrCode::NotFinite
                                                                 : CalErrCode::Malformed;
    fail(code, std::string("calibration rejected: ") + e.what() +
                   " (line " + std::to_string(e.line) + ")");
  }
  return validateDoc(doc);
}

LoadedCalibrationV2 loadCalibrationFileDetailedV2(const std::string &path) {
  std::string text = readFileBounded(path);
  LoadedCalibrationV2 out;
  out.cal = parseCalibrationV2(text);
  out.content = std::move(text);
  return out;
}

} // namespace actinic
