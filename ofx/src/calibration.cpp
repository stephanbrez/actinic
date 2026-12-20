#include "calibration.hpp"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <vector>

#include "json.hpp"

namespace actinic {
namespace {

[[noreturn]] void fail(CalErrCode code, const std::string &msg) { throw CalibrationError(code, msg); }

std::string errStr() { return std::string(strerror(errno)); }

std::string fileTypeOf(mode_t m) {
  if (S_ISDIR(m)) return "directory";
  if (S_ISFIFO(m)) return "FIFO";
  if (S_ISCHR(m)) return "character device";
  if (S_ISBLK(m)) return "block device";
  if (S_ISSOCK(m)) return "socket";
  return "non-regular file";
}

std::string numText(const Json &v) {
  return v.isNumber() ? std::to_string(v.number) : std::string("(not a number)");
}

const Json &requiredArray(const Json &doc, const char *key) {
  const Json *v = doc.find(key);
  if (!v) fail(CalErrCode::MissingField, std::string("missing required field '") + key + "'");
  if (v->type != JsonType::Array) fail(CalErrCode::WrongType, std::string("field '") + key + "' must be an array of 3 numbers");
  if (v->arr.size() != 3)
    fail(CalErrCode::WrongLength, std::string("field '") + key + "' must have exactly 3 elements, got " +
                                       std::to_string(v->arr.size()));
  for (int i = 0; i < 3; ++i)
    if (!v->arr[static_cast<size_t>(i)].isNumber())
      fail(CalErrCode::WrongType, std::string("field '") + key + "' element " + std::to_string(i) +
                                      " is " + numText(v->arr[static_cast<size_t>(i)]) +
                                      ", expected a number");
  return *v;
}

double boundedNumber(const Json &v, const char *key, int idx, double lo, double hi) {
  double x = v.arr[static_cast<size_t>(idx)].number;
  if (!std::isfinite(x))
    fail(CalErrCode::NotFinite, std::string("field '") + key + "' element " + std::to_string(idx) +
                                    " is not a finite number");
  if (x < lo || x > hi)
    fail(CalErrCode::OutOfBounds, std::string("field '") + key + "' element " + std::to_string(idx) +
                                      " value " + std::to_string(x) + " is outside the documented bounds [" +
                                      std::to_string(lo) + ", " + std::to_string(hi) + "]");
  return x;
}

Calibration validateDoc(const Json &doc) {
  if (doc.type != JsonType::Object)
    fail(CalErrCode::Malformed, "top-level JSON value must be an object");
  for (const auto &kv : doc.obj)
    if (kv.first != "schema_version" && kv.first != "gain" && kv.first != "offset")
      fail(CalErrCode::UnknownField, "unknown field '" + kv.first + "' (allowed: schema_version, gain, offset)");

  const Json *ver = doc.find("schema_version");
  if (!ver) fail(CalErrCode::MissingField, "missing required field 'schema_version'");
  if (!ver->isNumber())
    fail(CalErrCode::WrongType, "field 'schema_version' must be the number " +
                                    std::to_string(kSupportedSchemaVersion));
  if (ver->number != static_cast<double>(kSupportedSchemaVersion))
    fail(CalErrCode::UnsupportedVersion,
         "unsupported schema_version " + numText(*ver) + " (supported: " +
             std::to_string(kSupportedSchemaVersion) + ")");

  Calibration out;
  const Json &gain = requiredArray(doc, "gain");
  const Json &off = requiredArray(doc, "offset");
  for (int i = 0; i < 3; ++i) {
    out.gain[i] = boundedNumber(gain, "gain", i, kGainMin, kGainMax);
    out.offset[i] = boundedNumber(off, "offset", i, kOffsetMin, kOffsetMax);
  }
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

Calibration parseCalibration(const std::string &text) {
  if (text.empty()) fail(CalErrCode::EmptyFile, "calibration file is empty");
  if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
      static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
    fail(CalErrCode::Bom, "calibration file starts with a UTF-8 BOM, which is not accepted");
  Json doc;
  try {
    doc = parseJson(text);
  } catch (const JsonError &e) {
    CalErrCode code = std::strstr(e.what(), "duplicate key") ? CalErrCode::DuplicateKey
                                                             : CalErrCode::Malformed;
    fail(code, std::string("calibration rejected: ") + e.what() +
                   " (line " + std::to_string(e.line) + ")");
  }
  return validateDoc(doc);
}

LoadedCalibration loadCalibrationFileDetailed(const std::string &path) {
  std::string text = readFileBounded(path);
  LoadedCalibration out;
  out.cal = parseCalibration(text);
  out.content = std::move(text);
  return out;
}

Calibration loadCalibrationFile(const std::string &path) {
  return loadCalibrationFileDetailed(path).cal;
}

} // namespace actinic
