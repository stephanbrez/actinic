// VAL-JSON-001 / VAL-JSON-002: parse valid files to exact values and reject
// every invalid case with a distinct error, without blocking on non-regular
// files.
#include "calibration.hpp"
#include "test_util.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <future>
#include <string>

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

std::string validDoc(const char *gain, const char *offset) {
  return std::string("{\"schema_version\":1,\"gain\":[") + gain + "],\"offset\":[" + offset + "]}";
}

void testValidDocs() {
  Calibration c = parseCalibration(validDoc("1.25,0.9,1.1", "0.02,-0.03,0.05"));
  CHECK(c.gain[0] == 1.25 && c.gain[1] == 0.9 && c.gain[2] == 1.1);
  CHECK(c.offset[0] == 0.02 && c.offset[1] == -0.03 && c.offset[2] == 0.05);

  Calibration c2 = parseCalibration(validDoc("0.8,1.3,0.7", "-0.1,0.04,0.12"));
  CHECK(c2.gain[0] == 0.8 && c2.gain[1] == 1.3 && c2.gain[2] == 0.7);
  CHECK(c2.offset[0] == -0.1 && c2.offset[1] == 0.04 && c2.offset[2] == 0.12);
}

void testFixtureFiles() {
  const char *root = getenv("ACTINIC_FIXTURE_DIR");
  CHECK(root != nullptr && *root);
  std::string dir = root;
  Calibration a = loadCalibrationFile(dir + "/calibration-valid.json");
  CHECK(a.gain[0] == 1.25 && a.gain[1] == 0.9 && a.gain[2] == 1.1);
  CHECK(a.offset[0] == 0.02 && a.offset[1] == -0.03 && a.offset[2] == 0.05);
  Calibration b = loadCalibrationFile(dir + "/calibration-valid-2.json");
  CHECK(b.gain[0] == 0.8 && b.gain[1] == 1.3 && b.gain[2] == 0.7);
}

void testInvalidCases() {
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[1,2,3 \"cut\""), CalibrationError,
              CalErrCode::Malformed);
  CHECK_THROW(parseCalibration(""), CalibrationError, CalErrCode::EmptyFile);
  CHECK_THROW(parseCalibration("   \n\t "), CalibrationError, CalErrCode::Malformed);
  CHECK_THROW(parseCalibration("{\"gain\":[1,2,3],\"offset\":[0,0,0]}"), CalibrationError,
              CalErrCode::MissingField);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"offset\":[0,0,0]}"), CalibrationError,
              CalErrCode::MissingField);
  CHECK_THROW(parseCalibration("{\"schema_version\":2,\"gain\":[1,1,1],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::UnsupportedVersion);
  CHECK_THROW(parseCalibration("{\"schema_version\":\"1\",\"gain\":[1,1,1],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::WrongType);
  CHECK_THROW(parseCalibration("{\"schema_version\":1.5,\"gain\":[1,1,1],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::UnsupportedVersion);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":1,\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::WrongType);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[1,2],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::WrongLength);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[1,2,3,4],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::WrongLength);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[1,2,\"a\"],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::WrongType);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[NaN,1,1],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::Malformed);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[Infinity,1,1],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::Malformed);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[1e400,1,1],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::Malformed);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[0.001,1,1],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::OutOfBounds);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[101,1,1],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::OutOfBounds);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[1,1,1],\"offset\":[11,0,0]}"),
              CalibrationError, CalErrCode::OutOfBounds);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[1,1,1],\"offset\":[-11,0,0]}"),
              CalibrationError, CalErrCode::OutOfBounds);
  CHECK_THROW(parseCalibration(validDoc("1,1,1", "0,0,0") + ",\"extra\":1"), CalibrationError,
              CalErrCode::Malformed);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[1,1,1],\"offset\":[0,0,0],\"extra\":1}"),
              CalibrationError, CalErrCode::UnknownField);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[1,1,1],\"gain\":[2,2,2],\"offset\":[0,0,0]}"),
              CalibrationError, CalErrCode::DuplicateKey);
  CHECK_THROW(parseCalibration("\xEF\xBB\xBF" + validDoc("1,1,1", "0,0,0")), CalibrationError,
              CalErrCode::Bom);
  CHECK_THROW(parseCalibration("[1,2,3]"), CalibrationError, CalErrCode::Malformed);
  CHECK_THROW(parseCalibration("{\"schema_version\":1,\"gain\":[1,2,3],\"offset\":[0,0,0]}x"),
              CalibrationError, CalErrCode::Malformed);
  // Deep nesting must not blow the stack.
  std::string deep(100, '[');
  CHECK_THROW(parseCalibration(deep), CalibrationError, CalErrCode::Malformed);
  // Bounds edge values are accepted.
  Calibration edge = parseCalibration(validDoc("0.01,100,1", "-10,10,0"));
  CHECK(edge.gain[0] == 0.01 && edge.gain[1] == 100.0);
  CHECK(edge.offset[0] == -10.0 && edge.offset[1] == 10.0);
}

