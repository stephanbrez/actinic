// Minimal .npz / .npy reader for the Phase 2 differential runner and tests
// (float32 C-order arrays only, which is all fixtures/phase2 goldens contain).
// .npz is a ZIP of <key>.npy members (np.savez_compressed: stored or deflate).
#ifndef ACTINIC_TEST_NPZ_H
#define ACTINIC_TEST_NPZ_H

#include <cstddef>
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

} // namespace actinic

#endif
