// VAL-CROSS-001: feeds every generated calibration JSON through the plugin's
// real chain -- parseCalibrationV2 -> mapCalibrationToParams -> configFromParams
// -> renderDevelopWindow (the entry the OFX render action calls) -- and compares
// the rendered RGB against the NegPy normalized goldens. Also runs the
// hand-authored schema-doc JSON (a pixel at T = 10^floor_c must normalize to 0
// and T = 10^ceil_c to 1 per channel, crosstalk off, no trims) and, on demand,
// the floors/ceils mutation check (the import must fail parity when the JSON's
// bounds are swapped).
//
//   actinic_cross_check <fixtures-dir> [--report <file.json>]
//   actinic_cross_check <fixtures-dir> --expect-mutation floors-ceils
//
// Exit 0: all cases pass (or, with --expect-mutation, the mutated case fails
// parity, i.e. the mutation is caught). Exit 1 otherwise.
#include "calibration.hpp"
#include "develop.hpp"
#include "json.hpp"
#include "npz.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace actinic;

namespace {

constexpr double kAbsTol = 1e-6;
constexpr double kRelTol = 1e-6;

std::string readFile(const std::string &path) {
  std::ifstream f(path);
  if (!f) return {};
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

std::string num(double v) {
  if (std::isnan(v)) return "\"nan\"";
  if (std::isinf(v)) return v > 0 ? "\"inf\"" : "\"-inf\"";
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return buf;
}

struct StageStat {
  double maxAbs = 0.0;
  double p99 = 0.0;
  long nanMismatch = 0;
  bool pass = true;
};

// Port array vs stored golden array; the reference.py max_err rule (abs tol or
// rel tol of the larger magnitude), NaN positions must match exactly.
StageStat compareStage(const std::vector<float> &port, const NpyArray &golden) {
  StageStat s;
  size_t count = 1;
  for (size_t d : golden.shape) count *= d;
  if (golden.shape.size() != 3 || port.size() != count) {
    s.pass = false;
    s.maxAbs = std::numeric_limits<double>::infinity();
    return s;
  }
  std::vector<double> deltas;
  for (size_t i = 0; i < count; ++i) {
    const double a = port[i], b = golden.data[i];
    const bool na = std::isnan(a), nb = std::isnan(b);
    if (na && nb) continue;
    if (na != nb) {
      ++s.nanMismatch;
      continue;
    }
    const double da = std::fabs(a), db = std::fabs(b);
    double delta;
    if (std::isinf(a) || std::isinf(b))
      delta = (a == b) ? 0.0 : std::numeric_limits<double>::infinity();
    else
      delta = std::fabs(a - b);
    if (!(delta <= kAbsTol || delta / std::max(da, db) <= kRelTol)) {
      s.pass = false;
      if (delta > s.maxAbs) s.maxAbs = delta;
    } else if (delta > s.maxAbs) {
      s.maxAbs = delta;
    }
    if (std::isfinite(delta)) deltas.push_back(delta);
  }
  if (s.nanMismatch) s.pass = false;
  std::sort(deltas.begin(), deltas.end());
  if (!deltas.empty()) {
    const double idx = 0.99 * static_cast<double>(deltas.size() - 1);
    const size_t lo = static_cast<size_t>(idx);
    const size_t hi = std::min(lo + 1, deltas.size() - 1);
    const double frac = idx - static_cast<double>(lo);
    s.p99 = deltas[lo] + (deltas[hi] - deltas[lo]) * frac;
  }
  return s;
}

std::string stageJson(const char *name, const StageStat &s) {
  std::ostringstream o;
  o << "\"" << name << "\": {\"max_abs\": " << num(s.maxAbs) << ", \"p99_abs\": " << num(s.p99)
    << ", \"nan_mismatches\": " << s.nanMismatch << ", \"pass\": " << (s.pass ? "true" : "false")
    << "}";
  return o.str();
}

// One case: the JSON through parse -> params -> render vs the golden array.
// `mutateFloorsCeils` swaps the bounds arrays before parsing (mutation check).
StageStat runCase(const std::string &fixtures, const std::string &name, const NpyArray &input,
                  const NpyArray &golden, bool mutateFloorsCeils, std::string *failure) {
  const std::string path = fixtures + "/calibrations/" + name + ".json";
  std::string text = readFile(path);
  if (text.empty()) {
    *failure = "missing calibration JSON (run tools/phase2/convert_goldens.py --capture)";
    return StageStat{};
  }
  StageStat stat;
  if (mutateFloorsCeils) {
    // Swap the bounds arrays in the DOM and re-serialize: the importer must
    // fail the parity check on the swapped document.
    Json doc = parseJson(text);
    Json *bounds = nullptr;
    for (auto &kv : doc.obj)
      if (kv.first == "bounds") bounds = &kv.second;
    Json *floors = nullptr;
    Json *ceils = nullptr;
    if (bounds)
      for (auto &kv : bounds->obj) {
        if (kv.first == "floors") floors = &kv.second;
        if (kv.first == "ceils") ceils = &kv.second;
      }
    if (!floors || !ceils) {
      *failure = "mutated JSON has no floors/ceils";
      stat.pass = false;
      return stat;
    }
    std::swap(*floors, *ceils);
    text = serializeJson(doc);
  }
  try {
    const CalibrationV2 cal = parseCalibrationV2(text);
    const std::string sha = sha256Hex(text);
    const DevelopParamValues values =
        mapCalibrationToParams(cal, path, "cross-check", sha);
    const NormalizationConfig cfg = configFromParams(values.dev);
    if (!calibrationIsCalibrated(cfg)) {
      *failure = "mutated/imported config is not calibrated";
      stat.pass = false;
      stat.maxAbs = std::numeric_limits<double>::infinity();
      return stat;
    }
    const size_t h = input.shape[0], w = input.shape[1];
    std::vector<float> src(h * w * 4, 1.0f);
    for (size_t i = 0; i < h * w; ++i)
      for (int c = 0; c < 3; ++c) src[i * 4 + c] = input.data[i * 3 + c];
    std::vector<float> out(src.size(), -1.0f);
    const int st = renderDevelopWindow(src.data(), static_cast<int>(w * 4 * sizeof(float)),
                                       out.data(), static_cast<int>(w * 4 * sizeof(float)),
                                       PixelWindow{0, 0, static_cast<int>(w), static_cast<int>(h)},
                                       values.dev, 1.0);
    if (st != 0) {
      *failure = "render failed with negpy_ffi error " + std::to_string(st);
      stat.pass = false;
      return stat;
    }
    std::vector<float> rgb(h * w * 3);
    for (size_t i = 0; i < h * w; ++i)
      for (int c = 0; c < 3; ++c) rgb[i * 3 + c] = out[i * 4 + c];
    stat = compareStage(rgb, golden);
    if (!stat.pass && failure->empty()) *failure = "over tolerance";
  } catch (const CalibrationError &e) {
    *failure = std::string("calibration rejected: ") + e.what();
    stat.pass = false;
  }
  return stat;
}

// The hand-authored JSON from the schema doc text: pixels at T = 10^floor_c
// normalize to 0 and T = 10^ceil_c to 1, per channel.
bool runHandwritten(const std::string &fixtures, double *floorErr, double *ceilErr,
                    std::string *failure) {
  const std::string path = fixtures + "/schema-v2/handwritten.json";
  const std::string text = readFile(path);
  if (text.empty()) {
    *failure = "missing " + path;
    return false;
  }
  try {
    const CalibrationV2 cal = parseCalibrationV2(text);
    const DevelopParamValues values = mapCalibrationToParams(cal, path, "handwritten", sha256Hex(text));
    // Six pixels: pixel 0 carries T = 10^floor_c per channel, pixel 1 T = 10^ceil_c.
    float src[8];
    for (int c = 0; c < 3; ++c) {
      src[0 + c] = static_cast<float>(std::pow(10.0, cal.floors[c]));
      src[4 + c] = static_cast<float>(std::pow(10.0, cal.ceils[c]));
    }
    src[3] = src[7] = 1.0f; // alpha
    float out[8] = {};
    const int st = renderDevelopWindow(src, 16, out, 16, PixelWindow{0, 0, 2, 1}, values.dev, 1.0);
    if (st != 0) {
      *failure = "render failed with negpy_ffi error " + std::to_string(st);
      return false;
    }
    *floorErr = 0.0;
    *ceilErr = 0.0;
    for (int c = 0; c < 3; ++c) {
      *floorErr = std::max(*floorErr, std::fabs(static_cast<double>(out[c])));
      *ceilErr = std::max(*ceilErr, std::fabs(static_cast<double>(out[4 + c]) - 1.0));
    }
    if (*floorErr > kAbsTol || *ceilErr > kAbsTol) {
      *failure = "T=10^floor/10^ceil pixels did not normalize to 0/1";
      return false;
    }
    return true;
  } catch (const CalibrationError &e) {
    *failure = std::string("handwritten calibration rejected: ") + e.what();
    return false;
  }
}

} // namespace

int main(int argc, char **argv) {
  std::string fixtures, reportPath, mutation;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--report" && i + 1 < argc) reportPath = argv[++i];
    else if (a == "--expect-mutation" && i + 1 < argc) mutation = argv[++i];
    else if (!a.empty() && a[0] != '-') fixtures = a;
    else {
      std::fprintf(stderr,
                   "usage: actinic_cross_check <fixtures-dir> [--report <file>] "
                   "[--expect-mutation floors-ceils]\n");
      return 2;
    }
  }
  if (fixtures.empty()) {
    std::fprintf(stderr,
                 "usage: actinic_cross_check <fixtures-dir> [--report <file>] "
                 "[--expect-mutation floors-ceils]\n");
    return 2;
  }

