// Differential runner for the Phase 2 C++ port (VAL-PORT-001/003/004/005).
//
// Loads the stored NegPy goldens (fixtures/phase2/goldens.npz + index.json,
// captured by tools/phase2/reference.py from the pinned NegPy) and compares the
// C++ port's per-stage outputs, resolved bounds and effective crosstalk matrix
// against them. It never compares port values against other port values: every
// expectation comes from the stored golden files.
//
//   actinic_port_diff <fixtures-dir> [--report <file.json>]
//   actinic_port_diff --matrix-sweep     (port side of tools/phase2/matrix_sweep.py)
//
// Exit 0 = all cases pass; 1 = any failure. The JSON report goes to stdout and,
// with --report, to a file.
#include "json.hpp"
#include "normalize.hpp"

#include "crosstalk_table.gen.h"
#include "npz.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace actinic;

namespace {

constexpr double kAbsTol = 1e-6;
constexpr double kRelTol = 1e-6;
constexpr double kBoundsTol = 1e-7; // VAL-PORT-003: exact or <= 1e-7 abs
constexpr double kMatrixTol = 1e-12; // VAL-PORT-004: f64 resolve

std::string num(double v) {
  if (std::isnan(v)) return "\"nan\"";
  if (std::isinf(v)) return v > 0 ? "\"inf\"" : "\"-inf\"";
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return buf;
}

const Json *field(const Json &obj, const char *key) { return obj.find(key); }

// Bit equality for report rows: NaN positions must match exactly.
bool bitEqualF(float a, float b) {
  if (std::isnan(a) && std::isnan(b)) return true;
  return std::memcmp(&a, &b, sizeof(float)) == 0;
}

bool triple(const Json &j, double out[3]) {
  if (j.type != JsonType::Array || j.arr.size() != 3) return false;
  for (int c = 0; c < 3; ++c)
    if (!j.arr[c].isNumber()) return false;
  for (int c = 0; c < 3; ++c) out[c] = j.arr[c].number;
  return true;
}

bool nine(const Json &j, double out[9]) {
  if (j.type != JsonType::Array || j.arr.size() != 9) return false;
  for (int i = 0; i < 9; ++i)
    if (!j.arr[i].isNumber()) return false;
  for (int i = 0; i < 9; ++i) out[i] = j.arr[i].number;
  return true;
}

// Builds the port config from the stored NegPy ProcessConfig JSON; fails on any
// field the port does not model that would change the render.
bool buildConfig(const Json &cfg, NormalizationConfig &out, std::string &err) {
  const Json *v = field(cfg, "local_floors");
  if (!v || !triple(*v, out.local_floors)) return (err = "local_floors"), false;
  v = field(cfg, "local_ceils");
  if (!v || !triple(*v, out.local_ceils)) return (err = "local_ceils"), false;
  if ((v = field(cfg, "manual_dmax")) && v->type != JsonType::Null) {
    if (!triple(*v, out.manual_dmax)) return (err = "manual_dmax"), false;
    out.has_manual_dmax = true;
  }
  if ((v = field(cfg, "manual_dmin")) && v->type != JsonType::Null) {
    if (!triple(*v, out.manual_dmin)) return (err = "manual_dmin"), false;
    out.has_manual_dmin = true;
  }
  struct Pair {
    const char *key;
    double *dst;
  };
  const Pair scalars[] = {
      {"white_point_offset", &out.white_point_offset},
      {"black_point_offset", &out.black_point_offset},
  };
  for (const auto &p : scalars) {
    v = field(cfg, p.key);
    if (!v || !v->isNumber()) return (err = p.key), false;
    *p.dst = v->number;
  }
  const Pair trims[] = {
      {"white_point_trim_red", &out.white_point_trim[0]},
      {"white_point_trim_green", &out.white_point_trim[1]},
      {"white_point_trim_blue", &out.white_point_trim[2]},
      {"black_point_trim_red", &out.black_point_trim[0]},
      {"black_point_trim_green", &out.black_point_trim[1]},
      {"black_point_trim_blue", &out.black_point_trim[2]},
  };
  for (const auto &p : trims) {
    v = field(cfg, p.key);
    if (!v || !v->isNumber()) return (err = p.key), false;
    *p.dst = v->number;
  }
  v = field(cfg, "crosstalk_strength");
  if (!v || !v->isNumber()) return (err = "crosstalk_strength"), false;
  out.crosstalk_strength = v->number;
  if ((v = field(cfg, "crosstalk_matrix")) && v->type != JsonType::Null) {
    if (!nine(*v, out.crosstalk_matrix)) return (err = "crosstalk_matrix"), false;
    out.has_crosstalk_matrix = true;
  }
  v = field(cfg, "crosstalk_process");
  if (!v || v->type != JsonType::String) return (err = "crosstalk_process"), false;
  out.crosstalk_process = v->str;
  v = field(cfg, "process_mode");
  if (!v || v->type != JsonType::String) return (err = "process_mode"), false;
  out.process_mode = processModeFromConfigValue(v->str);

  // Guard the not-ported ProcessConfig fields that would change the render
  // (locked/roll-average bounds mixing is a Phase 4 non-goal).
  const char *unmodeled[] = {"use_luma_average", "use_color_average"};
  for (const char *k : unmodeled) {
    v = field(cfg, k);
    if (!v) return (err = std::string("missing ") + k), false;
    if (v->type == JsonType::Bool ? v->boolean : v->number != 0.0)
      return (err = std::string("unmodeled config field ") + k), false;
  }
  const char *locked[] = {"locked_floors", "locked_ceils"};
  double zeros[3];
  for (const char *k : locked) {
    v = field(cfg, k);
    if (!v || !triple(*v, zeros)) return (err = k), false;
    if (zeros[0] != 0.0 || zeros[1] != 0.0 || zeros[2] != 0.0)
      return (err = std::string("unmodeled config field ") + k), false;
  }
  return true;
}

struct StageStat {
  double maxAbs = 0.0;
  double p99 = 0.0;
  long nanMismatch = 0;
  bool pass = true;
  std::string fail; // first failure reason, empty when pass
};

// Port array vs stored golden array. NaN positions must match exactly; a delta
// passes when <= abs tol or <= rel tol of the larger magnitude (the
// reference.py max_err rule). p99 is over the finite deltas.
StageStat compareStage(const std::vector<float> &port, const NpyArray &golden) {
  StageStat s;
  size_t count = 1;
  for (size_t d : golden.shape) count *= d;
  if (golden.shape.size() != 3 || port.size() != count) {
    s.pass = false;
    s.fail = "shape/length mismatch";
    s.maxAbs = std::numeric_limits<double>::infinity();
    return s;
  }
  std::vector<double> deltas;
  deltas.reserve(count);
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
    if (!(delta <= kAbsTol ||
          delta / std::max(da, db) <= kRelTol)) { // max(|a|,|b|) >= 1e-300 here: finite
      s.pass = false;
      if (delta > s.maxAbs) s.maxAbs = delta;
    } else if (delta > s.maxAbs) {
      s.maxAbs = delta;
    }
    if (std::isfinite(delta)) deltas.push_back(delta);
  }
  if (s.nanMismatch) {
    s.pass = false;
    s.fail = "NaN position mismatch";
  }
  std::sort(deltas.begin(), deltas.end());
  if (!deltas.empty()) {
    const double idx = 0.99 * static_cast<double>(deltas.size() - 1);
    const size_t lo = static_cast<size_t>(idx);
    const size_t hi = std::min(lo + 1, deltas.size() - 1);
    const double frac = idx - static_cast<double>(lo);
    s.p99 = deltas[lo] + (deltas[hi] - deltas[lo]) * frac;
  }
  if (!s.pass && s.fail.empty()) s.fail = "over tolerance";
  return s;
}