void testFileCases() {
  // Nonexistent path.
  CHECK_THROW(loadCalibrationFile(tmpPath("does-not-exist.json")), CalibrationError,
              CalErrCode::Io);
  // Directory path.
  CHECK_THROW(loadCalibrationFile(gTmpDir), CalibrationError, CalErrCode::NotRegularFile);
  // Empty file.
  writeTmp("empty.json", "");
  CHECK_THROW(loadCalibrationFile(tmpPath("empty.json")), CalibrationError, CalErrCode::EmptyFile);
  // Oversize file.
  std::string big(static_cast<size_t>(kMaxFileBytes) + 1, ' ');
  writeTmp("big.json", big);
  CHECK_THROW(loadCalibrationFile(tmpPath("big.json")), CalibrationError, CalErrCode::Oversize);
  // A file at exactly the limit that is valid JSON parses (empty object would
  // fail schema, but the size gate alone must not trigger).
  std::string pad("{\"schema_version\":1,\"gain\":[1,1,1],\"offset\":[0,0,0],\"pad\":\"");
  pad += std::string(kMaxFileBytes - pad.size() - 2, 'x');
  pad += "\"}";
  writeTmp("limit.json", pad);
  CHECK_THROW(loadCalibrationFile(tmpPath("limit.json")), CalibrationError, CalErrCode::UnknownField);

  // FIFO: must be rejected via stat BEFORE open, never blocking.
  std::string fifo = tmpPath("pipe.fifo");
  CHECK(mkfifo(fifo.c_str(), 0600) == 0);
  expectFast([&] {
    CHECK_THROW(loadCalibrationFile(fifo), CalibrationError, CalErrCode::NotRegularFile);
  });
  // /dev/zero: character device, rejected without blocking or reading forever.
  expectFast([&] {
    CHECK_THROW(loadCalibrationFile("/dev/zero"), CalibrationError, CalErrCode::NotRegularFile);
  });

  // Symlink to a regular file is followed and accepted.
  writeTmp("target.json", validDoc("2,3,4", "0.5,0.5,0.5"));
  CHECK(symlink(tmpPath("target.json").c_str(), tmpPath("link.json").c_str()) == 0);
  Calibration c = loadCalibrationFile(tmpPath("link.json"));
  CHECK(c.gain[0] == 2.0 && c.gain[2] == 4.0);
  // Symlink to a FIFO is rejected via stat.
  CHECK(symlink(fifo.c_str(), tmpPath("link-fifo.json").c_str()) == 0);
  expectFast([&] {
    CHECK_THROW(loadCalibrationFile(tmpPath("link-fifo.json")), CalibrationError,
                CalErrCode::NotRegularFile);
  });
  // Broken symlink reports as missing.
  CHECK(symlink(tmpPath("gone.json").c_str(), tmpPath("broken.json").c_str()) == 0);
  CHECK_THROW(loadCalibrationFile(tmpPath("broken.json")), CalibrationError, CalErrCode::Io);

  // Unreadable file.
  writeTmp("noperm.json", validDoc("1,1,1", "0,0,0"));
  CHECK(chmod(tmpPath("noperm.json").c_str(), 0000) == 0);
  if (geteuid() != 0) {
    CHECK_THROW(loadCalibrationFile(tmpPath("noperm.json")), CalibrationError, CalErrCode::Io);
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
