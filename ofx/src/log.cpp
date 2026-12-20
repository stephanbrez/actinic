#include "log.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "build_id.h"

namespace actinic {
namespace log {
namespace {

std::mutex gMutex;
std::string gPath; // empty = default

std::string defaultLogPath() {
  const char *xdg = getenv("XDG_DATA_HOME");
  std::string base = (xdg && *xdg) ? xdg : std::string(getenv("HOME") ? getenv("HOME") : "/tmp") + "/.local/share";
  return base + "/actinic/phase1.log";
}

std::string timestamp() {
  struct timespec ts {};
  clock_gettime(CLOCK_REALTIME, &ts);
  struct tm tmv {};
  gmtime_r(&ts.tv_sec, &tmv);
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tmv.tm_year + 1900,
                tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
                static_cast<int>(ts.tv_nsec / 1000000));
  return buf;
}

long threadId() { return static_cast<long>(syscall(SYS_gettid)); }

} // namespace

std::string defaultPath() {
  std::lock_guard<std::mutex> lock(gMutex);
  return gPath.empty() ? defaultLogPath() : gPath;
}

void setPath(const std::string &path) {
  std::lock_guard<std::mutex> lock(gMutex);
  gPath = path;
}

std::string jsonEscape(const std::string &s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (unsigned char c : s) {
    switch (c) {
    case '"': out += "\\\""; break;
    case '\\': out += "\\\\"; break;
    case '\n': out += "\\n"; break;
    case '\r': out += "\\r"; break;
    case '\t': out += "\\t"; break;
    default:
      if (c < 0x20) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "\\u%04x", c);
        out += buf;
      } else out.push_back(static_cast<char>(c));
    }
  }
  return out;
}

void event(const std::string &payload) {
  try {
    std::string line = "{\"ts\":\"" + timestamp() + "\",\"pid\":" + std::to_string(getpid()) +
                       ",\"tid\":" + std::to_string(threadId()) + ",\"build\":\"" +
                       ACTINIC_BUILD_ID + "\"" + (payload.empty() ? "" : "," + payload) + "}\n";
    std::lock_guard<std::mutex> lock(gMutex);
    std::string path = gPath.empty() ? defaultLogPath() : gPath;
    // Create parent dir if missing; ignore all failures, logging must never
    // take the host down.
    std::string dir = path.substr(0, path.find_last_of('/'));
    if (!dir.empty()) mkdir(dir.c_str(), 0755); // best effort
    int fd = ::open(path.c_str(), O_WRONLY | O_APPEND | O_CREAT, 0644);
    if (fd < 0) return;
    size_t off = 0;
    while (off < line.size()) {
      ssize_t n = ::write(fd, line.data() + off, line.size() - off);
      if (n <= 0) break;
      off += static_cast<size_t>(n);
    }
    ::close(fd);
  } catch (...) {
    // Never throw into the host.
  }
}

} // namespace log
} // namespace actinic
