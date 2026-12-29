#ifndef ACTINIC_STATS_H
#define ACTINIC_STATS_H

namespace actinic {

struct RenderDiagnostics {
  long long nonFinite = 0;
  long long leZero = 0;
  long long gtOne = 0;
  double clipFraction[3] = {0.0, 0.0, 0.0};
};

// base: pointer to pixel (0,0); rowBytes: bytes per row (may be larger than
// width*16); window: inclusive-exclusive [x0,x1) x [y0,y1) in pixel coords.
RenderDiagnostics imageDiagnostics(const float *base, int rowBytes, int x0, int y0, int x1, int y1);

} // namespace actinic

#endif
