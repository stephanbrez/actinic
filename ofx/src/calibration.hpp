// Calibration JSON: documented schema, strict validation, safe file access.
//
// File access rules (see docs/phase1/calibration-schema.md):
//   - the ONLY path ever opened is the one passed in; no path from inside the
//     JSON is used for any IO;
//   - the path is stat()ed and must be a regular file BEFORE open, so FIFOs,
//     directories and devices are rejected without ever blocking on open();
//   - the read is bounded by kMaxFileBytes even if the file grows between
//     stat and read.
#ifndef ACTINIC_CALIBRATION_H
#define ACTINIC_CALIBRATION_H

#include <cstddef>
#include <stdexcept>
#include <string>

namespace actinic {

// Documented limits and bounds.
inline constexpr double kGainMin = 0.01;
inline constexpr double kGainMax = 100.0;
inline constexpr double kOffsetMin = -10.0;
inline constexpr double kOffsetMax = 10.0;
inline constexpr std::size_t kMaxFileBytes = 64 * 1024;
inline constexpr int kSupportedSchemaVersion = 1;

struct Calibration {
  double gain[3] = {1.0, 1.0, 1.0};
  double offset[3] = {0.0, 0.0, 0.0};
};

// Distinct error classes for the contract's case list.
enum class CalErrCode {
  Io,               // stat/open/read failure (missing path, permission, ...)
  NotRegularFile,   // FIFO, directory, device, socket, ...
  Oversize,         // larger than kMaxFileBytes
  EmptyFile,
  Bom,              // UTF-8 BOM not accepted
  Malformed,        // JSON syntax error
  DuplicateKey,
  TooDeep,          // nesting above parser limit
  WrongType,
  WrongLength,
  MissingField,
  UnknownField,
  UnsupportedVersion,
  NotFinite,        // defensive: numbers must be finite
  OutOfBounds,
};

struct CalibrationError : std::runtime_error {
  CalibrationError(CalErrCode c, const std::string &msg) : std::runtime_error(msg), code(c) {}
  CalErrCode code;
};

struct LoadedCalibration {
  Calibration cal;
  std::string content; // raw file bytes (for provenance hashing)
};

// Parses and validates the file at `path`, returning values plus raw content.
// Throws CalibrationError with a distinct message for every rejected case.
LoadedCalibration loadCalibrationFileDetailed(const std::string &path);

// Same, without the raw content.
Calibration loadCalibrationFile(const std::string &path);

// Validates an already-read document (exposed for tests and the same rules).
Calibration parseCalibration(const std::string &text);

} // namespace actinic

#endif
