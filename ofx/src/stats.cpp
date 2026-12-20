#include "stats.hpp"

#include <cmath>

namespace actinic {

ImageStats imageStats(const float *base, int rowBytes, int x0, int y0, int x1, int y1) {
  ImageStats s;
  if (!base || x1 <= x0 || y1 <= y0) return s;
  double sum[3] = {0.0, 0.0, 0.0};
  double mn[3] = {0.0, 0.0, 0.0};
  double mx[3] = {0.0, 0.0, 0.0};
  bool first = true;
  for (int y = y0; y < y1; ++y) {
    const float *row = reinterpret_cast<const float *>(reinterpret_cast<const char *>(base) +
                                                       static_cast<long long>(y) * rowBytes);
    for (int x = x0; x < x1; ++x) {
      const float *px = row + static_cast<long long>(x) * 4;
      if (!std::isfinite(px[0]) || !std::isfinite(px[1]) || !std::isfinite(px[2])) {
        ++s.nonFiniteCount;
        continue;
      }
      for (int c = 0; c < 3; ++c) {
        double v = static_cast<double>(px[c]);
        sum[c] += v;
        if (first || v < mn[c]) mn[c] = v;
        if (first || v > mx[c]) mx[c] = v;
      }
      first = false;
      ++s.pixelCount;
    }
  }
  for (int c = 0; c < 3; ++c) {
    s.ch[c].min = mn[c];
    s.ch[c].max = mx[c];
    s.ch[c].mean = s.pixelCount > 0 ? sum[c] / static_cast<double>(s.pixelCount) : 0.0;
  }
  return s;
}

} // namespace actinic
