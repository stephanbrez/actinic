// Per-channel pixel transform: out = in * gain + offset (documented in
// docs/phase1/calibration-schema.md). Pure CPU, float RGBA.
//
// Exactness: at the default gain=1/offset=0 the buffer is copied bit-exactly
// (memcpy), so -0.0, NaN and +-Inf pass through unchanged. With non-default
// params each channel is computed in double and rounded once to float;
// NaN/Inf propagate per IEEE-754 and nothing is clamped.
#ifndef ACTINIC_TRANSFORM_H
#define ACTINIC_TRANSFORM_H

#include <cstring>

namespace actinic {

struct GainOffset {
  double gain[3] = {1.0, 1.0, 1.0};
  double offset[3] = {0.0, 0.0, 0.0};

  bool isIdentity() const {
    for (int c = 0; c < 3; ++c)
      if (gain[c] != 1.0 || offset[c] != 0.0) return false;
    return true;
  }
};

// Transforms n float RGBA pixels (4 floats each, 16 bytes).
void transformRGBA(const float *src, float *dst, unsigned long n, const GainOffset &g);

} // namespace actinic

#endif
