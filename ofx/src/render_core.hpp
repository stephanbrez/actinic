// Render-window processing: applies GainOffset to exactly the requested
// window of a float RGBA image. Pure function of its arguments; per-pixel
// independent, so any tiling of the window produces a bit-identical result.
#ifndef ACTINIC_RENDER_CORE_H
#define ACTINIC_RENDER_CORE_H

#include "transform.hpp"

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
void renderWindow(const float *srcBase, int srcRowBytes, float *dstBase, int dstRowBytes,
                  const PixelWindow &window, const GainOffset &g);

} // namespace actinic

#endif
