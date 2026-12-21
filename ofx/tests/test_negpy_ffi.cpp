// VAL-FFI-002/003: the negpy_ffi C ABI exercised from C++ over the real
// staticlib: bad-input error codes without a crash, and a concurrency test
// (>=8 threads x >=50 iterations, mixed buffer sizes) bit-exact vs a serial
// run. Run under both the plain and the TSan build (ctest test_negpy_ffi).
#include "negpy_ffi.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

#include "test_util.hpp"

namespace {

constexpr int kThreads = 8;
constexpr int kIterations = 50;

// Mixed sizes in floats: 3-channel pixels, below/above/crossing the kernels'
// 1 << 14-float rayon block (16384).
const size_t kSizes[] = {3, 300, 3 * 5461, 3 * 5462, 3 * 16384, 3 * 20000};
constexpr size_t kNumSizes = sizeof(kSizes) / sizeof(kSizes[0]);

const float kMatrix[9] = {1.0f, 0.0f, 0.0f, 0.25f, 0.75f,
                          0.0f, 0.1f, 0.05f, 0.85f};
const float kFloors[3] = {-2.5f, -2.0f, -3.0f};
const float kCeils[3] = {0.0f, -0.5f, 1.0f};

// Deterministic pseudo-values with the kernel edge cases sprinkled in:
// below-floor, tiny positive, > 1 (unclamped), +inf, NaN.
float sample(size_t i) {
  const uint32_t h = static_cast<uint32_t>(i) * 2654435761u;
  float v = static_cast<float>(h % 2001u) / 1000.0f - 1.0f;
  if (i % 997 == 0) v = -1.0f;
  if (i % 503 == 0) v = 1e-8f;
  if (i % 401 == 0) v = 100.0f;
  if (i % 251 == 0) v = std::numeric_limits<float>::infinity();
  if (i % 199 == 0) v = std::numeric_limits<float>::quiet_NaN();
  return v;
}

void bad_input_tests() {
  const float img[9] = {1.0f, 0.5f, 0.25f, 0.1f, 0.05f,
                        0.01f, 0.99f, 2.0f, 0.0f};
  float dst[12];
  for (float &v : dst) v = 7.5f;

  // Null pointers.
  CHECK(negpy_log_density_open(nullptr, 9, dst, 9) == NEGPY_ERR_NULL_PTR);
  CHECK(negpy_log_density_open(img, 9, nullptr, 9) == NEGPY_ERR_NULL_PTR);
  CHECK(negpy_unmix_log(img, 9, nullptr, 9, dst, 9) == NEGPY_ERR_NULL_PTR);
  CHECK(negpy_unmix_log(img, 9, kMatrix, 9, nullptr, 9) == NEGPY_ERR_NULL_PTR);
  CHECK(negpy_normalize_log_image(img, 9, nullptr, 3, kCeils, 3, dst, 9) ==
        NEGPY_ERR_NULL_PTR);
  CHECK(negpy_normalize_log_image(img, 9, kFloors, 3, nullptr, 3, dst, 9) ==
        NEGPY_ERR_NULL_PTR);
  CHECK(negpy_normalize_log_image(img, 9, kFloors, 3, kCeils, 3, nullptr, 9) ==
        NEGPY_ERR_NULL_PTR);

  // Zero length.
  CHECK(negpy_log_density_open(img, 0, dst, 0) == NEGPY_ERR_EMPTY);
  CHECK(negpy_unmix_log(img, 0, kMatrix, 9, dst, 0) == NEGPY_ERR_EMPTY);
  CHECK(negpy_normalize_log_image(img, 0, kFloors, 3, kCeils, 3, dst, 0) ==
        NEGPY_ERR_EMPTY);

  // Mismatched lengths: negpy_core's par_zip would silently truncate these.
  CHECK(negpy_log_density_open(img, 6, dst, 12) == NEGPY_ERR_LENGTH_MISMATCH);
  CHECK(negpy_log_density_open(img, 12, dst, 6) == NEGPY_ERR_LENGTH_MISMATCH);
  CHECK(negpy_unmix_log(img, 6, kMatrix, 9, dst, 12) ==
        NEGPY_ERR_LENGTH_MISMATCH);
  CHECK(negpy_normalize_log_image(img, 6, kFloors, 3, kCeils, 3, dst, 12) ==
        NEGPY_ERR_LENGTH_MISMATCH);
  // dst untouched by every rejected call above.
  for (const float v : dst) CHECK(v == 7.5f);

  // Wrong shapes.
  CHECK(negpy_unmix_log(img, 4, kMatrix, 9, dst, 4) == NEGPY_ERR_BAD_SHAPE);
  CHECK(negpy_normalize_log_image(img, 4, kFloors, 3, kCeils, 3, dst, 4) ==
        NEGPY_ERR_BAD_SHAPE);
  CHECK(negpy_unmix_log(img, 9, kMatrix, 8, dst, 9) == NEGPY_ERR_BAD_SHAPE);
  CHECK(negpy_unmix_log(img, 9, kMatrix, 10, dst, 9) == NEGPY_ERR_BAD_SHAPE);
  CHECK(negpy_normalize_log_image(img, 9, kFloors, 2, kCeils, 3, dst, 9) ==
        NEGPY_ERR_BAD_SHAPE);
  CHECK(negpy_normalize_log_image(img, 9, kFloors, 3, kCeils, 4, dst, 9) ==
        NEGPY_ERR_BAD_SHAPE);

  // Forced panic: contained by catch_unwind, error code, no crash, process
  // still alive (the checks below run afterwards).
  CHECK(negpy_test_force_panic() == NEGPY_ERR_PANIC);
}

void sanity_tests() {
  // Exact-value checks that do not depend on libm quality.
  const float img[6] = {1.0f, -1.0f, 0.0f, 1.0f, 2.0f, 3.0f};
  float dst[6] = {};
  const float identity[9] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f,
                             0.0f, 0.0f, 0.0f, 1.0f};
  const float zero[9] = {};
  const float floors[3] = {-1.0f, -1.0f, -1.0f};
  const float ceils[3] = {1.0f, 1.0f, 1.0f};

