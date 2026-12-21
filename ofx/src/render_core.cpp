#include "render_core.hpp"

namespace actinic {

void renderWindow(const float *srcBase, int srcRowBytes, float *dstBase, int dstRowBytes,
                  const PixelWindow &window, const GainOffset &g) {
  if (!srcBase || !dstBase || window.width() <= 0 || window.height() <= 0) return;
  for (int y = window.y0; y < window.y1; ++y) {
    const float *src = reinterpret_cast<const float *>(reinterpret_cast<const char *>(srcBase) +
                                                       static_cast<long long>(y) * srcRowBytes) +
                       static_cast<long long>(window.x0) * 4;
    float *dst = reinterpret_cast<float *>(reinterpret_cast<char *>(dstBase) +
                                           static_cast<long long>(y) * dstRowBytes) +
                 static_cast<long long>(window.x0) * 4;
    transformRGBA(src, dst, static_cast<unsigned long>(window.width()), g);
  }
}

int renderWindow(const float *srcBase, int srcRowBytes, float *dstBase, int dstRowBytes,
                 const PixelWindow &window, const NormParams &p, double renderScale) {
  (void)renderScale; // per-pixel port: see render_core.hpp (VAL-PORT-007)
  if (!srcBase || !dstBase || window.width() <= 0 || window.height() <= 0) return 0;
  for (int y = window.y0; y < window.y1; ++y) {
    const float *src = reinterpret_cast<const float *>(reinterpret_cast<const char *>(srcBase) +
                                                       static_cast<long long>(y) * srcRowBytes) +
                       static_cast<long long>(window.x0) * 4;
    float *dst = reinterpret_cast<float *>(reinterpret_cast<char *>(dstBase) +
                                           static_cast<long long>(y) * dstRowBytes) +
                 static_cast<long long>(window.x0) * 4;
    int st = normalizeRGBA(src, dst, static_cast<unsigned long>(window.width()), p);
    if (st != 0) return st;
  }
  return 0;
}

} // namespace actinic
