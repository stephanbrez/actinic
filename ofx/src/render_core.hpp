#ifndef ACTINIC_RENDER_CORE_H
#define ACTINIC_RENDER_CORE_H

#include "normalize.hpp"

namespace actinic {

// Inclusive-exclusive pixel window; origins may be zero, negative or odd.
struct PixelWindow {
  int x0 = 0;
  int y0 = 0;
  int x1 = 0;
  int y1 = 0;
  int width() const { return x1 - x0; }
  int height() const { return y1 - y0; }
};

// srcBase/dstBase point at pixel (0,0) of their buffers; rowBytes is the byte
// stride of each row. Precondition: window lies inside both buffers' bounds.
// Only pixels inside the window are written to dst.
int renderWindow(const float *srcBase, int srcRowBytes, float *dstBase, int dstRowBytes,
                 const PixelWindow &window, const NormParams &p, double renderScale);

} // namespace actinic

#endif
