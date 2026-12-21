// VAL-PORT-007: the normalization render is window/tile invariant and
// deterministic. Byte-compares (memcmp) a full-window render against
// reassemblies from arbitrary sub-windows, repeated renders, and renders with
// the render-scale argument varied.
#include "normalize.hpp"
#include "render_core.hpp"
#include "test_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

using namespace actinic;

namespace {

constexpr int kW = 17; // odd sizes on purpose
constexpr int kH = 13;
constexpr int kStrideFloats = kW * 4 + 7; // padded rows: catch stride bugs

NormalizationConfig testConfig() {
  // Unmix path ON (worst case for window invariance) with the golden base
  // bounds.
  NormalizationConfig c;
  double floors[3] = {-3.2, -3.1, -3.0};
  double ceils[3] = {0.0, -0.06, -0.12};
  std::memcpy(c.local_floors, floors, sizeof floors);
  std::memcpy(c.local_ceils, ceils, sizeof ceils);
  c.crosstalk_strength = 0.5;
  c.has_crosstalk_matrix = true;
  const double ektar[9] = {1.0, -0.0739, -0.0004, -0.0972, 1.0, -0.0692, -0.1037, 0.0157, 1.0};
  std::memcpy(c.crosstalk_matrix, ektar, sizeof ektar);
  return c;
}

std::vector<float> makeImage() {
  std::vector<float> img(static_cast<size_t>(kH) * kStrideFloats, 0.0f);
  unsigned seed = 1;
  for (int y = 0; y < kH; ++y) {
    for (int x = 0; x < kW; ++x) {
      seed = seed * 1103515245u + 12345u;
      float v = static_cast<float>(seed % 2000) / 1000.0f - 0.9f; // -0.9..1.1
      float *px = img.data() + static_cast<size_t>(y) * kStrideFloats + x * 4;
      px[0] = v;
      px[1] = v * 0.7f + 0.05f;
      px[2] = -std::fabs(v); // negatives and a NaN/Inf corner
      px[3] = static_cast<float>(seed % 17) - 8.0f; // distinct alpha marker
    }
  }
  float *corner = img.data() + 5 * kStrideFloats + 7 * 4;
  corner[0] = std::nanf("");
  corner[1] = std::numeric_limits<float>::infinity();
  corner[2] = -std::numeric_limits<float>::infinity();
  corner[3] = 0.25f;
  return img;
}

std::vector<float> renderFull(const std::vector<float> &img, const NormParams &p,
                              double renderScale = 1.0) {
  std::vector<float> out(img.size(), 123.0f);
  CHECK(renderWindow(img.data(), kStrideFloats * 4, out.data(), kStrideFloats * 4,
                     PixelWindow{0, 0, kW, kH}, p, renderScale) == 0);
  return out;
}

void renderSub(const std::vector<float> &img, std::vector<float> &out, const NormParams &p,
               int x0, int y0, int x1, int y1, double renderScale = 1.0) {
  CHECK(renderWindow(img.data(), kStrideFloats * 4, out.data(), kStrideFloats * 4,
                     PixelWindow{x0, y0, x1, y1}, p, renderScale) == 0);
}

bool sameBytes(const std::vector<float> &a, const std::vector<float> &b) {
  return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

} // namespace

int main() {
  const NormParams p = makeNormParams(testConfig());
  CHECK(p.unmix);
  const std::vector<float> img = makeImage();
  const std::vector<float> reference = renderFull(img, p);

  // 1x1 tiles: every pixel its own window.
  {
    std::vector<float> tiled(img.size(), 123.0f);
    for (int y = 0; y < kH; ++y)
      for (int x = 0; x < kW; ++x) renderSub(img, tiled, p, x, y, x + 1, y + 1);
    CHECK(sameBytes(tiled, reference));
  }

  // 7x5 tiles over the odd extents (last column/row partial).
  {
    std::vector<float> tiled(img.size(), 123.0f);
    for (int y = 0; y < kH; y += 5)
      for (int x = 0; x < kW; x += 7)
        renderSub(img, tiled, p, x, y, std::min(x + 7, kW), std::min(y + 5, kH));
    CHECK(sameBytes(tiled, reference));
  }

  // 64x64 tiles: larger than the image -> clipped to one window.
  {
    std::vector<float> tiled(img.size(), 123.0f);
    for (int y = 0; y < kH; y += 64)
      for (int x = 0; x < kW; x += 64)
        renderSub(img, tiled, p, x, y, std::min(x + 64, kW), std::min(y + 64, kH));
    CHECK(sameBytes(tiled, reference));
  }

  // Row strips and column strips.
  {
    std::vector<float> tiled(img.size(), 123.0f);
    for (int y = 0; y < kH; ++y) renderSub(img, tiled, p, 0, y, kW, y + 1);
    CHECK(sameBytes(tiled, reference));
    for (int x = 0; x < kW; ++x) renderSub(img, tiled, p, x, 0, x + 1, kH);
    CHECK(sameBytes(tiled, reference));
  }

  // Non-aligned odd splits, and a window with offset != 0 rendered into a copy
  // of the source (only that region may change).
  {
    std::vector<float> tiled(img.size(), 123.0f);
    renderSub(img, tiled, p, 0, 0, 3, 5);
    renderSub(img, tiled, p, 3, 0, kW, 5);
    renderSub(img, tiled, p, 0, 5, 11, 9);
    renderSub(img, tiled, p, 11, 5, kW, 9);
    renderSub(img, tiled, p, 0, 9, kW, kH);
    CHECK(sameBytes(tiled, reference));

    // Window with offset != 0 into a dst that starts as the source image: the
    // window's pixels must match the full render, and nothing else may change.
    std::vector<float> region(img);
    renderSub(img, region, p, 5, 3, 12, 11);
    for (int y = 0; y < kH; ++y) {
      for (int x = 0; x < kW; ++x) {
        const float *r = &region[static_cast<size_t>(y) * kStrideFloats + x * 4];
        const float *f = &reference[static_cast<size_t>(y) * kStrideFloats + x * 4];
        const float *s = &img[static_cast<size_t>(y) * kStrideFloats + x * 4];
        if (x >= 5 && x < 12 && y >= 3 && y < 11)
          CHECK(std::memcmp(r, f, 4 * sizeof(float)) == 0);
        else
          CHECK(std::memcmp(r, s, 4 * sizeof(float)) == 0);
      }
    }
  }

  // The render-scale argument cannot change per-pixel results (VAL-PORT-007).
  for (double scale : {0.5, 1.0, 2.0, 3.7})
    CHECK(sameBytes(renderFull(img, p, scale), reference));

  // Repeated renders are bit-identical.
  CHECK(sameBytes(renderFull(img, p), reference));
  CHECK(sameBytes(renderFull(img, p), reference));

  // Identity path (crosstalk off) is window-invariant too.
  {
    NormalizationConfig c = testConfig();
    c.crosstalk_strength = 0.0;
    const NormParams pOff = makeNormParams(c);
    CHECK(!pOff.unmix);
    const std::vector<float> refOff = renderFull(img, pOff);
    std::vector<float> tiled(img.size(), 123.0f);
    for (int y = 0; y < kH; y += 3)
      for (int x = 0; x < kW; x += 5)
        renderSub(img, tiled, pOff, x, y, std::min(x + 5, kW), std::min(y + 3, kH));
    CHECK(sameBytes(tiled, refOff));
  }

  // Concurrent renders (host render threads) are safe and bit-identical.
  {
    std::vector<float> a(img.size(), 123.0f), b(img.size(), 123.0f);
    std::thread t1([&] { renderSub(img, a, p, 0, 0, kW, kH); });
    std::thread t2([&] { renderSub(img, b, p, 0, 0, kW, kH); });
    t1.join();
    t2.join();
    CHECK(sameBytes(a, reference));
    CHECK(sameBytes(b, reference));
  }

  // No whole-image statistics: rendering a sub-window never reads other rows'
  // results -- proven above by tiling, and the params carry no image data.
  std::printf("test_render_norm: all checks passed\n");
  return 0;
}
