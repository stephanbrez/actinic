// Per-channel image statistics over a float RGBA buffer.
//
// Rule (documented in docs/phase1/calibration-schema.md): a pixel whose R, G
// or B component is NaN or +-Inf is excluded from ALL channel statistics and
// counted in nonFinite; alpha is ignored. Empty bounds give pixelCount 0 and
// min=max=mean=0. Accumulation is in double over a fixed row-major order, so
// results are deterministic and the function has no shared state.
#ifndef ACTINIC_STATS_H
#define ACTINIC_STATS_H

#include <cstdint>

namespace actinic {

struct ChannelStats {
  double min = 0.0;
  double max = 0.0;
  double mean = 0.0;
};

struct ImageStats {
  ChannelStats ch[3]; // R, G, B
  long long pixelCount = 0;
  long long nonFiniteCount = 0;
};

// base: pointer to pixel (0,0); rowBytes: bytes per row (may be larger than
// width*16); window: inclusive-exclusive [x0,x1) x [y0,y1) in pixel coords.
ImageStats imageStats(const float *base, int rowBytes, int x0, int y0, int x1, int y1);

} // namespace actinic

#endif
