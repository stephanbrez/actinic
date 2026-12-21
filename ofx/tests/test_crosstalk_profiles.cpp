// VAL-PORT-004: the bundled profile table equals the NegPy-side extraction
// (fixtures/phase2/crosstalk.json, produced by NegPy's own CrosstalkProfiles
// parser and re-verified against the pinned TOMLs by reference.py --check),
// including the built-in default and the legacy renames.
#include "crosstalk_profiles.hpp"
#include "crosstalk_table.gen.h"
#include "json.hpp"
#include "test_util.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace actinic;

namespace {

constexpr const char *kPin = "95003af8f82a1f9e2fc284b3456f0b4cbff2e667";

const char *fixtureDir() {
  const char *d = std::getenv("ACTINIC_FIXTURE_DIR");
  return d ? d : ".";
}

const Json *field(const Json &obj, const char *key) { return obj.find(key); }

} // namespace

int main() {
  std::ifstream f(std::string(fixtureDir()) + "/crosstalk.json");
  CHECK(f);
  std::stringstream ss;
  ss << f.rdbuf();
  const Json data = parseJson(ss.str());

  const Json *commit = field(data, "negpy_commit");
  CHECK(commit && commit->str == kPin); // the fixture is from the pinned parse
  const Json *profiles = field(data, "profiles");
  CHECK(profiles && profiles->type == JsonType::Object);
  const Json *defName = field(data, "default_name");
  const Json *defMatrix = field(data, "default_matrix");
  const Json *renames = field(data, "renames");
  CHECK(defName && defName->type == JsonType::String);
  CHECK(defMatrix && defMatrix->type == JsonType::Array && defMatrix->arr.size() == 9);
  CHECK(renames && renames->type == JsonType::Object);

  // Every fixture profile is in the table with the same name, process and
  // (bit-equal) values -- the generator/check chain is
  // pinned TOMLs --(NegPy parser)--> crosstalk.json --(gen script)--> table.
  for (const auto &entry : profiles->obj) {
    const Json &p = entry.second;
    const Json *proc = field(p, "process");
    const Json *matrix = field(p, "matrix");
    CHECK(proc && proc->type == JsonType::String);
    CHECK(matrix && matrix->type == JsonType::Array && matrix->arr.size() == 9);
    const auto found = findCrosstalkProfile(entry.first);
    CHECK(found.has_value());
    CHECK(found->name == entry.first);
    CHECK(std::string(found->process) == proc->str);
    for (int i = 0; i < 9; ++i) {
      CHECK(matrix->arr[i].isNumber());
      CHECK(found->matrix[i] == matrix->arr[i].number);
    }
  }

  // No extra profiles in the table, and the count matches.
  size_t tableCount = sizeof(kCrosstalkProfiles) / sizeof(kCrosstalkProfiles[0]);
  CHECK(tableCount == profiles->obj.size());
  std::set<std::string> fixtureNames;
  for (const auto &entry : profiles->obj) fixtureNames.insert(entry.first);
  for (const auto &p : kCrosstalkProfiles) CHECK(fixtureNames.count(p.name) == 1);

  // The built-in default: not a TOML profile, resolved to
  // DEFAULT_CROSSTALK_MATRIX with process Color Negative (crosstalk.py:212-219).
  CHECK(std::string(kCrosstalkDefaultName) == defName->str);
  CHECK(!fixtureNames.count(kCrosstalkDefaultName));
  const auto def = findCrosstalkProfile(kCrosstalkDefaultName);
  CHECK(def.has_value());
  CHECK(std::string(def->process) == "Color Negative");
  for (int i = 0; i < 9; ++i) {
    CHECK(defMatrix->arr[i].isNumber());
    CHECK(def->matrix[i] == defMatrix->arr[i].number);
  }

  // Renames: each legacy name resolves to the renamed profile
  // (domain/migrations.py:123-128, applied like models.py:304-305).
  for (const auto &r : renames->obj) {
    CHECK(r.second.type == JsonType::String);
    const auto found = findCrosstalkProfile(r.first);
    CHECK(found.has_value());
    CHECK(std::string(found->name) == r.second.str);
  }

  // Unknown names resolve to nothing (no user-profile directory in the port).
  CHECK(!findCrosstalkProfile("Not A Profile").has_value());
  CHECK(!findCrosstalkProfile("").has_value());

  std::printf("test_crosstalk_profiles: all checks passed\n");
  return 0;
}
