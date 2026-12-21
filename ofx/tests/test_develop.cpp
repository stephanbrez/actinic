// VAL-OFX-002/003, VAL-CAL-002: the pure param mapping and config building, the
// uncalibrated pass-through (every trigger, bit-exact), FFI-error surfacing,
// the render log payload fields, and one golden case through the full
// parse -> params -> render chain the OFX actions use.
#include "calibration.hpp"
#include "develop.hpp"
#include "develop_params.hpp"
#include "json.hpp"
#include "negpy_ffi.h"
#include "npz.hpp"
#include "render_core.hpp"
#include "test_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <vector>

using namespace actinic;

namespace {

std::string fixtureDir() {
  const char *root = getenv("ACTINIC_FIXTURE_DIR");
  CHECK(root != nullptr && *root);
  return root;
}

CalibrationV2 fullCalibration() {
  return parseCalibrationV2(
      "{\"schema_version\":2,\"process_mode\":\"B&W Negative\","
      "\"bounds\":{\"floors\":[-3.2,-3.1,-3.0],\"ceils\":[0.0,-0.06,-0.12],"
      "\"manual_dmax\":[-3.4,-3.3,-3.2],\"manual_dmin\":[0.02,-0.04,-0.08]},"
      "\"white_point_offset\":-0.05,\"black_point_offset\":0.04,"
      "\"white_point_trim\":[0.03,0.0,-0.02],\"black_point_trim\":[0.0,0.02,0.0],"
      "\"crosstalk\":{\"profile\":\"Kodak Ektar 100 (approx)\",\"strength\":0.6},"
      "\"metrics\":{\"pre_trim_floors\":[-3.2,-3.1,-3.0],"
      "\"pre_trim_ceils\":[0.0,-0.06,-0.12],\"anchor\":[-1.1,-1.0,-0.9],"
      "\"textural_range\":[0.9,2.4],\"neutral_axis\":[[-1.0,-1.05],[-2.0,-2.1],null,0.75]},"
      "\"provenance\":{\"source\":\"test\",\"scanner\":\"coolscan\"}}");
}

void testMapping() {
  const DevelopParamValues v =
      mapCalibrationToParams(fullCalibration(), "/scans/roll1.json", "2026-12-21T10:00:00Z",
                             "abcd1234ef567890");
  CHECK(v.dev.fixed); // Import always lands in Fixed mode
  CHECK(v.dev.process_mode == ProcessMode::BW);
  CHECK(v.dev.floors[0] == -3.2 && v.dev.ceils[2] == -0.12);
  CHECK(v.dev.manual_dmax_enable && v.dev.manual_dmax[1] == -3.3);
  CHECK(v.dev.manual_dmin_enable && v.dev.manual_dmin[0] == 0.02);
  CHECK(v.dev.white_point_offset == -0.05 && v.dev.black_point_offset == 0.04);
  CHECK(v.dev.white_point_trim[0] == 0.03 && v.dev.black_point_trim[1] == 0.02);
  CHECK(v.dev.crosstalk_profile == "Kodak Ektar 100 (approx)");
  CHECK(v.dev.crosstalk_strength == 0.6);
  CHECK(v.prov_source_path == "/scans/roll1.json");
  CHECK(v.prov_schema_version == "2");
  CHECK(v.prov_import_time == "2026-12-21T10:00:00Z");
  CHECK(v.prov_content_sha256 == "abcd1234ef567890");
  CHECK(v.prov_meta.find("coolscan") != std::string::npos);
  CHECK(v.carried_metrics.find("pre_trim_floors") != std::string::npos);
  CHECK(v.carried_metrics.find("neutral_axis") != std::string::npos);
  // Carried metrics persist even though Phase 2 math never reads them.
  CHECK(v.carried_metrics.find("anchor") != std::string::npos);

  const DevelopParamValues minimal = mapCalibrationToParams(
      parseCalibrationV2("{\"schema_version\":2,\"process_mode\":\"Color Negative\",\"bounds\":"
                         "{\"floors\":[-1,-2,-3],\"ceils\":[0,0,0]}}"),
      "x.json", "t", "sha");
  CHECK(minimal.prov_meta.empty()); // absent provenance stays empty
  CHECK(minimal.carried_metrics.empty());
  CHECK(minimal.dev.crosstalk_profile == "Generic C41");
  CHECK(minimal.dev.crosstalk_strength == 0.0);
}

void testConfigFromParams() {
  DevelopParams p;
  p.fixed = true;
  const double floors[3] = {-3.2, -3.1, -3.0};
  const double ceils[3] = {0.0, -0.06, -0.12};
  std::memcpy(p.floors, floors, sizeof floors);
  std::memcpy(p.ceils, ceils, sizeof ceils);

  const NormalizationConfig base = configFromParams(p);
  for (int c = 0; c < 3; ++c) {
    CHECK(base.local_floors[c] == floors[c]);
    CHECK(base.local_ceils[c] == ceils[c]);
  }
  CHECK(!base.has_crosstalk_matrix && base.crosstalk_strength == 0.0);
  CHECK(base.crosstalk_process == "Color Negative");

  // Generic C41 resolves to DEFAULT_CROSSTALK_MATRIX with process Color Negative.
  p.crosstalk_profile = "Generic C41";
  p.crosstalk_strength = 0.5;
  const NormalizationConfig generic = configFromParams(p);
  CHECK(generic.has_crosstalk_matrix);
  CHECK(generic.crosstalk_matrix[0] == 1.0 && generic.crosstalk_matrix[1] == -0.05);
  CHECK(generic.crosstalk_process == "Color Negative");

  // A stock profile bakes its own matrix + process.
  p.crosstalk_profile = "Kodak Ektar 100 (approx)";
  const NormalizationConfig ektar = configFromParams(p);
  CHECK(ektar.has_crosstalk_matrix && ektar.crosstalk_process == "Color Negative");

  // None and unknown names leave the unmix off regardless of strength.
  p.crosstalk_profile = "None";
  CHECK(!configFromParams(p).has_crosstalk_matrix);
  p.crosstalk_profile = "";
  CHECK(!configFromParams(p).has_crosstalk_matrix);
  p.crosstalk_profile = "Not a profile";
  CHECK(!configFromParams(p).has_crosstalk_matrix);

  // Manual enables + trims land in the config.
  p.crosstalk_profile = "None";
  p.manual_dmax_enable = true;
  p.manual_dmin_enable = true;
  const double dmax[3] = {-3.4, -3.3, -3.2};
  const double dmin[3] = {0.02, -0.04, -0.08};
  std::memcpy(p.manual_dmax, dmax, sizeof dmax);
  std::memcpy(p.manual_dmin, dmin, sizeof dmin);
  p.white_point_offset = -0.05;
  p.black_point_offset = 0.04;
  p.white_point_trim[0] = 0.03;
  p.black_point_trim[1] = 0.02;
  const ResolvedBounds b = resolveBounds(configFromParams(p));
  CHECK(b.pre_floors[0] == -3.4 && b.pre_ceils[1] == -0.04);
  CHECK(b.floors[0] == -3.4 + (-0.05 + 0.03));
  CHECK(b.ceils[1] == -0.04 + (0.04 + 0.02));
}

void testStatusAndSpanWarning() {
  DevelopParams p;
  CHECK(developStatus(p) ==
        "Uncalibrated: calibration mode is Uncalibrated; render passes the source through");
  p.fixed = true; // all-zero floors
  CHECK(developStatus(p) ==
        "Uncalibrated: all-zero floors (NegPy's uninitialized sentinel); render passes the "
        "source through");
  p.floors[0] = std::nan("");
  CHECK(developStatus(p) == "Uncalibrated: non-finite bounds; render passes the source through");
  const double floors[3] = {-3.2, -3.1, -3.0};
  const double ceils[3] = {0.0, -0.06, -0.12};
  std::memcpy(p.floors, floors, sizeof floors);
  std::memcpy(p.ceils, ceils, sizeof ceils);
  p.ceils[0] = -3.2; // degenerate span channel 0 (f32 span 0)
  const std::string warn = developSpanWarning(p);
  CHECK(warn.find("degenerate bounds span") != std::string::npos);
  CHECK(warn.find("channel(s) R") != std::string::npos);
  CHECK(warn.find(", G") == std::string::npos);
  CHECK(developStatus(p).find("Calibrated: Fixed, Color Negative") != std::string::npos);
  p.ceils[0] = 0.0;
  CHECK(developSpanWarning(p).empty());
}

// ---------- uncalibrated pass-through: exact for every trigger ----------

std::vector<float> makeImage(int w, int h) {
  std::vector<float> img(static_cast<size_t>(w) * h * 4);
  for (size_t i = 0; i < img.size(); i += 4) {
    const float vals[4] = {0.0f, -0.0f, std::nanf(""),
                           static_cast<float>(static_cast<int>(i) % 7) / 4.0f - 0.5f};
    for (int c = 0; c < 3; ++c) img[i + c] = vals[c];
    img[i + 3] = 0.25f + static_cast<float>(i) / (4.0f * img.size());
  }
  img[0] = std::numeric_limits<float>::infinity();
  img[6] = -std::numeric_limits<float>::infinity();
  return img;
}

void checkPassThrough(const DevelopParams &p) {
  const std::vector<float> img = makeImage(9, 5);
  std::vector<float> out(img.size(), 123.456f);
  const PixelWindow win{0, 0, 9, 5};
  const int st = renderDevelopWindow(img.data(), 9 * 4 * static_cast<int>(sizeof(float)),
                                     out.data(), 9 * 4 * static_cast<int>(sizeof(float)), win, p,
                                     1.0);
  CHECK(st == 0);
  CHECK(std::memcmp(img.data(), out.data(), img.size() * sizeof(float)) == 0);
}

void testUncalibratedIdentity() {
  DevelopParams p;
  checkPassThrough(p); // mode Uncalibrated
  p.fixed = true;      // Fixed with all-zero floors
  checkPassThrough(p);
  p.floors[1] = std::nan("");
  checkPassThrough(p); // non-finite floor
  p.floors[1] = -3.1;
  p.ceils[2] = std::numeric_limits<float>::infinity();
  checkPassThrough(p); // non-finite ceil
  p.ceils[2] = -0.12;
  p.manual_dmax_enable = true;
  p.manual_dmax[0] = std::nan("");
  checkPassThrough(p); // non-finite manual Dmax
  p.manual_dmax[0] = -3.4;
  p.manual_dmin_enable = true;
  p.manual_dmin[1] = std::nan("");
  checkPassThrough(p); // non-finite manual Dmin
}

void testFfiErrorSurfacing() {
  // Error injection at the FFI boundary: the seam reports the error code and
  // never writes the destination (failed render, no garbage pixels).
  DevelopParams p;
  p.fixed = true;
  const double floors[3] = {-3.2, -3.1, -3.0};
  const double ceils[3] = {0.0, -0.06, -0.12};
  std::memcpy(p.floors, floors, sizeof floors);
  std::memcpy(p.ceils, ceils, sizeof ceils);
  p.crosstalk_profile = "Generic C41";
  p.crosstalk_strength = 0.5;

  const std::vector<float> img = makeImage(4, 3);
  std::vector<float> out(img.size(), 7.0f);
  const PixelWindow win{0, 0, 4, 3};
  const int rowBytes = 4 * 4 * static_cast<int>(sizeof(float));
  CHECK(renderDevelopWindow(nullptr, rowBytes, out.data(), rowBytes, win, p, 1.0) ==
        NEGPY_ERR_NULL_PTR);
  CHECK(renderDevelopWindow(img.data(), rowBytes, nullptr, rowBytes, win, p, 1.0) ==
        NEGPY_ERR_NULL_PTR);
  CHECK(std::memcmp(out.data(), std::vector<float>(out.size(), 7.0f).data(),
                    out.size() * sizeof(float)) == 0);
}

void testRenderLogPayload() {
  DevelopParams p;
  p.fixed = true;
  const double floors[3] = {-3.2, -3.1, -3.0};
  std::memcpy(p.floors, floors, sizeof floors);
  const std::string payload = developRenderLogPayload(p, "1", "abc123", PixelWindow{0, 0, 640, 512},
                                                      PixelWindow{0, 0, 640, 512}, 2.0, 2.0);
  const Json j = parseJson("{" + payload + "}");
  CHECK(j.find("paramSchema")->str == "1");
  CHECK(j.find("provSha256")->str == "abc123");
  const Json &win = *j.find("window");
  CHECK(win.arr[0].number == 0 && win.arr[2].number == 640 && win.arr[3].number == 512);
  const Json &scale = *j.find("scale");
  CHECK(scale.arr[0].number == 2.0 && scale.arr[1].number == 2.0);
  CHECK(j.find("calibrated")->boolean);
  // No provenance -> the literal "none".
  CHECK(parseJson("{" + developRenderLogPayload(p, "1", "", PixelWindow{0, 0, 1, 1},
                                                PixelWindow{0, 0, 1, 1}, 1.0, 1.0) + "}")
            .find("provSha256")
            ->str == "none");
}

void testCrosstalkChoices() {
  const std::vector<std::string> choices = crosstalkProfileChoices();
  CHECK(choices.size() >= 24); // None + Generic C41 + 22 bundled TOML profiles
  CHECK(choices[0] == "None");
  CHECK(choices[1] == "Generic C41");
  CHECK(crosstalkProfileIndex("None") == 0);
  CHECK(crosstalkProfileIndex("Generic C41") == 1);
  CHECK(crosstalkProfileIndex("nope") == -1);
}

// One golden case through the full chain: calibration JSON -> params -> render.
void testGoldenCaseThroughParams() {
  const std::string dir = fixtureDir();
  const LoadedCalibrationV2 loaded = loadCalibrationFileDetailedV2(dir + "/calibrations/gray_ramp_64.json");
  const DevelopParamValues values =
      mapCalibrationToParams(loaded.cal, dir + "/calibrations/gray_ramp_64.json", "test", "sha");
  std::map<std::string, NpyArray> goldens;
  std::string err;
  CHECK(loadNpz(dir + "/goldens.npz", goldens, &err));
  const NpyArray &input = goldens.at("gray_ramp_64_input");
  const NpyArray &golden = goldens.at("gray_ramp_64_normalized");
  CHECK(input.shape.size() == 3 && input.shape[2] == 3);
  const size_t h = input.shape[0], w = input.shape[1];
  std::vector<float> src(static_cast<size_t>(h) * w * 4, 1.0f);
  for (size_t i = 0; i < h * w; ++i) {
    src[i * 4 + 0] = input.data[i * 3 + 0];
    src[i * 4 + 1] = input.data[i * 3 + 1];
    src[i * 4 + 2] = input.data[i * 3 + 2];
  }
  std::vector<float> out(src.size(), -42.0f);
  const int st = renderDevelopWindow(src.data(), static_cast<int>(w * 4 * sizeof(float)),
                                     out.data(), static_cast<int>(w * 4 * sizeof(float)),
                                     PixelWindow{0, 0, static_cast<int>(w), static_cast<int>(h)},
                                     values.dev, 1.0);
  CHECK(st == 0);
  double worst = 0.0;
  for (size_t i = 0; i < h * w * 3; ++i) {
    const double delta = std::fabs(static_cast<double>(out[i / 3 * 4 + i % 3]) -
                                   static_cast<double>(golden.data[i]));
    worst = std::max(worst, delta);
  }
  CHECK(worst <= 1e-6);
}

} // namespace

int main() {
  testMapping();
  testConfigFromParams();
  testStatusAndSpanWarning();
  testUncalibratedIdentity();
  testFfiErrorSurfacing();
  testRenderLogPayload();
  testCrosstalkChoices();
  testGoldenCaseThroughParams();
  std::printf("test_develop: all checks passed\n");
  return 0;
}
