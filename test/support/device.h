// The whole firmware, on the host.
//
// This includes src/main.cpp itself, so a test can press keys, send serial
// commands, run loop(), and look at the screen, the card and NVS afterwards --
// and, because it is one translation unit, at main.cpp's own variables too.
//
// Each scenario runs in a forked child. The firmware keeps its state in statics,
// as firmware does, and a fork is the only reset that cannot forget one. It also
// means a crash or a hang is one failed scenario, not a dead test run.
#pragma once
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>

#include "../fakes/M5Cardputer.h"
#include "build.h"
#include "check.h"

namespace fake {
inline time_t timeNow(time_t *t) { const time_t v = (time_t)unixNow(); if (t) *t = v; return v; }
inline int setTime(const struct timeval *tv, const void *) { setUnix(tv->tv_sec); return 0; }
}  // namespace fake
#define time(x) fake::timeNow(x)
#define settimeofday(a, b) fake::setTime(a, b)
#include "../../src/main.cpp"
#undef time
#undef settimeofday

namespace dev {

inline int scenarios = 0;
inline void scenario(const char *name, void (*body)()) {
  scenarios++;
  fflush(stdout);
  int fd[2];
  if (pipe(fd)) abort();
  const pid_t pid = fork();
  if (pid == 0) {
    chk::checks = chk::fails = 0;
    SECTION(name);
    chk::watchdog(60);
    setenv("TZ", "UTC0", 1);           // the chip boots in UTC, whatever this machine is set to
    tzset();
    body();
    const int r[2] = {chk::checks, chk::fails};
    if (write(fd[1], r, sizeof(r)) != (ssize_t)sizeof(r)) _exit(4);
    fflush(stdout);
    exit(0);                           // not _exit: lets LeakSanitizer have its say
  }
  close(fd[1]);
  int r[2] = {0, 0}, st = 0;
  const bool got = read(fd[0], r, sizeof(r)) == (ssize_t)sizeof(r);
  close(fd[0]);
  waitpid(pid, &st, 0);
  chk::checks += r[0];
  chk::fails += r[1];
  if (!got || !WIFEXITED(st) || WEXITSTATUS(st)) {
    chk::fails++;
    printf("  NG [%s] did not finish (%s %d)\n", name, WIFSIGNALED(st) ? "signal" : "exit",
           WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st));
  } else if (!r[0]) {
    chk::fails++;
    printf("  NG [%s] checked nothing\n", name);
  }
}

inline const std::string PNG = std::string("\x89PNG\r\n\x1a\n", 8) + std::string(200, 'p');
inline void online() {
  fake::aps = {{"home", "secret pass", "AA:BB:CC:00:00:01", -50}};
  fake::web = [](const std::string &) { return fake::Reply{200, PNG}; };
}
// A device that already knows its network, so boot goes straight to the map.
inline void boot(bool sd = true, bool wifi = true) {
  fake::card.inserted = sd;
  if (wifi) {
    online();
    fake::nvs["wifi"] = {{"n", "1"}, {"s0", "home"}, {"p0", "secret pass"}};
  }
  setup();
}
inline void tick(int n = 1) { while (n--) loop(); }
// Runs loop() until every queued key is handled and the screen has caught up.
inline void settle() {
  for (int i = 0; i < 2000 && (!fake::keys.empty() || (dirty && screenSleepAwake(&gScreen))); i++) loop();
  tick(2);
}
inline void type(const std::string &s) {
  for (char c : s) { FakeKeyboard::State k; k.word = {c}; fake::keys.push_back(k); }
  settle();
}
inline void enter() { FakeKeyboard::State k; k.enter = true; fake::keys.push_back(k); settle(); }
inline void del() { FakeKeyboard::State k; k.del = true; fake::keys.push_back(k); settle(); }
inline void ex(const std::string &c) { type(":" + c); enter(); }

inline void sendLine(const std::string &c) { for (char ch : c + "\n") Serial.in.push_back((uint8_t)ch); }
// Sends one host command and returns what came back for it.
inline std::string cmd(const std::string &c) {
  settle();
  Serial.out.clear();
  sendLine(c);
  serialPoll();
  std::string r = Serial.out;
  settle();
  return r;
}
inline bool contains(const std::string &h, const std::string &n) { return h.find(n) != std::string::npos; }
inline bool onScreen(const std::string &s) {
  for (auto &t : fake::shown) if (contains(t.s, s)) return true;
  return false;
}
inline std::string screenText() {
  std::string r;
  for (auto &t : fake::shown) r += t.s + "\n";
  return r;
}
inline int pngFiles(const std::string &under = "/tiles/") {
  int n = 0;
  for (auto &kv : fake::card.nodes)
    if (!kv.second->dir && kv.first.compare(0, under.size(), under) == 0) n++;
  return n;
}
// Adds "$...*hh" framing with a computed checksum.
inline std::string nmea(const std::string &body) {
  uint8_t x = 0;
  for (char c : body) x ^= (uint8_t)c;
  char t[8];
  snprintf(t, sizeof(t), "*%02X", x);
  return "$" + body + t;
}
inline std::string gga(double lat, double lon, int q = 1, int sats = 9) {
  char b[120];
  const double a = fabs(lat), o = fabs(lon);
  snprintf(b, sizeof(b), "GNGGA,234420.00,%02d%08.5f,%c,%03d%08.5f,%c,%d,%02d,0.9,35.4,M,39.0,M,,", (int)a,
           (a - (int)a) * 60, lat < 0 ? 'S' : 'N', (int)o, (o - (int)o) * 60, lon < 0 ? 'W' : 'E', q, sats);
  return nmea(b);
}

}  // namespace dev
