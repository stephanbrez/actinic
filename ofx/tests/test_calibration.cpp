// VAL-CAL-001: schema-v2 parse valid documents to exact values and reject every
// invalid case with a distinct error code, without blocking on non-regular
// files. Also proves every committed golden calibration parses.
#include "calibration.hpp"
#include "json.hpp"
#include "test_util.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <future>
#include <string>
#include <vector>

using namespace actinic;

namespace {

std::string gTmpDir;

std::string tmpPath(const std::string &name) { return gTmpDir + "/" + name; }

void writeTmp(const std::string &name, const std::string &content) {
  FILE *f = std::fopen(tmpPath(name).c_str(), "wb");
  CHECK(f != nullptr);
  std::fwrite(content.data(), 1, content.size(), f);
  std::fclose(f);
}

// Runs `fn` with a watchdog: if it does not finish in 5s the test fails.
// Proves the FIFO / non-regular-file rejections never block.
template <class F> void expectFast(F fn) {
  auto fut = std::async(std::launch::async, fn);
  CHECK(fut.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
  fut.get();
}

std::string minimalDoc() {
  return "{\"schema_version\":2,\"process_mode\":\"Color Negative\","
         "\"bounds\":{\"floors\":[-3.2,-3.1,-3.0],\"ceils\":[0.0,-0.06,-0.12]}}";
}

std::string fullDoc() {
  return "{\"schema_version\":2,\"process_mode\":\"B&W Negative\","
         "\"bounds\":{\"floors\":[-3.2,-3.1,-3.0],\"ceils\":[0.0,-0.06,-0.12],"
         "\"manual_dmax\":[-3.4,-3.3,-3.2],\"manual_dmin\":[0.02,-0.04,-0.08]},"
         "\"white_point_offset\":-0.05,\"black_point_offset\":0.04,"
         "\"white_point_trim\":[0.03,0.0,-0.02],\"black_point_trim\":[0.0,0.02,0.0],"
         "\"crosstalk\":{\"profile\":\"Kodak Ektar 100 (approx)\",\"strength\":0.6},"
         "\"metrics\":{\"pre_trim_floors\":[-3.2,-3.1,-3.0],"
         "\"pre_trim_ceils\":[0.0,-0.06,-0.12],\"anchor\":[-1.1,-1.0,-0.9],"
         "\"textural_range\":[0.9,2.4],\"shadow_point\":[-2.8,-2.7,-2.6],"
         "\"highlight_point\":[-0.2,-0.25,-0.3],"
         "\"neutral_axis\":[[-1.0,-1.05],[-2.0,-2.1],null,0.75]},"
         "\"provenance\":{\"source\":\"test\",\"scanner\":\"coolscan\",\"created\":"
         "\"2026-12-21\",\"notes\":\"\\\"quoted\\\" notes\"}}";
}

void testValidDocs() {
  const CalibrationV2 minimal = parseCalibrationV2(minimalDoc());
  CHECK(minimal.process_mode == ProcessMode::C41);
  CHECK(minimal.floors[0] == -3.2 && minimal.floors[1] == -3.1 && minimal.floors[2] == -3.0);
  CHECK(minimal.ceils[0] == 0.0 && minimal.ceils[1] == -0.06 && minimal.ceils[2] == -0.12);
  CHECK(!minimal.has_manual_dmax && !minimal.has_manual_dmin);
  CHECK(minimal.white_point_offset == 0.0 && minimal.black_point_offset == 0.0);
  CHECK(minimal.white_point_trim[0] == 0.0 && minimal.black_point_trim[2] == 0.0);
  CHECK(minimal.crosstalk_profile == "Generic C41"); // NegPy default
  CHECK(minimal.crosstalk_strength == 0.0);
  CHECK(minimal.metrics_json.empty() && minimal.provenance_json.empty());

  const CalibrationV2 full = parseCalibrationV2(fullDoc());
  CHECK(full.process_mode == ProcessMode::BW);
  CHECK(full.has_manual_dmax && full.manual_dmax[0] == -3.4 && full.manual_dmax[2] == -3.2);
  CHECK(full.has_manual_dmin && full.manual_dmin[1] == -0.04);
  CHECK(full.white_point_offset == -0.05 && full.black_point_offset == 0.04);
  CHECK(full.white_point_trim[0] == 0.03 && full.white_point_trim[2] == -0.02);
  CHECK(full.black_point_trim[1] == 0.02);
  CHECK(full.crosstalk_profile == "Kodak Ektar 100 (approx)");
  CHECK(full.crosstalk_strength == 0.6);
  CHECK(full.metrics.has_pre_trim && full.metrics.pre_trim_floors[1] == -3.1);
  CHECK(full.metrics.has_anchor && full.metrics.anchor[2] == -0.9);
  CHECK(full.metrics.has_textural_range && full.metrics.textural_range[1] == 2.4);
  CHECK(full.metrics.has_shadow_point && full.metrics.has_highlight_point);
  CHECK(full.metrics_json.find("neutral_axis") != std::string::npos);
  CHECK(full.provenance_json.find("coolscan") != std::string::npos);

  // serialize -> parse round trip keeps the carried blobs parseable and equal.
  const std::string again = serializeJson(parseJson(full.metrics_json));
  CHECK(again == full.metrics_json);
  CHECK(serializeJson(parseJson(full.provenance_json)) == full.provenance_json);
}

// Committed invalid fixtures: one per rejection class (VAL-CAL-001 evidence).
void testFixtureFiles() {
  const char *root = getenv("ACTINIC_FIXTURE_DIR");
  CHECK(root != nullptr && *root);
  const std::string dir = root;

  for (const char *name : {"valid-minimal.json", "valid-full.json", "handwritten.json"}) {
    const LoadedCalibrationV2 loaded = loadCalibrationFileDetailedV2(dir + "/" + name);
    CHECK(loaded.cal.floors[0] != 0.0 || loaded.cal.floors[1] != 0.0 ||
          loaded.cal.floors[2] != 0.0);
  }

  const std::vector<std::pair<std::string, CalErrCode>> invalid = {
      {"invalid-malformed.json", CalErrCode::Malformed},
      {"invalid-unknown-field.json", CalErrCode::UnknownField},
      {"invalid-missing-field.json", CalErrCode::MissingField},
      {"invalid-non-finite.json", CalErrCode::NotFinite},
      {"invalid-wrong-type.json", CalErrCode::WrongType},
      {"invalid-wrong-length.json", CalErrCode::WrongLength},
      {"invalid-all-zero-floors.json", CalErrCode::AllZeroFloors},
      {"invalid-out-of-range.json", CalErrCode::OutOfBounds},
      {"invalid-unknown-profile.json", CalErrCode::UnknownCrosstalkProfile},
      {"invalid-v1.json", CalErrCode::UnsupportedVersion},
      {"invalid-version-3.json", CalErrCode::UnsupportedVersion},
      {"invalid-e6-mode.json", CalErrCode::UnsupportedProcessMode},
      {"invalid-bom.json", CalErrCode::Bom},
      {"invalid-duplicate-key.json", CalErrCode::DuplicateKey},
      {"invalid-empty.json", CalErrCode::EmptyFile},
      {"invalid-oversize.json", CalErrCode::Oversize},
  };
  for (const auto &kv : invalid) {
    const std::string path = dir + "/" + kv.first;
    try {
      loadCalibrationFileDetailedV2(path);
      CHECK(!"expected rejection");
    } catch (const CalibrationError &e) {
      if (e.code != kv.second) {
        std::fprintf(stderr, "FAIL %s: code %d != expected %d (%s)\n", kv.first.c_str(),
                     static_cast<int>(e.code), static_cast<int>(kv.second), e.what());
        std::abort();
      }
    }
  }

  // Every generated golden calibration parses (converter output, VAL-CROSS-001).
  const std::string calDir = dir + "/../calibrations";
  if (DIR *d = opendir(calDir.c_str())) {
    int count = 0;
    while (struct dirent *de = readdir(d)) {
      const std::string name = de->d_name;
      if (name.size() <= 5 || name.substr(name.size() - 5) != ".json") continue;
      const LoadedCalibrationV2 loaded = loadCalibrationFileDetailedV2(calDir + "/" + name);
      CHECK(loaded.cal.process_mode == ProcessMode::C41 ||
            loaded.cal.process_mode == ProcessMode::BW);
      ++count;
    }
    closedir(d);
    CHECK(count >= 25); // one per golden case
  }
}

void testInvalidCases() {
  const std::string head = "{\"schema_version\":2,\"process_mode\":\"Color Negative\",";
  const std::string bounds = "\"bounds\":{\"floors\":[-3.2,-3.1,-3.0],\"ceils\":[0.0,-0.06,-0.12]}";

  CHECK_THROW(parseCalibrationV2(head + bounds + " \"cut\""), CalibrationError,
              CalErrCode::Malformed);
  CHECK_THROW(parseCalibrationV2(""), CalibrationError, CalErrCode::EmptyFile);
  CHECK_THROW(parseCalibrationV2("   \n\t "), CalibrationError, CalErrCode::Malformed);
  CHECK_THROW(parseCalibrationV2("[1,2,3]"), CalibrationError, CalErrCode::Malformed);
  CHECK_THROW(parseCalibrationV2(head + bounds + "}x"), CalibrationError, CalErrCode::Malformed);
  // JSON number overflow -> the non-finite class.
  CHECK_THROW(parseCalibrationV2(head + "\"bounds\":{\"floors\":[1e400,0,0],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::NotFinite);
  CHECK_THROW(parseCalibrationV2(head + "\"bounds\":{\"floors\":[NaN,0,0],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::Malformed);

  // Missing required fields (each one).
  CHECK_THROW(parseCalibrationV2("{\"process_mode\":\"Color Negative\",\"bounds\":{\"floors\":"
                                 "[-1,-1,-1],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::MissingField);
  CHECK_THROW(parseCalibrationV2("{\"schema_version\":2,\"bounds\":{\"floors\":[-1,-1,-1],"
                                 "\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::MissingField);
  CHECK_THROW(parseCalibrationV2(head + "\"bounds\":{\"ceils\":[0,0,0]}}"), CalibrationError,
              CalErrCode::MissingField);

  // Unknown fields, top level and nested.
  CHECK_THROW(parseCalibrationV2(head + bounds + ",\"gain\":[1,1,1]}"), CalibrationError,
              CalErrCode::UnknownField);
  CHECK_THROW(parseCalibrationV2(head + bounds + ",\"metrics\":{\"bogus\":[1]}}"), CalibrationError,
              CalErrCode::UnknownField);
  CHECK_THROW(parseCalibrationV2(head + bounds + ",\"crosstalk\":{\"matrix\":[1,0,0,0,1,0,0,0,1]}}"),
              CalibrationError, CalErrCode::UnknownField);
  CHECK_THROW(parseCalibrationV2(head + "\"bounds\":{\"floors\":[-1,-1,-1],\"ceils\":[0,0,0],"
                                 "\"bogus\":1}}"),
              CalibrationError, CalErrCode::UnknownField);

  // Wrong types and lengths.
  CHECK_THROW(parseCalibrationV2("{\"schema_version\":\"2\",\"process_mode\":\"Color Negative\","
                                 "\"bounds\":{\"floors\":[-1,-1,-1],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::WrongType);
  CHECK_THROW(parseCalibrationV2(head + "\"bounds\":{\"floors\":\"-1,-1,-1\",\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::WrongType);
  CHECK_THROW(parseCalibrationV2(head + "\"bounds\":{\"floors\":[-1,-1],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::WrongLength);
  CHECK_THROW(parseCalibrationV2(head + "\"bounds\":{\"floors\":[-1,-1,-1,-1],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::WrongLength);
  CHECK_THROW(parseCalibrationV2(head + bounds + ",\"white_point_trim\":[1,2]}"),
              CalibrationError, CalErrCode::WrongLength);
  CHECK_THROW(parseCalibrationV2(head + bounds + ",\"metrics\":{\"textural_range\":[1,2,3]}}"),
              CalibrationError, CalErrCode::WrongLength);

  // Non-finite and out-of-range values (defensive checks behind the parser).
  CHECK_THROW(parseCalibrationV2(head + "\"bounds\":{\"floors\":[-1e400,-1,-1],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::NotFinite);
  CHECK_THROW(parseCalibrationV2(head + "\"bounds\":{\"floors\":[-25,-1,-1],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::OutOfBounds);
  CHECK_THROW(parseCalibrationV2(head + bounds + ",\"white_point_offset\":0.3}"), CalibrationError,
              CalErrCode::OutOfBounds);
  CHECK_THROW(parseCalibrationV2(head + bounds + ",\"crosstalk\":{\"strength\":1.5}}"),
              CalibrationError, CalErrCode::OutOfBounds);
  CHECK_THROW(parseCalibrationV2(head + bounds + ",\"crosstalk\":{\"strength\":-0.1}}"),
              CalibrationError, CalErrCode::OutOfBounds);
  CHECK_THROW(parseCalibrationV2(head + bounds + ",\"metrics\":{\"anchor\":[-99,0,0]}}"),
              CalibrationError, CalErrCode::OutOfBounds);

  // All-zero floors: NegPy's uninitialized sentinel.
  CHECK_THROW(parseCalibrationV2("{\"schema_version\":2,\"process_mode\":\"Color Negative\","
                                 "\"bounds\":{\"floors\":[0,0,0],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::AllZeroFloors);

  // Crosstalk profile: unknown name rejected, legacy names honored.
  CHECK_THROW(parseCalibrationV2(head + bounds + ",\"crosstalk\":{\"profile\":\"Nope 400\"}}"),
              CalibrationError, CalErrCode::UnknownCrosstalkProfile);
  const std::string legacyHead =
      "{\"schema_version\":2,\"process_mode\":\"Color Negative\",";
  const CalibrationV2 legacy = parseCalibrationV2(
      legacyHead + bounds +
      ",\"crosstalk\":{\"profile\":\"Kodak Portra 400 (approx)\",\"strength\":0.5}}");
  CHECK(legacy.crosstalk_profile == "Kodak Ektacolor Pro 400 / Portra 400 (approx)");
  const CalibrationV2 defaultName = parseCalibrationV2(
      legacyHead + bounds + ",\"crosstalk\":{\"profile\":\"Default\",\"strength\":0.0}}");
  CHECK(defaultName.crosstalk_profile == "Generic C41");

  // Process modes: E6 rejected distinctly, unknown strings rejected.
  CHECK_THROW(parseCalibrationV2("{\"schema_version\":2,\"process_mode\":\"Transparency\","
                                 "\"bounds\":{\"floors\":[-1,-1,-1],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::UnsupportedProcessMode);
  CHECK_THROW(parseCalibrationV2("{\"schema_version\":2,\"process_mode\":\"E-6\",\"bounds\":"
                                 "{\"floors\":[-1,-1,-1],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::UnsupportedProcessMode);
  CHECK_THROW(parseCalibrationV2("{\"schema_version\":2,\"process_mode\":\"C-41 (dupe)\","
                                 "\"bounds\":{\"floors\":[-1,-1,-1],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::WrongType);

  // Versions: v1 has its own message, other versions their own.
  try {
    parseCalibrationV2("{\"schema_version\":1,\"gain\":[1,1,1],\"offset\":[0,0,0]}");
    CHECK(!"expected rejection");
  } catch (const CalibrationError &e) {
    CHECK(e.code == CalErrCode::UnsupportedVersion);
    CHECK(std::strstr(e.what(), "unsupported Phase 1 spike format") != nullptr);
  }
  try {
    parseCalibrationV2("{\"schema_version\":3,\"process_mode\":\"Color Negative\",\"bounds\":"
                       "{\"floors\":[-1,-1,-1],\"ceils\":[0,0,0]}}");
    CHECK(!"expected rejection");
  } catch (const CalibrationError &e) {
    CHECK(e.code == CalErrCode::UnsupportedVersion);
    CHECK(std::strstr(e.what(), "unsupported schema_version 3") != nullptr);
  }
  CHECK_THROW(parseCalibrationV2("{\"schema_version\":1.5,\"process_mode\":\"Color Negative\","
                                 "\"bounds\":{\"floors\":[-1,-1,-1],\"ceils\":[0,0,0]}}"),
              CalibrationError, CalErrCode::UnsupportedVersion);

  // Duplicate keys and BOM.
  CHECK_THROW(parseCalibrationV2(head + bounds + ",\"white_point_offset\":0.1,"
                                 "\"white_point_offset\":0.2}"),
              CalibrationError, CalErrCode::DuplicateKey);
  CHECK_THROW(parseCalibrationV2("\xEF\xBB\xBF" + minimalDoc()), CalibrationError,
              CalErrCode::Bom);

  // Range edge values are accepted (documented bounds are inclusive).
  const CalibrationV2 edge = parseCalibrationV2(
      head + "\"bounds\":{\"floors\":[-20,-20,-20],\"ceils\":[20,20,20]},"
             "\"white_point_offset\":-0.25,\"black_point_offset\":0.25,"
             "\"white_point_trim\":[0.25,-0.25,0.0],"
             "\"crosstalk\":{\"strength\":1.0}}");
  CHECK(edge.floors[0] == -20.0 && edge.ceils[2] == 20.0);
  CHECK(edge.white_point_offset == -0.25 && edge.black_point_offset == 0.25);
  CHECK(edge.crosstalk_strength == 1.0);

  // Deep nesting must not blow the stack.
  std::string deep(100, '[');
  CHECK_THROW(parseCalibrationV2(deep), CalibrationError, CalErrCode::Malformed);
}

void testFileCases() {
  CHECK_THROW(loadCalibrationFileDetailedV2(tmpPath("does-not-exist.json")), CalibrationError,
              CalErrCode::Io);
  CHECK_THROW(loadCalibrationFileDetailedV2(gTmpDir), CalibrationError, CalErrCode::NotRegularFile);
  writeTmp("empty.json", "");
  CHECK_THROW(loadCalibrationFileDetailedV2(tmpPath("empty.json")), CalibrationError,
              CalErrCode::EmptyFile);
  std::string big(static_cast<size_t>(kMaxFileBytes) + 1, ' ');
  writeTmp("big.json", big);
  CHECK_THROW(loadCalibrationFileDetailedV2(tmpPath("big.json")), CalibrationError,
              CalErrCode::Oversize);
  // A file at exactly the limit that is valid JSON passes the size gate (the
  // padding lives inside provenance, which carries free-form strings).
  std::string pad(minimalDoc());
  pad.resize(pad.size() - 1); // drop the closing brace, then append a field
  pad += ",\"provenance\":{\"padding\":\"";
  pad += std::string(kMaxFileBytes - pad.size() - 3, 'x');
  pad += "\"}}";
  CHECK(pad.size() == kMaxFileBytes);
  writeTmp("limit.json", pad);
  const LoadedCalibrationV2 limit = loadCalibrationFileDetailedV2(tmpPath("limit.json"));
  CHECK(limit.cal.floors[0] == -3.2);

  // FIFO: must be rejected via stat BEFORE open, never blocking.
  std::string fifo = tmpPath("pipe.fifo");
  CHECK(mkfifo(fifo.c_str(), 0600) == 0);
  expectFast([&] {
    CHECK_THROW(loadCalibrationFileDetailedV2(fifo), CalibrationError, CalErrCode::NotRegularFile);
  });
  // /dev/zero: character device, rejected without blocking or reading forever.
  expectFast([&] {
    CHECK_THROW(loadCalibrationFileDetailedV2("/dev/zero"), CalibrationError,
                CalErrCode::NotRegularFile);
  });

  // Symlink to a regular file is followed and accepted.
  writeTmp("target.json", minimalDoc());
  CHECK(symlink(tmpPath("target.json").c_str(), tmpPath("link.json").c_str()) == 0);
  CHECK(loadCalibrationFileDetailedV2(tmpPath("link.json")).cal.floors[0] == -3.2);
  // Symlink to a FIFO is rejected via stat.
  CHECK(symlink(fifo.c_str(), tmpPath("link-fifo.json").c_str()) == 0);
  expectFast([&] {
    CHECK_THROW(loadCalibrationFileDetailedV2(tmpPath("link-fifo.json")), CalibrationError,
                CalErrCode::NotRegularFile);
  });
  // Broken symlink reports as missing.
  CHECK(symlink(tmpPath("gone.json").c_str(), tmpPath("broken.json").c_str()) == 0);
  CHECK_THROW(loadCalibrationFileDetailedV2(tmpPath("broken.json")), CalibrationError,
              CalErrCode::Io);

  writeTmp("noperm.json", minimalDoc());
  CHECK(chmod(tmpPath("noperm.json").c_str(), 0000) == 0);
  if (geteuid() != 0) {
    CHECK_THROW(loadCalibrationFileDetailedV2(tmpPath("noperm.json")), CalibrationError,
                CalErrCode::Io);
  }
  CHECK(chmod(tmpPath("noperm.json").c_str(), 0644) == 0);
}

} // namespace

int main() {
  char tmpl[] = "/tmp/actinic-test-XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != nullptr);
  gTmpDir = dir;
  testValidDocs();
  testFixtureFiles();
  testInvalidCases();
  testFileCases();
  std::printf("test_calibration: all checks passed\n");
  return 0;
}
