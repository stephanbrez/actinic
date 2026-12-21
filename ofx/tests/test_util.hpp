// Minimal assert-based test helper: no external test framework by design
// (spike keeps its dependency list empty).
#ifndef ACTINIC_TEST_UTIL_H
#define ACTINIC_TEST_UTIL_H

#include <cstdio>
#include <cstdlib>

#define CHECK(cond)                                                                            \
  do {                                                                                         \
    if (!(cond)) {                                                                             \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                     \
      std::abort();                                                                            \
    }                                                                                          \
  } while (0)

#define CHECK_THROW(code_, CalErr, codeEnum)                                                   \
  do {                                                                                         \
    try { code_; CHECK(!"expected throw"); }                                                   \
    catch (const CalErr &e) { CHECK(e.code == codeEnum); }                                     \
  } while (0)

#endif
