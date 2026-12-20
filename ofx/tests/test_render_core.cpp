// VAL-RENDER-001 (library part) and VAL-RENDER-003: any render window is
// correct, stitching sub-windows equals the full render, output outside the
// window is untouched, and concurrent renders are safe and bit-identical.
#include "render_core.hpp"
#include "test_util.hpp"

#include <cstring>
#include <limits>
#include <thread>
#include <vector>

using namespace actinic;

namespace {

constexpr int kW = 33; // odd sizes on purpose
constexpr int kH = 21;

std::vector<float> makeSrc() {
  std::vector<float> src(static_cast<size_t>(kW) * kH * 4);
  for (size_t i = 0; i < src.size(); ++i)
    src[i] = static_cast<float>(static_cast<int>(i % 251) - 125) / 125.0f; // -1..1 incl. 0, negatives
  return src;
}

GainOffset testParams() {
  GainOffset g;
  g.gain[0] = 1.25;  g.offset[0] = 0.02;
  g.gain[1] = 0.8;   g.offset[1] = -0.03;
  g.gain[2] = 1.1;   g.offset[2] = 0.05;
  return g;
}

void testFullEqualsStitched() {
  std::vector<float> src = makeSrc();
  GainOffset g = testParams();
  int rb = kW * 4 * static_cast<int>(sizeof(float));

  std::vector<float> full(static_cast<size_t>(kW) * kH * 4, -99.0f);
  renderWindow(src.data(), rb, full.data(), rb, PixelWindow{0, 0, kW, kH}, g);

  // Stitch from sub-windows incl. overlapping, odd, negative-origin windows.
  std::vector<float> stitched(static_cast<size_t>(kW) * kH * 4, -99.0f);
  // Disjoint strips (odd sizes, varied origins) covering the whole frame,
  // plus one redundant overlapping window re-rendered afterwards.
  const PixelWindow wins[] = {
      {0, 0, 7, 5},    {7, 0, 15, 5},  {15, 0, kW, 5},
      {0, 5, 9, 12},   {9, 5, 22, 12}, {22, 5, kW, 12},
      {0, 12, 13, 17}, {13, 12, 27, 17}, {27, 12, kW, 17},
      {0, 17, 15, kH}, {15, 17, kW, kH},
      {9, 5, 22, 12}, // redundant overlap: rendering twice must not change pixels
  };
  for (const PixelWindow &w : wins) renderWindow(src.data(), rb, stitched.data(), rb, w, g);
  CHECK(std::memcmp(full.data(), stitched.data(), full.size() * sizeof(float)) == 0);

  // Negative-origin window: the source too must cover those coordinates, so
  // place a 33x21 source at virtual offset (3,2) inside a 39x25 buffer and
  // render window x in [-3,30), y in [-2,19) — landing on cols 0..32, rows 0..20.
  std::vector<float> srcVirt(static_cast<size_t>(39) * 25 * 4, -77.0f);
  float *svbase = srcVirt.data() + (static_cast<size_t>(2) * 39 + 3) * 4;
  (void)svbase;
  // Fill actual cols 0..32, rows 0..20: these are the pixels the window,
  // expressed relative to base (3,2), will read at wx in [-3,30), wy in [-2,19).
  for (int y = 0; y < kH; ++y)
    std::memcpy(srcVirt.data() + static_cast<size_t>(y) * 39 * 4,
                src.data() + static_cast<size_t>(y) * kW * 4,
                static_cast<size_t>(kW) * 4 * sizeof(float));
  std::vector<float> dstVirt(static_cast<size_t>(39) * 25 * 4, -99.0f);
  float *dvbase = dstVirt.data() + (static_cast<size_t>(2) * 39 + 3) * 4;
  int vrb = 39 * 4 * static_cast<int>(sizeof(float));
  renderWindow(svbase, vrb, dvbase, vrb, PixelWindow{-3, -2, kW - 3, kH - 2}, g);
  for (int y = 0; y < kH; ++y)
    CHECK(std::memcmp(dstVirt.data() + static_cast<size_t>(y) * 39 * 4,
                      full.data() + static_cast<size_t>(y) * kW * 4,
                      static_cast<size_t>(kW) * 4 * sizeof(float)) == 0);
}

void testWindowOnly() {
  std::vector<float> src = makeSrc();
  GainOffset g = testParams();
  int rb = kW * 4 * static_cast<int>(sizeof(float));
  std::vector<float> dst(static_cast<size_t>(kW) * kH * 4, -99.0f);
  PixelWindow w{5, 6, 17, 14};
  renderWindow(src.data(), rb, dst.data(), rb, w, g);
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; ++x) {
      const float *p = dst.data() + (static_cast<size_t>(y) * kW + x) * 4;
      bool inside = x >= w.x0 && x < w.x1 && y >= w.y0 && y < w.y1;
      if (!inside) {
        CHECK(p[0] == -99.0f && p[1] == -99.0f && p[2] == -99.0f && p[3] == -99.0f);
      } else {
        CHECK(p[3] == src[(static_cast<size_t>(y) * kW + x) * 4 + 3]); // alpha copied
      }
    }
}

void testConcurrent() {
  std::vector<float> src = makeSrc();
  GainOffset g = testParams(); // shared instance params
  int rb = kW * 4 * static_cast<int>(sizeof(float));

  std::vector<float> ref(static_cast<size_t>(kW) * kH * 4, -99.0f);
  renderWindow(src.data(), rb, ref.data(), rb, PixelWindow{0, 0, kW, kH}, g);

  constexpr int kThreads = 8;
  constexpr int kIters = 1000;
  std::vector<std::vector<float>> outs(kThreads,
                                       std::vector<float>(static_cast<size_t>(kW) * kH * 4, -99.0f));
  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&outs, &src, rb, &g, t] {
      std::vector<float> &dst = outs[static_cast<size_t>(t)];
      const PixelWindow wins[] = {
          {0, 0, kW, kH},          // overlapping
          {t % 4, t % 3, kW, kH},  // shifted overlapping windows
          {0, 0, kW - 1, kH - 1},  // odd edges
      };
      for (int i = 0; i < kIters; ++i) {
        // Each thread renders full+overlap windows to its own output; the
        // disjoint-shared case is covered by the band loop below.
        const PixelWindow &w = wins[i % 3];
        renderWindow(src.data(), rb, dst.data(), rb, w, g);
      }
    });
  }
  for (auto &th : threads) th.join();
  for (const auto &dst : outs) CHECK(std::memcmp(ref.data(), dst.data(), ref.size() * sizeof(float)) == 0);

  // Disjoint windows into one shared output with shared params: threads write
  // separate x-bands of the same buffer repeatedly.
  std::vector<float> shared(static_cast<size_t>(kW) * kH * 4, -99.0f);
  std::vector<std::thread> bands;
  for (int t = 0; t < kThreads; ++t) {
    int x0 = kW * t / kThreads;
    int x1 = kW * (t + 1) / kThreads;
    bands.emplace_back([&shared, &src, rb, &g, x0, x1] {
      for (int i = 0; i < kIters; ++i)
        renderWindow(src.data(), rb, shared.data(), rb, PixelWindow{x0, 0, x1, kH}, g);
    });
  }
  for (auto &th : bands) th.join();
  CHECK(std::memcmp(ref.data(), shared.data(), ref.size() * sizeof(float)) == 0);
}

} // namespace

int main() {
  testFullEqualsStitched();
  testWindowOnly();
  testConcurrent();
  std::printf("test_render_core: all checks passed\n");
  return 0;
}
