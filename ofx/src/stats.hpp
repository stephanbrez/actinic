// Analyze diagnostics over a float RGBA buffer (VAL-OFX-004).
//
// Counts are over the RGB samples of every pixel in the window (alpha ignored),
// in one deterministic row-major pass with no shared state:
//   - nonFinite: samples that are NaN or +-Inf;
//   - leZero: finite samples <= 0;
//   - gtOne: finite samples > 1;
//   - clipFraction[c]: exactly NegPy's measure_clip_fractions(image, roi=None,
//     analysis_buffer=0.05) -- the buffer crop (b = 0.05, models.py analysis_buffer
//     default; normalization.py:146-168), then stride-4 row/column sampling with
//     ">= level" (level 0.99, negpy_core analysis.rs clip_fractions:1793-1815),
//     computed on the LINEAR input values. NaN for an empty sampled window,
//     like the kernel's 0/0.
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
