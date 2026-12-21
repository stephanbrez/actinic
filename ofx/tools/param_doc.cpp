// Prints the frozen param table as Markdown for docs/phase2/calibration-schema.md
// (VAL-OFX-002 evidence: "a generated param table"). Run:
//
//   ./build/actinic_param_doc
//
// and commit the output. The table is generated from the same spec table the
// descriptor iterates (develop_params.hpp), so it cannot drift from the plugin.
#include "build_id.h"
#include "develop_params.hpp"

#include <cstdio>
#include <string>

using namespace actinic;

namespace {

std::string kindName(ParamKind kind) {
  switch (kind) {
  case ParamKind::Choice: return "choice";
  case ParamKind::Double: return "double";
  case ParamKind::Bool: return "boolean";
  case ParamKind::StringRO: return "string (read-only)";
  case ParamKind::IntRO: return "integer (read-only)";
  case ParamKind::DoubleRO: return "double (read-only)";
  }
  return "?";
}

std::string num(double v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%g", v);
  return buf;
}

std::string optionsText(const ParamSpec &s) {
  std::string out;
  for (size_t i = 0; i < s.options.size(); ++i) {
    if (i) out += ", ";
    out += "`" + s.options[i] + "`";
    if (static_cast<int>(i) == s.defIndex) out += " (default)";
  }
  return out.empty() ? "(see below)" : out;
}

} // namespace

int main() {
  std::printf("| param id | type | default | range (documented) | display range |\n");
  std::printf("|---|---|---|---|---|\n");
  for (const ParamSpec &s : paramSpecs()) {
    std::string def;
    std::string range = "&mdash;";
    std::string display = "&mdash;";
    switch (s.kind) {
    case ParamKind::Choice:
      def = optionsText(s);
      break;
    case ParamKind::Double:
      def = num(s.defValue);
      if (s.rangeMin != s.rangeMax) range = "[" + num(s.rangeMin) + ", " + num(s.rangeMax) + "]";
      if (s.dispMin != s.dispMax) display = "[" + num(s.dispMin) + ", " + num(s.dispMax) + "]";
      break;
    case ParamKind::Bool:
      def = "`false`";
      break;
    case ParamKind::StringRO:
      def = s.defString.empty() ? "(empty)" : "`" + s.defString + "`";
      break;
    case ParamKind::IntRO:
      def = "`0`";
      break;
    case ParamKind::DoubleRO:
      def = "`0.0`";
      break;
    }
    std::printf("| `%s` | %s | %s | %s | %s |\n", s.id.c_str(), kindName(s.kind).c_str(),
                def.c_str(), range.c_str(), display.c_str());
  }
  std::printf("\n");
  std::printf("Path/buttons (declared explicitly in the descriptor):\n\n");
  std::printf("| param id | type | notes |\n|---|---|---|\n");
  std::printf("| `%s` | string (file path) | `evaluateOnChange=false`: editing the path alone "
              "never re-imports or re-renders |\n",
              kParamCalibPath);
  std::printf("| `%s` | push button | runs the one-edit-block import (VAL-CAL-002) |\n",
              kParamImportBtn);
  std::printf("| `%s` | push button | runs Analyze (VAL-OFX-004) |\n", kParamAnalyzeBtn);
  // The concrete build id changes with every commit; the doc records the form.
  std::printf("| `%s` | string (read-only) | default `actinic-p2-<git8>+<srcsha8>`, computed at "
              "configure time |\n",
              kParamBuildId);
  std::printf("| `%s` | string (read-only) | default `%s`; bump on any param change "
              "(VAL-HOST-005) |\n",
              kParamParamSchemaVersion, kParamSchemaVersionValue);
  return 0;
}
