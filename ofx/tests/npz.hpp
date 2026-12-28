// Minimal .npz / .npy reader for the Phase 2 differential runner and tests
// (float32 C-order arrays only, which is all fixtures/phase2 goldens contain).
// .npz is a ZIP of <key>.npy members (np.savez_compressed: stored or deflate).
// Both classic and zip64 (offsets/sizes > 4 GiB, as produced for the local
// real-scan goldens) archives are supported.
#ifndef ACTINIC_TEST_NPZ_H
#define ACTINIC_TEST_NPZ_H

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace actinic {

struct NpyArray {
  std::vector<size_t> shape;
  std::vector<float> data; // C order, little-endian f32
};

// Loads every float32 member of the archive. Returns false with *err set on any
// structural problem (bad signature, unsupported dtype/compression, truncated
// member). No zlib dependency when the archive is stored-only.
bool loadNpz(const std::string &path, std::map<std::string, NpyArray> &out,
             std::string *err);

// Streaming reader: parses the central directory once, then materializes
// members one at a time on read(). The real-scan goldens exceed RAM when
// loaded wholesale, so the differential runner reads per case.
class NpzReader {
public:
  // Opens the file and parses its central directory (no member data read).
  bool open(const std::string &path, std::string *err);
  // Reads one member (key without the ".npy" suffix) into out.
  bool read(const std::string &key, NpyArray &out, std::string *err);
  bool has(const std::string &key) const;

private:
  struct Entry {
    uint16_t method = 0;
    uint64_t csize = 0;
    uint64_t usize = 0;
    uint64_t dataOff = 0;
  };
  std::ifstream file_;
  std::map<std::string, Entry> entries_;
};

} // namespace actinic

#endif
