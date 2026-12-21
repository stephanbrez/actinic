#include "stats.hpp"

#include <cmath>

namespace actinic {

RenderDiagnostics imageDiagnostics(const float *base, int rowBytes, int x0, int y0, int x1, int y1) {
  RenderDiagnostics s;
  for (int c = 0; c < 3; ++c) s.clipFraction[c] = std::nan("");
  if (!base || x1 <= x0 || y1 <= y0) return s;

  // Sample counts over every RGB sample of the window (alpha ignored).
  for (int y = y0; y < y1; ++y) {
    const float *row = reinterpret_cast<const float *>(reinterpret_cast<const char *>(base) +
                                                       static_cast<long long>(y) * rowBytes);
    for (int x = x0; x < x1; ++x) {
      const float *px = row + static_cast<long long>(x) * 4;
      for (int c = 0; c < 3; ++c) {
        const float v = px[c];
        if (!std::isfinite(v)) ++s.nonFinite;
        else if (v <= 0.0f) ++s.leZero;
        else if (v > 1.0f) ++s.gtOne;
      }
    }
  }

  // Clip fractions: NegPy measure_clip_fractions(image, roi=None, 0.05)
  // (normalization.py:146-168) -> negpy_core.clip_fractions (analysis.rs:1793-1815):
  // symmetric buffer crop with int() truncation, then stride-4 rows/columns and
  // ">= level" (0.99) on the linear values; NaN for an empty sampled window.
  const int w = x1 - x0;
  const int h = y1 - y0;
  constexpr double kAnalysisBuffer = 0.05; // ProcessConfig.analysis_buffer default (models.py)
  const int cutH = static_cast<int>(static_cast<double>(h) * kAnalysisBuffer);
  const int cutW = static_cast<int>(static_cast<double>(w) * kAnalysisBuffer);
  const int cy0 = y0 + cutH, cy1 = y1 - cutH;
  const int cx0 = x0 + cutW, cx1 = x1 - cutW;
  constexpr float kClipLevel = 0.99f;
  // rows/cols are the STEP-4 sequence lengths (NegPy: (y1..y2).step_by(4).len()
  // and (x1..x2).step_by(4).len()); n = rows * cols.
  long long colsPerRow = 0;
  for (int x = cx0; x < cx1; x += 4) ++colsPerRow;
  long long rows = 0;
  long long clipCount[3] = {0, 0, 0};
  for (int y = cy0; y < cy1; y += 4) {
    ++rows;
    const float *row = reinterpret_cast<const float *>(reinterpret_cast<const char *>(base) +
                                                       static_cast<long long>(y) * rowBytes);
    for (int x = cx0; x < cx1; x += 4) {
      const float *px = row + static_cast<long long>(x) * 4;
      for (int c = 0; c < 3; ++c)
        if (px[c] >= kClipLevel) ++clipCount[c];
    }
  }
  const double n = static_cast<double>(rows) * static_cast<double>(colsPerRow);
  for (int c = 0; c < 3; ++c) s.clipFraction[c] = static_cast<double>(clipCount[c]) / n;
  return s;
}

} // namespace actinic