double maxAbsTriple(const double port[3], const Json &golden, bool &ok) {
  ok = golden.type == JsonType::Array && golden.arr.size() == 3;
  if (!ok) return std::numeric_limits<double>::infinity();
  double worst = 0.0;
  for (int c = 0; c < 3; ++c) {
    if (!golden.arr[c].isNumber()) {
      ok = false;
      return std::numeric_limits<double>::infinity();
    }
    worst = std::max(worst, std::fabs(port[c] - golden.arr[c].number));
  }
  return worst;
}

std::string stageJson(const char *name, const StageStat &s) {
  std::ostringstream o;
  o << "\"" << name << "\": {\"max_abs\": " << num(s.maxAbs)
    << ", \"p99_abs\": " << num(s.p99) << ", \"nan_mismatches\": " << s.nanMismatch
    << ", \"pass\": " << (s.pass ? "true" : "false") << "}";
  return o.str();
}

void matrixSweep() {
  // Port side of tools/phase2/matrix_sweep.py: resolve the effective crosstalk
  // matrix for every bundled profile x process mode x strength from the
  // compiled table, exactly as the render path does.
  const double strengths[] = {0.0, 0.25, 0.5, 1.0}; // 1.0 = NegPy's slider max (sensor.py:119-120)
  const ProcessMode modes[] = {ProcessMode::C41, ProcessMode::BW};
  std::ostringstream o;
  o << "{\"sweep\": {";
  bool first = true;
  for (const auto &p : kCrosstalkProfiles) {
    NormalizationConfig cfg;
    for (int i = 0; i < 9; ++i) cfg.crosstalk_matrix[i] = p.matrix[i];
    cfg.has_crosstalk_matrix = true;
    cfg.crosstalk_process = p.process;
    for (ProcessMode mode : modes) {
      cfg.process_mode = mode;
      for (double s : strengths) {
        cfg.crosstalk_strength = s;
        const auto m = resolveCrosstalkMatrixF64(cfg);
        if (!first) o << ", ";
        first = false;
        o << "\"" << p.name << "|" << processModeDisplay(mode) << "|" << num(s)
          << "\": ";
        if (!m) {
          o << "null";
        } else {
          o << "[";
          for (int i = 0; i < 9; ++i) o << (i ? ", " : "") << num((*m)[i]);
          o << "]";
        }
      }
    }
  }
  // The built-in "Generic C41": no baked matrix -> DEFAULT_CROSSTALK_MATRIX
  // (crosstalk.py:212-219, models.py:138).
  NormalizationConfig cfg;
  cfg.crosstalk_process = "Color Negative";
  for (ProcessMode mode : modes) {
    cfg.process_mode = mode;
    for (double s : strengths) {
      cfg.crosstalk_strength = s;
      const auto m = resolveCrosstalkMatrixF64(cfg);
      if (!first) o << ", ";
      first = false;
      o << "\"" << kCrosstalkDefaultName << "|" << processModeDisplay(mode) << "|"
        << num(s) << "\": ";
      if (!m) {
        o << "null";
      } else {
        o << "[";
        for (int i = 0; i < 9; ++i) o << (i ? ", " : "") << num((*m)[i]);
        o << "]";
      }
    }
  }
  o << "}}\n";
  std::cout << o.str();
}

} // namespace

