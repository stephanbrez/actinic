// VAL-OFX-004: diagnostics counts on arrays with known counts, clip-fraction
// parity vs NegPy measure_clip_fractions(image, None, 0.05) goldens (captured
// by tools/phase2/diagnostics.py from the pinned venv), the empty-window NaN,
// and proof that diagnostics neither mutate the buffer nor the render output.
//
// The arrays here mirror tools/phase2/diagnostics.py exactly (same formulas,
// same f32 values); a change on either side must be mirrored.
#include "develop.hpp"
#include "json.hpp"
#include "render_core.hpp"
#include "stats.hpp"
#include "test_util.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace actinic;

namespace {

bool bitEqual(double a, double b) {
  if (std::isnan(a) && std::isnan(b)) return true;
  return std::memcmp(&a, &b, sizeof(double)) == 0;
}

// Wraps an HxWx3 float image as RGBA (alpha 1), the layout Analyze fetches.
std::vector<float> asRGBA(const std::vector<float> &rgb, size_t pixels) {
  std::vector<float> out(pixels * 4);
  for (size_t i = 0; i < pixels; ++i) {
    out[i * 4 + 0] = rgb[i * 3 + 0];
    out[i * 4 + 1] = rgb[i * 3 + 1];
    out[i * 4 + 2] = rgb[i * 3 + 2];
    out[i * 4 + 3] = 1.0f;
  }
  return out;
}

RenderDiagnostics diag(const std::vector<float> &rgba, int w, int h) {
  return imageDiagnostics(rgba.data(), static_cast<int>(w * 4 * sizeof(float)), 0, 0, w, h);
}

// ---- the shared arrays (must match tools/phase2/diagnostics.py) ----

std::vector<float> ramp13x5(size_t *pixels) {
  const int H = 13, W = 5;
  *pixels = static_cast<size_t>(H) * W;
  std::vector<float> img(*pixels * 3);
  for (int r = 0; r < H; ++r)
    for (int c = 0; c < W; ++c)
      for (int ch = 0; ch < 3; ++ch)
        img[(static_cast<size_t>(r) * W + c) * 3 + ch] =
            static_cast<float>((r * W + c) * 3 + ch) / 64.0f;
  const std::pair<int, int> overrides[] = {{0, 0}, {1, 1}, {2, 2}, {3, 3},
                                           {4, 4}, {5, 0}, {6, 1}, {7, 2}};
  const float values[] = {-0.5f, 0.0f, 0.99f, 1.0f, 1.5f,
                          std::numeric_limits<float>::quiet_NaN(),
                          std::numeric_limits<float>::infinity(),
                          -std::numeric_limits<float>::infinity()};
  for (int i = 0; i < 8; ++i)
    for (int ch = 0; ch < 3; ++ch)
      img[(static_cast<size_t>(overrides[i].first) * W + overrides[i].second) * 3 + ch] = values[i];
  return img;
}

std::vector<float> clips64x64(size_t *pixels) {
  const int H = 64, W = 64;
  *pixels = static_cast<size_t>(H) * W;
  std::vector<float> img(*pixels * 3);
  for (int r = 0; r < H; ++r)
    for (int c = 0; c < W; ++c)
      for (int ch = 0; ch < 3; ++ch) {
        const int idx = (r * W + c) * 3 + ch;
        img[static_cast<size_t>(idx)] =
            idx % 7 == 0 ? 1.25f : static_cast<float>(idx % 89) / 128.0f;
      }
  return img;
}

std::vector<float> tiny3x3(size_t *pixels) {
  const float v[9] = {1.0f, 0.99f, 0.5f, 0.98f, 1.1f, 0.0f, -0.5f, 2.0f, std::numeric_limits<float>::quiet_NaN()};
  *pixels = 9;
  std::vector<float> img(27);
  for (int i = 0; i < 9; ++i)
    for (int ch = 0; ch < 3; ++ch) img[static_cast<size_t>(i) * 3 + ch] = v[i];
  return img;
}

void testKnownCounts() {
  // tiny_3x3, hand-counted: 27 samples; NaN x3; <=0: 0.0 x3, -0.5 x3; >1: 1.1 x3, 2.0 x3.
  size_t pixels = 0;
  const std::vector<float> rgb = tiny3x3(&pixels);
  const std::vector<float> rgba = asRGBA(rgb, pixels);
  const RenderDiagnostics d = diag(rgba, 3, 3);
  CHECK(d.nonFinite == 3);
  CHECK(d.leZero == 6);
  CHECK(d.gtOne == 6);
  // Sampled window (h=w=3, buffer crop 0): row 0, col 0 -> the 1.0 sample clips.
  CHECK(d.clipFraction[0] == 1.0 && d.clipFraction[1] == 1.0 && d.clipFraction[2] == 1.0);

  // 2x2: 0.5, 1.2 / -1.0, 0.99 -> sampled cell is (0,0)=0.5, no clip.
  std::vector<float> small(2 * 2 * 3);
  const float v[4] = {0.5f, 1.2f, -1.0f, 0.99f};
  for (int i = 0; i < 4; ++i)
    for (int ch = 0; ch < 3; ++ch) small[static_cast<size_t>(i) * 3 + ch] = v[i];
  const RenderDiagnostics s = diag(asRGBA(small, 4), 2, 2);
  CHECK(s.nonFinite == 0);
  CHECK(s.leZero == 3);
  CHECK(s.gtOne == 3);
  CHECK(s.clipFraction[0] == 0.0 && s.clipFraction[1] == 0.0 && s.clipFraction[2] == 0.0);

  // Known counts on the committed parity array too (hand-derived).
  size_t rp = 0;
  const std::vector<float> ramp = ramp13x5(&rp);
  const RenderDiagnostics r = diag(asRGBA(ramp, rp), 5, 13);
  CHECK(r.nonFinite == 9);
  CHECK(r.leZero == 6);
  CHECK(r.gtOne == 121);

  // Empty window: NaN fractions, zero counts.
  const RenderDiagnostics empty = imageDiagnostics(rgba.data(), 12, 0, 0, 0, 0);
  CHECK(empty.nonFinite == 0 && empty.leZero == 0 && empty.gtOne == 0);
  CHECK(std::isnan(empty.clipFraction[0]));
}

void testClipParityGoldens() {
  const char *root = getenv("ACTINIC_FIXTURE_DIR");
  CHECK(root != nullptr && *root);
  const std::string path = std::string(root) + "/diagnostics.json";
  FILE *f = std::fopen(path.c_str(), "rb");
  CHECK(f != nullptr);
  std::string text;
  char buf[4096];
  size_t got;
  while ((got = std::fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, got);
  std::fclose(f);

  const Json doc = parseJson(text);
  const Json &arrays = *doc.find("arrays");
  struct Case {
    const char *name;
    std::vector<float> (*build)(size_t *);
    int w, h;
  };
  const Case cases[] = {
      {"ramp_13x5", ramp13x5, 5, 13},
      {"clips_64x64", clips64x64, 64, 64},
      {"tiny_3x3", tiny3x3, 3, 3},
  };
  for (const Case &c : cases) {
    size_t pixels = 0;
    const std::vector<float> rgb = c.build(&pixels);
    const RenderDiagnostics d = diag(asRGBA(rgb, pixels), c.w, c.h);
    const Json &rec = *arrays.find(c.name);
    CHECK(rec.find("shape")->arr.size() == 3);
    CHECK(static_cast<int>(rec.find("shape")->arr[0].number) == c.h);
    CHECK(static_cast<int>(rec.find("shape")->arr[1].number) == c.w);
    const Json &fracs = *rec.find("clip_fractions");
    for (int ch = 0; ch < 3; ++ch) {
      const double golden = fracs.arr[ch].number;
      CHECK(bitEqual(d.clipFraction[ch], golden));
    }
  }
}

// Analyze must not change what the render produces (VAL-OFX-004): the
// diagnostics are a pure read of the buffer.
void testAnalyzeDoesNotMutate() {
  DevelopParams p;
  p.fixed = true;
  const double floors[3] = {-3.2, -3.1, -3.0};
  const double ceils[3] = {0.0, -0.06, -0.12};
  std::memcpy(p.floors, floors, sizeof floors);
  std::memcpy(p.ceils, ceils, sizeof ceils);
  p.crosstalk_profile = "Generic C41";
  p.crosstalk_strength = 0.5;

  size_t pixels = 0;
  const std::vector<float> rgb = clips64x64(&pixels);
  const std::vector<float> src = asRGBA(rgb, pixels);
  std::vector<float> out(src.size(), 0.0f);
  const PixelWindow win{0, 0, 64, 64};
  const int rowBytes = 64 * 4 * static_cast<int>(sizeof(float));
  CHECK(renderDevelopWindow(src.data(), rowBytes, out.data(), rowBytes, win, p, 1.0) == 0);
  const std::vector<float> before = out;

  const RenderDiagnostics d = imageDiagnostics(src.data(), rowBytes, 0, 0, 64, 64);
  CHECK(d.gtOne > 0); // the diagnostics really sampled the buffer

  CHECK(renderDevelopWindow(src.data(), rowBytes, out.data(), rowBytes, win, p, 1.0) == 0);
  CHECK(std::memcmp(before.data(), out.data(), out.size() * sizeof(float)) == 0);
  CHECK(std::memcmp(src.data(), asRGBA(rgb, pixels).data(), src.size() * sizeof(float)) == 0);
}

} // namespace

int main() {
  testKnownCounts();
  testClipParityGoldens();
  testAnalyzeDoesNotMutate();
  std::printf("test_diagnostics: all checks passed\n");
  return 0;
}
