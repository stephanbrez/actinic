#include "crosstalk_profiles.hpp"

#include "crosstalk_table.gen.h"

namespace actinic {

namespace {

const double kDefaultMatrix[9] = {kCrosstalkDefaultMatrix[0], kCrosstalkDefaultMatrix[1],
                                  kCrosstalkDefaultMatrix[2], kCrosstalkDefaultMatrix[3],
                                  kCrosstalkDefaultMatrix[4], kCrosstalkDefaultMatrix[5],
                                  kCrosstalkDefaultMatrix[6], kCrosstalkDefaultMatrix[7],
                                  kCrosstalkDefaultMatrix[8]};

std::optional<CrosstalkProfile> findDirect(const std::string &name) {
  if (name == kCrosstalkDefaultName)
    return CrosstalkProfile{kCrosstalkDefaultName, "Color Negative", kDefaultMatrix};
  for (const auto &p : kCrosstalkProfiles)
    if (name == p.name)
      return CrosstalkProfile{p.name, p.process, p.matrix};
  return std::nullopt;
}

} // namespace

std::optional<CrosstalkProfile> findCrosstalkProfile(const std::string &name) {
  // Renames first, then the current names (models.py:304-305 applies the rename
  // to the config field before any lookup).
  for (const auto &r : kCrosstalkRenames)
    if (name == r[0]) return findDirect(r[1]);
  return findDirect(name);
}

size_t bundledCrosstalkProfileCount() {
  return sizeof(kCrosstalkProfiles) / sizeof(kCrosstalkProfiles[0]);
}

const char *renamedCrosstalkProfile(const std::string &name) {
  for (const auto &r : kCrosstalkRenames)
    if (name == r[0]) return r[1];
  return nullptr;
}

} // namespace actinic