  const Json index = [&] {
    const std::string text = readFile(fixtures + "/index.json");
    return text.empty() ? Json{} : parseJson(text);
  }();
  const Json *cases = index.find("cases");
  if (cases == nullptr || cases->type != JsonType::Object) {
    std::fprintf(stderr, "cannot read %s/index.json\n", fixtures.c_str());
    return 2;
  }
  std::map<std::string, NpyArray> goldens;
  std::string npzErr;
  if (!loadNpz(fixtures + "/goldens.npz", goldens, &npzErr)) {
    std::fprintf(stderr, "goldens.npz: %s\n", npzErr.c_str());
    return 2;
  }

  const bool mutationMode = mutation == "floors-ceils";
  std::ostringstream report;
  report << "{\n  \"tool\": \"ofx/tools/cross_check.cpp\",\n  \"fixtures\": \"" << fixtures
         << "\",\n  \"tolerance\": {\"abs\": " << num(kAbsTol) << ", \"rel\": " << num(kRelTol)
         << "},\n";
  bool allPass = true;

  if (mutationMode) {
    // Mutation check: swap floors/ceils in one generated JSON; the runner must
    // fail that case's parity (VAL-CROSS-001).
    const std::string name = "gray_ramp_64";
    const auto inputIt = goldens.find(name + "_input");
    const auto goldenIt = goldens.find(name + "_normalized");
    if (inputIt == goldens.end() || goldenIt == goldens.end()) {
      std::fprintf(stderr, "missing goldens for %s\n", name.c_str());
      return 2;
    }
    std::string failure;
    const StageStat stat = runCase(fixtures, name, inputIt->second, goldenIt->second, true, &failure);
    const bool caught = !stat.pass;
    allPass = caught;
    report << "  \"mutation\": {\"case\": \"" << name << "\", \"swap\": \"floors-ceils\", "
           << "\"caught\": " << (caught ? "true" : "false") << ", \"failure\": \""
           << failure << "\", \"max_abs\": " << num(stat.maxAbs) << "}\n}\n";
  } else {
    report << "  \"results\": {";
    bool first = true;
    for (const auto &entry : cases->obj) {
      const std::string &name = entry.first;
      const auto inputIt = goldens.find(name + "_input");
      const auto goldenIt = goldens.find(name + "_normalized");
      if (inputIt == goldens.end() || goldenIt == goldens.end()) {
        std::fprintf(stderr, "missing goldens for case %s\n", name.c_str());
        return 2;
      }
      std::string failure;
      const StageStat stat =
          runCase(fixtures, name, inputIt->second, goldenIt->second, false, &failure);
      allPass = allPass && stat.pass;
      if (!first) report << ",\n";
      first = false;
      report << "    \"" << name << "\": {" << stageJson("normalized", stat)
             << ", \"pass\": " << (stat.pass ? "true" : "false");
      if (!failure.empty()) report << ", \"failure\": \"" << failure << "\"";
      report << "}";
    }
    report << "\n  },\n";

    double floorErr = 0.0, ceilErr = 0.0;
    std::string hwFailure;
    const bool hwOk = runHandwritten(fixtures, &floorErr, &ceilErr, &hwFailure);
    allPass = allPass && hwOk;
    report << "  \"handwritten\": {\"pass\": " << (hwOk ? "true" : "false")
           << ", \"max_floor_error\": " << num(floorErr) << ", \"max_ceil_error\": " << num(ceilErr);
    if (!hwFailure.empty()) report << ", \"failure\": \"" << hwFailure << "\"";
    report << "},\n";
    report << "  \"cases\": " << cases->obj.size() << ",\n  \"pass\": "
           << (allPass ? "true" : "false") << "\n}\n";
  }

  const std::string out = report.str();
  std::cout << out;
  if (!reportPath.empty()) {
    std::ofstream f(reportPath);
    f << out;
    if (!f) {
      std::fprintf(stderr, "cannot write %s\n", reportPath.c_str());
      return 2;
    }
  }
  return allPass ? 0 : 1;
}
