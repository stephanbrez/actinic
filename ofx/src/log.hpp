// Structured, mutex-guarded action log (VAL-HOST-005).
//
// One JSON line per action to $XDG_DATA_HOME/actinic/phase1.log (default
// ~/.local/share/actinic/phase1.log). The logger adds ts/pid/tid/build;
// callers add instance/action/status and their fields. Writes are guarded by
// one mutex and never throw into the host.
#ifndef ACTINIC_LOG_H
#define ACTINIC_LOG_H

#include <string>

namespace actinic {
namespace log {

// Returns the log path that will be used (also the default).
std::string defaultPath();

// Overrides the destination (tests). Empty string restores the default.
void setPath(const std::string &path);

// Appends one structured line. `payload` must be a comma-separated list of
// pre-escaped "key":value JSON members WITHOUT surrounding braces.
// Never throws.
void event(const std::string &payload);

// Escapes a string for use as a JSON value.
std::string jsonEscape(const std::string &s);

} // namespace log
} // namespace actinic

#endif
