// VAL-HOST-005: the action log is structured, mutex-guarded and append-only
// under concurrency.
#include "log.hpp"
#include "test_util.hpp"

#include <cstdio>
#include <cstring>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace actinic;

namespace {

void testConcurrentLines() {
  char tmpl[] = "/tmp/actinic-logtest-XXXXXX";
  int fd = mkstemp(tmpl);
  CHECK(fd >= 0);
  ::close(fd);
  log::setPath(tmpl);

  constexpr int kThreads = 8;
  constexpr int kLines = 100;
  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; ++t)
    threads.emplace_back([t] {
      for (int i = 0; i < kLines; ++i)
        log::event("\"instance\":\"inst-" + std::to_string(t) + "\",\"action\":\"render\",\"status\":\"ok\"");
    });
  for (auto &th : threads) th.join();

  FILE *f = std::fopen(tmpl, "rb");
  CHECK(f != nullptr);
  char buf[8192];
  int lines = 0;
  while (std::fgets(buf, sizeof(buf), f)) {
    size_t len = std::strlen(buf);
    CHECK(len > 2 && buf[0] == '{' && buf[len - 1] == '\n');
    // Every line must be one complete JSON object with the fixed keys.
    CHECK(strstr(buf, "\"ts\":\"") == buf + 1);
    CHECK(strstr(buf, "\"tid\":") != nullptr);
    CHECK(strstr(buf, "\"build\":\"") != nullptr);
    CHECK(strstr(buf, "\"action\":\"render\"") != nullptr);
    ++lines;
  }
  std::fclose(f);
  CHECK(lines == kThreads * kLines);
  std::remove(tmpl);
}

} // namespace

int main() {
  testConcurrentLines();
  std::printf("test_log: all checks passed\n");
  return 0;
}
