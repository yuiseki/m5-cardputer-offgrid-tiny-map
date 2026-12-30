// The checks every test here uses, plus a watchdog.
//
// The watchdog matters because "loops forever" is one of the failures this suite
// exists to catch: without it a hang looks like a slow machine.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#ifndef _WIN32
#include <signal.h>
#endif

#include <string>

namespace chk {
inline int checks = 0, fails = 0;
inline const char *section = "";
inline void onAlarm(int) {
  char b[200];
  const int n = snprintf(b, sizeof(b), "  NG HANG in: %s\n", section);
  if (write(1, b, (size_t)n)) {}
  _exit(3);
}
inline void watchdog(unsigned seconds) { signal(SIGALRM, onAlarm); alarm(seconds); }
inline bool okAt(const char *file, int line, const char *what, bool c) {
  checks++;
  if (!c) { fails++; printf("  NG %s:%d [%s] %s\n", file, line, section, what); }
  return c;
}
inline void eqAt(const char *file, int line, const char *what, long long got, long long want) {
  checks++;
  if (got != want) { fails++; printf("  NG %s:%d [%s] %s: got %lld want %lld\n", file, line, section, what, got, want); }
}
inline void eqsAt(const char *file, int line, const char *what, const std::string &got, const std::string &want) {
  checks++;
  if (got != want) {
    fails++;
    printf("  NG %s:%d [%s] %s\n       got  \"%.200s\"\n       want \"%.200s\"\n", file, line, section, what,
           got.c_str(), want.c_str());
  }
}
inline int done() {
  printf("%s  %d checks, %d failures\n", fails ? "FAIL" : "PASS", checks, fails);
  return fails ? 1 : 0;
}
}  // namespace chk

#define SECTION(s) (chk::section = (s))
#define OK(c) chk::okAt(__FILE__, __LINE__, #c, (c))
#define EQ(got, want) chk::eqAt(__FILE__, __LINE__, #got, (long long)(got), (long long)(want))
#define EQS(got, want) chk::eqsAt(__FILE__, __LINE__, #got, (got), (want))

// xorshift: the same sequence on every machine, so a failing seed can be rerun.
struct Rng {
  uint64_t s;
  explicit Rng(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 1) {}
  uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)(s >> 16); }
  uint32_t below(uint32_t n) { return n ? next() % n : 0; }
};