  CHECK(negpy_unmix_log(img, 6, identity, 9, dst, 6) == NEGPY_OK);
  CHECK(std::memcmp(dst, img, sizeof(img)) == 0);  // identity is a no-op
  CHECK(negpy_unmix_log(img, 6, zero, 9, dst, 6) == NEGPY_OK);
  for (const float v : dst) CHECK(v == 0.0f);

  // log10(1.0) == 0 exactly.
  CHECK(negpy_log_density_open(img, 1, dst, 1) == NEGPY_OK);
  CHECK(dst[0] == 0.0f);

  // (v - (-1)) / 2 for v in {-1, 0, 1} is exact: 0, 0.5, 1.
  const float ramp[3] = {-1.0f, 0.0f, 1.0f};
  CHECK(negpy_normalize_log_image(ramp, 3, floors, 3, ceils, 3, dst, 3) ==
        NEGPY_OK);
  CHECK(dst[0] == 0.0f);
  CHECK(dst[1] == 0.5f);
  CHECK(dst[2] == 1.0f);
}

void concurrency_tests() {
  // Serial reference per size, computed once.
  std::vector<std::vector<float>> refImg(kNumSizes), refOpen(kNumSizes),
      refUnmix(kNumSizes), refNorm(kNumSizes);
  for (size_t s = 0; s < kNumSizes; ++s) {
    const size_t n = kSizes[s];
    refImg[s].resize(n);
    for (size_t i = 0; i < n; ++i) refImg[s][i] = sample(i);
    refOpen[s].assign(n, -999.0f);
    refUnmix[s].assign(n, -999.0f);
    refNorm[s].assign(n, -999.0f);
    CHECK(negpy_log_density_open(refImg[s].data(), n, refOpen[s].data(), n) ==
          NEGPY_OK);
    CHECK(negpy_unmix_log(refImg[s].data(), n, kMatrix, 9, refUnmix[s].data(),
                          n) == NEGPY_OK);
    CHECK(negpy_normalize_log_image(refImg[s].data(), n, kFloors, 3, kCeils, 3,
                                    refNorm[s].data(), n) == NEGPY_OK);
  }

  // 8 threads x 50 iterations over mixed sizes, bit-exact vs serial.
  std::atomic<int> failures{0};
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([t, &failures, &refImg, &refOpen, &refUnmix,
                          &refNorm] {
      for (int it = 0; it < kIterations; ++it) {
        const size_t s =
            static_cast<size_t>((t + it) % static_cast<int>(kNumSizes));
        const size_t n = kSizes[s];
        std::vector<float> img(n), open(n), unmix(n), norm(n);
        for (size_t i = 0; i < n; ++i) img[i] = sample(i);
        if (negpy_log_density_open(img.data(), n, open.data(), n) != NEGPY_OK ||
            negpy_unmix_log(img.data(), n, kMatrix, 9, unmix.data(), n) !=
                NEGPY_OK ||
            negpy_normalize_log_image(img.data(), n, kFloors, 3, kCeils, 3,
                                      norm.data(), n) != NEGPY_OK) {
          failures.fetch_add(1);
          continue;
        }
        if (std::memcmp(open.data(), refOpen[s].data(), n * sizeof(float)) !=
                0 ||
            std::memcmp(unmix.data(), refUnmix[s].data(), n * sizeof(float)) !=
                0 ||
            std::memcmp(norm.data(), refNorm[s].data(), n * sizeof(float)) !=
                0) {
          failures.fetch_add(1);
        }
      }
    });
  }
  for (std::thread &th : threads) th.join();
  CHECK(failures.load() == 0);
}

}  // namespace

int main() {
  bad_input_tests();
  sanity_tests();
  concurrency_tests();
  std::printf("test_negpy_ffi: all checks passed\n");
  return 0;
}
