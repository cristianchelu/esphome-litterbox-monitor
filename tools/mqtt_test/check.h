#pragma once
// Runs each test and says which checks failed.
#include <cmath>
#include <cstdio>
#include <string>

inline int failures = 0;

inline void same(const std::string &got, const std::string &want, const char *file, int line) {
  if (got == want) return;
  failures++;
  printf("  %s:%d\n    got  %s\n    want %s\n", file, line, got.c_str(), want.c_str());
}
inline void same(double got, double want, const char *file, int line) {
  if (got == want || (std::isnan(got) && std::isnan(want))) return;
  failures++;
  printf("  %s:%d: got %.10g, want %.10g\n", file, line, got, want);
}
#define SAME(got, want) same(got, want, __FILE_NAME__, __LINE__)

struct Test {
  const char *name;
  void (*run)();
};
#define T(name) {#name, test_##name}

template<size_t N> int run_tests(const Test (&tests)[N]) {
  int failed = 0;
  for (const Test &test : tests) {
    failures = 0;
    test.run();
    if (failures) failed++, printf("FAILED %s\n", test.name);
  }
  printf("%d of %d passed\n", (int) N - failed, (int) N);
  return failed ? 1 : 0;
}
