// VAL-XFORM-001: bit-exact identity at defaults, exact formula on RGB with
// distinct per-channel values, alpha preserved, defined output on edge values.
#include "transform.hpp"
#include "test_util.hpp"

#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

using namespace actinic;

namespace {

bool sameFloat(float a, float b) {
  if (std::isnan(a) && std::isnan(b)) return true;
  return std::memcmp(&a, &b, sizeof(float)) == 0;
}

void testIdentityBitExact() {
  const float specials[] = {0.0f, -0.0f, 1.0f, -1.0f, 1e-38f, 3.4e38f, std::nanf(""),
                            std::numeric_limits<float>::infinity(),
                            -std::numeric_limits<float>::infinity(), 1.5f, 2.25f};
  std::vector<float> src;
  for (float v : specials)
    for (int k = 0; k < 4; ++k) src.push_back(v);
  size_t n = src.size() / 4;
  std::vector<float> dst(src.size(), 123.0f);
  transformRGBA(src.data(), dst.data(), n, GainOffset{});
  CHECK(std::memcmp(src.data(), dst.data(), src.size() * sizeof(float)) == 0);
  // In-place identity must be a no-op too.
  std::vector<float> buf(src);
  transformRGBA(buf.data(), buf.data(), n, GainOffset{});
  CHECK(std::memcmp(buf.data(), src.data(), src.size() * sizeof(float)) == 0);
}

void testFormula() {
  GainOffset g;
  g.gain[0] = 1.25;  g.offset[0] = 0.02;
  g.gain[1] = 0.9;   g.offset[1] = -0.03;
  g.gain[2] = 1.1;   g.offset[2] = 0.05;
  const float in[8] = {0.5f, 0.25f, 0.75f, 1.0f, 0.0f, 1.0f, 0.5f, -0.25f};
  float out[8] = {};
  transformRGBA(in, out, 2, g);
  CHECK(out[0] == static_cast<float>(0.5 * 1.25 + 0.02));   // 0.645
  CHECK(out[1] == static_cast<float>(0.25 * 0.9 - 0.03));   // 0.195
  CHECK(out[2] == static_cast<float>(0.75 * 1.1 + 0.05));   // 0.875
  CHECK(out[3] == 1.0f);                                    // alpha preserved
  CHECK(out[4] == 0.02f);
  CHECK(out[5] == static_cast<float>(1.0 * 0.9 - 0.03));
  CHECK(out[6] == static_cast<float>(0.5 * 1.1 + 0.05));
  CHECK(out[7] == -0.25f);
  // Distinct per-channel results on the same input.
  const float px[4] = {0.1f, 0.1f, 0.1f, 0.9f};
  float po[4];
  transformRGBA(px, po, 1, g);
  CHECK(po[0] != po[1] && po[1] != po[2] && po[0] != po[2]);
  CHECK(po[3] == 0.9f);
}

void testEdgeValues() {
  GainOffset g;
  g.gain[0] = 2.0; g.offset[0] = 1.0;
  g.gain[1] = 1.0; g.offset[1] = 0.0;
  g.gain[2] = -1.0; g.offset[2] = 0.5;
  const float in[16] = {std::nanf(""), 0.0f, 0.0f, 0.5f,
                        std::numeric_limits<float>::infinity(), -2.0f, 3.0f, 0.5f,
                        -std::numeric_limits<float>::infinity(), 2.0f, 1.0f, 0.5f,
                        -1.0f, 5.0f, 10.0f, 0.5f};
  float out[16] = {};
  transformRGBA(in, out, 4, g); // must not crash; NaN/Inf propagate
  CHECK(std::isnan(out[0]));
  CHECK(std::isinf(out[4]) && out[4] > 0);
  CHECK(std::isinf(out[8]) && out[8] < 0);
  CHECK(out[1] == 0.0f && out[2] == 0.5f); // pixel 0: G=0*1+0, B=0*-1+0.5
  CHECK(out[9] == 2.0f && out[10] == static_cast<float>(-1.0 + 0.5));
  CHECK(out[12] == -1.0f && out[13] == 5.0f && out[14] == static_cast<float>(-10.0 + 0.5));
  CHECK(out[3] == 0.5f && out[7] == 0.5f && out[11] == 0.5f && out[15] == 0.5f);
}

} // namespace

int main() {
  testIdentityBitExact();
  testFormula();
  testEdgeValues();
  std::printf("test_transform: all checks passed\n");
  return 0;
}