int main(int argc, char **argv) {
  std::string fixtures, reportPath;
  bool sweep = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--matrix-sweep") sweep = true;
    else if (a == "--report" && i + 1 < argc) reportPath = argv[++i];
    else if (!a.empty() && a[0] != '-') fixtures = a;
    else { std::fprintf(stderr, "usage: port_diff <fixtures-dir> [--report <file>] | --matrix-sweep\n"); return 2; }
  }
  if (sweep) {
    matrixSweep();
    return 0;
  }
  if (fixtures.empty()) {
    std::fprintf(stderr, "usage: port_diff <fixtures-dir> [--report <file>] | --matrix-sweep\n");
    return 2;
  }

  const std::string indexPath = fixtures + "/index.json";
  const std::string npzPath = fixtures + "/goldens.npz";
  std::string text;
  {
    std::ifstream f(indexPath);
    if (!f) {
      std::fprintf(stderr, "cannot open %s\n", indexPath.c_str());
      return 2;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    text = ss.str();
  }
  Json index;
  try {
    index = parseJson(text);
  } catch (const JsonError &e) {
    std::fprintf(stderr, "index.json: %s\n", e.what());
    return 2;
  }
  // Members are materialized per case below: the real-scan goldens hold ~800 MB
  // per array, so the archive can never be loaded wholesale.
  NpzReader goldens;
  std::string npzErr;
  if (!goldens.open(npzPath, &npzErr)) {
    std::fprintf(stderr, "goldens.npz: %s\n", npzErr.c_str());
    return 2;
  }

  const Json *cases = field(index, "cases");
  const Json *commit = field(index, "negpy_commit");
  if (!cases || cases->type != JsonType::Object || !commit) {
    std::fprintf(stderr, "index.json: missing cases/negpy_commit\n");
    return 2;
  }

  std::ostringstream report;
  report << "{\n  \"tool\": \"ofx/tools/port_diff.cpp\",\n  \"fixtures\": \""
         << fixtures << "\",\n  \"negpy_commit\": \"" << commit->str
         << "\",\n  \"tolerance\": {\"abs\": " << num(kAbsTol) << ", \"rel\": " << num(kRelTol)
         << "},\n  \"bounds_tolerance_abs\": " << num(kBoundsTol)
         << ",\n  \"matrix_tolerance_abs\": " << num(kMatrixTol) << ",\n";
  report << "  \"golden_index_count\": " << cases->obj.size() << ",\n";

  size_t caseCount = 0;
  bool allPass = true;
  std::string failures;
  report << "  \"results\": {";
  bool firstCase = true;
  for (const auto &entry : cases->obj) {
    const std::string &name = entry.first;
    const Json &rec = entry.second;
    ++caseCount;
    std::string caseFail;
    std::ostringstream body;

    NormalizationConfig cfg;
    const Json *cfgJson = field(rec, "config");
    if (!cfgJson || cfgJson->type != JsonType::Object) {
      caseFail = "missing config";
    } else {
      std::string err;
      if (!buildConfig(*cfgJson, cfg, err)) caseFail = "config: " + err;
    }
    if (caseFail.empty() && !calibrationIsCalibrated(cfg))
      caseFail = "config is not calibrated (all-zero floors or non-finite bounds)";

    StageStat openStat, unmixStat, normStat;
    double preF = 0, preC = 0, finF = 0, finC = 0;
    bool boundsPass = true;
    bool matrixPass = true;
    double matrixMax = 0.0;
    bool matrixResolved = false;
    bool matrixGoldenPresent = false;

    std::vector<float> openLog, unmixed, normalized;
    // This case's golden members; freed when the case ends.
    std::map<std::string, NpyArray> caseGoldens;
    if (caseFail.empty()) {
      // Stage chain on the golden input, exactly as normalizeRGBA assembles it.
      const NpyArray *input = nullptr;
      const NpyArray *gOpen = nullptr;
      const NpyArray *gUnmixed = nullptr;
      const NpyArray *gNorm = nullptr;
      for (const char *k : {"input", "open_log", "unmixed_log", "normalized"}) {
        const std::string key = name + "_" + k;
        NpyArray &arr = caseGoldens[key];
        if (!goldens.read(key, arr, &npzErr)) {
          caseFail = std::string("golden array ") + k + ": " + npzErr;
          break;
        }
        const NpyArray **slot = k == std::string("input")           ? &input
                                : k == std::string("open_log")      ? &gOpen
                                : k == std::string("unmixed_log")   ? &gUnmixed
                                                                    : &gNorm;
        *slot = &arr;
      }
      if (caseFail.empty()) {
        size_t n = 1;
        for (size_t d : input->shape) n *= d;
        if (input->shape.size() != 3 || n % 3 != 0) {
          caseFail = "input is not an HxWx3 array";
        } else {
          const size_t n3 = n;
          openLog.resize(n3);
          unmixed.resize(n3);
          normalized.resize(n3);
          const NormParams p = makeNormParams(cfg);
          const int st =
              normalizeStages(input->data.data(), n3, p, openLog.data(), unmixed.data(),
                              normalized.data());
          if (st != 0) {
            caseFail = "stage kernel failed with negpy_ffi error " + std::to_string(st);
          } else {
            openStat = compareStage(openLog, *gOpen);
            // The identity path (effective matrix None) leaves the open-log
            // values in place, like unmix_log_image returning its input
            // (normalization.py:209-210).
            const std::vector<float> &portUnmixed = p.unmix ? unmixed : openLog;
            unmixStat = compareStage(portUnmixed, *gUnmixed);
            normStat = compareStage(normalized, *gNorm);
            if (!openStat.pass || !unmixStat.pass || !normStat.pass)
              caseFail = "stage mismatch";
          }
        }
      }
    }

    if (caseFail.empty()) {
      const ResolvedBounds b = resolveBounds(cfg);
      const Json *jf = field(rec, "pre_trim_floors");
      const Json *jc = field(rec, "pre_trim_ceils");
      const Json *jf2 = field(rec, "final_floors");
      const Json *jc2 = field(rec, "final_ceils");
      bool ok = false;
      preF = maxAbsTriple(b.pre_floors, jf ? *jf : Json{}, ok);
      boundsPass = boundsPass && ok && preF <= kBoundsTol;
      preC = maxAbsTriple(b.pre_ceils, jc ? *jc : Json{}, ok);
      boundsPass = boundsPass && ok && preC <= kBoundsTol;
      finF = maxAbsTriple(b.floors, jf2 ? *jf2 : Json{}, ok);
      boundsPass = boundsPass && ok && finF <= kBoundsTol;
      finC = maxAbsTriple(b.ceils, jc2 ? *jc2 : Json{}, ok);
      boundsPass = boundsPass && ok && finC <= kBoundsTol;
      if (!boundsPass) caseFail = "bounds mismatch";

      // Effective crosstalk matrix: null golden -> identity expected; otherwise
      // a 3x3 nested array compared to the f64 resolve (<= 1e-12).
      const Json *gm = field(rec, "effective_crosstalk_matrix");
      const auto port = resolveCrosstalkMatrixF64(cfg);
      matrixResolved = port.has_value();
      if (!gm) {
        caseFail = "missing effective_crosstalk_matrix";
      } else if (gm->type == JsonType::Null) {
        matrixGoldenPresent = false;
        matrixPass = !port.has_value();
        matrixMax = 0.0;
      } else if (gm->type == JsonType::Array && gm->arr.size() == 3) {
        matrixGoldenPresent = true;
        double worst = 0.0;
        bool okm = port.has_value();
        for (int r = 0; r < 3 && okm; ++r) {
          const Json &row = gm->arr[r];
          if (row.type != JsonType::Array || row.arr.size() != 3) {
            okm = false;
            break;
          }
          for (int c = 0; c < 3; ++c) {
            if (!row.arr[c].isNumber()) {
              okm = false;
              break;
            }
            worst = std::max(worst, std::fabs((*port)[static_cast<size_t>(r) * 3 + c] -
                                              row.arr[c].number));
          }
        }
        matrixMax = worst;
        matrixPass = okm && worst <= kMatrixTol;
      } else {
        caseFail = "malformed effective_crosstalk_matrix";
      }
      if (!matrixPass && caseFail.empty()) caseFail = "matrix mismatch";
    }

    const bool pass = caseFail.empty();
    allPass = allPass && pass;
    if (!pass) failures += std::string(failures.empty() ? "" : ", ") + "\"" + name + "\"";

    body << "    \"" << name << "\": {\n"
         << "      \"stages\": {" << stageJson("open_log", openStat) << ", "
         << stageJson("unmixed_log", unmixStat) << ", " << stageJson("normalized", normStat)
         << "},\n";
    // VAL-PORT-005: the edge-value case, singled out per input value (the first
    // 12 pixels of edge_values carry the special inputs, one per pixel,
    // tools/phase2/reference.py _build_cases).
    if (name == "edge_values" && caseFail.empty()) {
      body << "      \"edge_values\": [\n";
      for (int px = 0; px < 12; ++px) {
        const float v = caseGoldens.at("edge_values_input").data[static_cast<size_t>(px) * 3];
        const float go = caseGoldens.at("edge_values_open_log").data[static_cast<size_t>(px) * 3];
        const float po = openLog[static_cast<size_t>(px) * 3];
        const float gn = caseGoldens.at("edge_values_normalized").data[static_cast<size_t>(px) * 3];
        const float pn = normalized[static_cast<size_t>(px) * 3];
        const bool ok = bitEqualF(po, go) && bitEqualF(pn, gn);
        body << "        {\"pixel\": " << px << ", \"input\": " << num(v)
             << ", \"golden_open_log\": " << num(go) << ", \"port_open_log\": " << num(po)
             << ", \"golden_normalized\": " << num(gn) << ", \"port_normalized\": " << num(pn)
             << ", \"pass\": " << (ok ? "true" : "false") << "}"
             << (px == 11 ? "\n" : ",\n");
      }
      body << "      ],\n";
    }
    body << "      \"bounds\": {"
         << "\"pre_floors_max_abs\": " << num(preF) << ", \"pre_ceils_max_abs\": " << num(preC)
         << ", \"final_floors_max_abs\": " << num(finF) << ", \"final_ceils_max_abs\": " << num(finC)
         << ", \"tolerance_abs\": " << num(kBoundsTol)
         << ", \"pass\": " << (boundsPass ? "true" : "false") << "},\n"
         << "      \"matrix\": {\"golden_present\": "
         << (matrixGoldenPresent ? "true" : "false")
         << ", \"resolved\": " << (matrixResolved ? "true" : "false")
         << ", \"max_abs\": " << num(matrixMax)
         << ", \"tolerance_abs\": " << num(kMatrixTol)
         << ", \"pass\": " << (matrixPass ? "true" : "false") << "},\n"
         << "      \"pass\": " << (pass ? "true" : "false") << "}";
    if (!caseFail.empty()) body << ",\n      \"failure\": \"" << caseFail << "\"";
    report << (firstCase ? "\n" : ",\n") << body.str();
    firstCase = false;
  }

  report << "\n  },\n  \"cases\": " << caseCount << ",\n  \"pass\": "
         << (allPass ? "true" : "false") << ",\n  \"failures\": [" << failures
         << "]\n}\n";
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
