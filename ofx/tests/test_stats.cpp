// VAL-STATS-001: statistics exact on known buffers, stride handled,
// non-finite rule applied, deterministic across repeats and threads.
#include "stats.hpp"
#include "test_util.hpp"

#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

using namespace actinic;

namespace {

bool eq(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }

void testKnownBuffer() {
  // 4x3 image in a 6-wide padded buffer; window is the full 4x3.
  // Rows (stride 6 pixels): row y has 6 pixels, we use x in [0,4).
  // Pixel values chosen for hand-checkable stats.
  std::vector<float> buf(6 * 3 * 4, -7.0f); // padding sentinel must not leak in
  auto set = [&](int x, int y, float r, float g, float b) {
    float *p = buf.data() + (static_cast<size_t>(y) * 6 + x) * 4;
    p[0] = r; p[1] = g; p[2] = b; p[3] = 0.5f;
  };
  set(0, 0, 0.0f, 1.0f, 2.0f);
  set(1, 0, 4.0f, 3.0f, 6.0f);
  set(2, 0, 8.0f, 5.0f, 10.0f);
  set(3, 0, 12.0f, 7.0f, 14.0f);
  set(0, 1, 16.0f, 9.0f, 18.0f);
  set(1, 1, 20.0f, 11.0f, 22.0f);
  set(2, 1, 24.0f, 13.0f, 26.0f);
  set(3, 1, 28.0f, 15.0f, 30.0f);
  set(0, 2, 32.0f, 17.0f, 34.0f);
  set(1, 2, 36.0f, 19.0f, 38.0f);
  set(2, 2, 40.0f, 21.0f, 42.0f);
  set(3, 2, 44.0f, 23.0f, 46.0f);

  ImageStats s = imageStats(buf.data(), 6 * 4 * sizeof(float), 0, 0, 4, 3);
  CHECK(s.pixelCount == 12);
  CHECK(s.nonFiniteCount == 0);
  // R: values 0,4,...,44 -> min 0 max 44 mean 264/12 = 22
  CHECK(s.ch[0].min == 0.0 && s.ch[0].max == 44.0 && eq(s.ch[0].mean, 22.0));
  // G: 1..23 odd -> mean 12
  CHECK(s.ch[1].min == 1.0 && s.ch[1].max == 23.0 && eq(s.ch[1].mean, 12.0));
  // B: 2..46 even -> mean 24
  CHECK(s.ch[2].min == 2.0 && s.ch[2].max == 46.0 && eq(s.ch[2].mean, 24.0));

  // Sub-window with padding on both axes: x in [1,3), y in [1,3).
  ImageStats sub = imageStats(buf.data(), 6 * 4 * sizeof(float), 1, 1, 3, 3);
  CHECK(sub.pixelCount == 4);
  // R values 20,24,36,40 -> mean 30; G 11,13,19,21 -> mean 16; B 22,26,38,42 -> mean 32
  CHECK(eq(sub.ch[0].mean, 30.0) && eq(sub.ch[1].mean, 16.0) && eq(sub.ch[2].mean, 32.0));
  CHECK(sub.ch[0].min == 20.0 && sub.ch[0].max == 40.0);
}

void testNonFinite() {
  // A pixel with a NaN in one channel is excluded from all channels.
  // 2x2 image: 2 pixels per row, 4 floats per pixel.
  std::vector<float> buf(2 * 2 * 4, 0.0f);
  buf[0] = 1.0f; buf[1] = 2.0f; buf[2] = 3.0f; buf[3] = 1.0f;
  buf[4] = std::nanf(""); buf[5] = 4.0f; buf[6] = 5.0f; buf[7] = 1.0f; // NaN in R
  buf[8] = 6.0f; buf[9] = 7.0f; buf[10] = std::numeric_limits<float>::infinity(); buf[11] = 1.0f;
  buf[12] = 8.0f; buf[13] = 9.0f; buf[14] = 10.0f; buf[15] = 1.0f;
  ImageStats s = imageStats(buf.data(), 2 * 4 * sizeof(float), 0, 0, 2, 2);
  CHECK(s.pixelCount == 2);
  CHECK(s.nonFiniteCount == 2);
  CHECK(s.ch[0].min == 1.0 && s.ch[0].max == 8.0 && eq(s.ch[0].mean, 4.5));
  CHECK(s.ch[1].min == 2.0 && s.ch[1].max == 9.0 && eq(s.ch[1].mean, 5.5));
  CHECK(s.ch[2].min == 3.0 && s.ch[2].max == 10.0 && eq(s.ch[2].mean, 6.5));
  // All-non-finite window.
  std::vector<float> nf(4, std::nanf(""));
  ImageStats e = imageStats(nf.data(), 4 * sizeof(float), 0, 0, 1, 1);
  CHECK(e.pixelCount == 0 && e.nonFiniteCount == 1);
  CHECK(e.ch[0].min == 0.0 && e.ch[0].max == 0.0 && e.ch[0].mean == 0.0);
  // Empty window.
  ImageStats z = imageStats(buf.data(), 2 * 4 * sizeof(float), 1, 0, 1, 2);
  CHECK(z.pixelCount == 0 && z.nonFiniteCount == 0);
}

void testDeterministicAndThreaded() {
  const int W = 64, H = 48;
  std::vector<float> buf(static_cast<size_t>(W) * H * 4);
  for (size_t i = 0; i < buf.size(); ++i) buf[i] = static_cast<float>((i * 37) % 101) / 100.0f - 0.5f;
  int rowBytes = W * 4 * static_cast<int>(sizeof(float));
  ImageStats ref = imageStats(buf.data(), rowBytes, 0, 0, W, H);
  ImageStats ref2 = imageStats(buf.data(), rowBytes, 0, 0, W, H);
  CHECK(std::memcmp(&ref, &ref2, sizeof(ImageStats)) == 0);

  // Concurrent runs must be identical (no shared mutable state).
  std::vector<ImageStats> results(8);
  std::vector<std::thread> threads;
  for (int t = 0; t < 8; ++t)
    threads.emplace_back([&results, &buf, rowBytes, W, H, t] {
      results[static_cast<size_t>(t)] = imageStats(buf.data(), rowBytes, 4, 3, W - 2, H - 1);
    });
  for (auto &th : threads) th.join();
  for (const auto &r : results) {
    CHECK(r.pixelCount == (W - 6) * (H - 4));
    CHECK(std::memcmp(&r.ch[0], &results[0].ch[0], sizeof(r.ch)) == 0);
  }
}

} // namespace

int main() {
  testKnownBuffer();
  testNonFinite();
  testDeterministicAndThreaded();
  std::printf("test_stats: all checks passed\n");
  return 0;
}
