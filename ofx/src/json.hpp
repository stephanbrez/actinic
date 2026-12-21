// Strict minimal JSON parser for the Actinic Phase 1 spike.
//
// Parse-only DOM for the calibration schema. Deliberately small so every
// policy (duplicate keys, BOM, number range, nesting depth) is explicit and
// testable; the contract forbids pulling paths or commands out of JSON.
#ifndef ACTINIC_JSON_H
#define ACTINIC_JSON_H

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace actinic {

enum class JsonType { Null, Bool, Number, String, Array, Object };

struct Json {
  JsonType type = JsonType::Null;
  bool boolean = false;
  double number = 0.0;
  std::string str;
  std::vector<Json> arr;
  std::vector<std::pair<std::string, Json>> obj; // order kept, no duplicates

  bool isNumber() const { return type == JsonType::Number; }
  // Returns nullptr when the key is absent.
  const Json *find(const std::string &key) const;
};

// Human-readable error with 1-based position of the offending token.
struct JsonError : std::runtime_error {
  JsonError(const std::string &msg, size_t line) : std::runtime_error(msg), line(line) {}
  size_t line;
};

// Parses `text` completely; trailing bytes are an error.
// Throws JsonError on any violation.
Json parseJson(const std::string &text);
std::string serializeJson(const Json &v);

} // namespace actinic

#endif
