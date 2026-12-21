// Minimal SHA-256 (FIPS 180-4) for calibration provenance hashes.
#ifndef ACTINIC_SHA256_H
#define ACTINIC_SHA256_H

#include <cstdint>
#include <string>

namespace actinic {

// Returns the lowercase hex digest of `data`.
std::string sha256Hex(const std::string &data);

} // namespace actinic

#endif
