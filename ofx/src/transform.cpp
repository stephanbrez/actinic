#include "transform.hpp"

namespace actinic {

void transformRGBA(const float *src, float *dst, unsigned long n, const GainOffset &g) {
  if (g.isIdentity()) {
    if (src != dst) std::memcpy(dst, src, n * 4 * sizeof(float));
    return;
  }
  for (unsigned long i = 0; i < n; ++i) {
    dst[0] = static_cast<float>(static_cast<double>(src[0]) * g.gain[0] + g.offset[0]);
    dst[1] = static_cast<float>(static_cast<double>(src[1]) * g.gain[1] + g.offset[1]);
    dst[2] = static_cast<float>(static_cast<double>(src[2]) * g.gain[2] + g.offset[2]);
    dst[3] = src[3]; // alpha preserved bit-exactly
    src += 4;
    dst += 4;
  }
}

} // namespace actinic
