// A host stand-in for the parts of Arduino-ESP32 this firmware touches.
//
// The point is to compile src/*.cpp **unmodified**, main.cpp included, and drive
// it from a test. Two rules keep that honest:
//
//   1. Where the real library has a sharp edge the firmware depends on, the fake
//      has the same edge (see SD.h: rename onto an existing file fails, opening
//      for write in a missing directory fails). A forgiving fake hides bugs.
//   2. The clock is virtual. delay() advances it and returns at once, so a
//      15-second Wi-Fi timeout costs nothing and runs the same every time.
#pragma once

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <deque>
#include <string>
#include <vector>

using std::max;
using std::min;
typedef bool boolean;

// ---- Clock ---------------------------------------------------------------
namespace fake {
inline uint64_t nowMs = 0;
inline long long epoch = 0;          // what time() reports at nowMs == epochAtMs
inline uint64_t epochAtMs = 0;
inline long long unixNow() { return epoch + (long long)((nowMs - epochAtMs) / 1000); }
inline void setUnix(long long t) { epoch = t; epochAtMs = nowMs; }
}  // namespace fake

inline uint32_t millis() { return (uint32_t)fake::nowMs; }
inline void delay(uint32_t ms) { fake::nowMs += ms; }
inline void delayMicroseconds(uint32_t) {}
inline void configTime(long sec, int, const char *, const char * = nullptr, const char * = nullptr) {
  setenv("TZ", sec ? "XXX-1" : "UTC0", 1);   // overwrites TZ, as the real one does
  tzset();
}

// ---- GPIO ----------------------------------------------------------------
enum { INPUT = 1, OUTPUT = 3, INPUT_PULLUP = 5 };
enum { LOW = 0, HIGH = 1 };
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
inline int digitalRead(int) { return 1; }

// ---- String --------------------------------------------------------------
class String {
 public:
  String() {}
  String(const char *s) : s_(s ? s : "") {}
  explicit String(const std::string &s) : s_(s) {}
  unsigned length() const { return (unsigned)s_.size(); }
  const char *c_str() const { return s_.c_str(); }
  char operator[](unsigned i) const { return i < s_.size() ? s_[i] : 0; }
  bool operator==(const String &o) const { return s_ == o.s_; }
  bool operator==(const char *o) const { return s_ == o; }
  String &operator+=(const String &o) { s_ += o.s_; return *this; }
  friend String operator+(const String &a, const String &b) { return String(a.s_ + b.s_); }
  bool startsWith(const char *p) const { return s_.compare(0, strlen(p), p) == 0; }
  int indexOf(char c) const { const size_t p = s_.find(c); return p == std::string::npos ? -1 : (int)p; }
  String substring(unsigned a) const { return a > s_.size() ? String() : String(s_.substr(a)); }
  String substring(unsigned a, unsigned b) const {
    if (a > b) std::swap(a, b);
    return a > s_.size() ? String() : String(s_.substr(a, b - a));
  }
  bool endsWith(const char *p) const {
    const size_t n = strlen(p);
    return s_.size() >= n && s_.compare(s_.size() - n, n, p) == 0;
  }
  void remove(unsigned i) { if (i < s_.size()) s_.erase(i); }
  long toInt() const { return atol(s_.c_str()); }
  void trim() {                      // both ends, any isspace(), like the real one
    size_t a = 0, b = s_.size();
    while (a < b && isspace((unsigned char)s_[a])) a++;
    while (b > a && isspace((unsigned char)s_[b - 1])) b--;
    s_ = s_.substr(a, b - a);
  }

 private:
  std::string s_;
};

// ---- Print / Stream ------------------------------------------------------
class Print {
 public:
  virtual ~Print() {}
  virtual size_t write(const uint8_t *p, size_t n) = 0;
  virtual size_t write(uint8_t b) { return write(&b, 1); }
  size_t print(const char *s) { return write((const uint8_t *)s, strlen(s)); }
  size_t print(const String &s) { return print(s.c_str()); }
  size_t println(const char *s = "") { return print(s) + print("\r\n"); }
  size_t println(const String &s) { return println(s.c_str()); }
  size_t printf(const char *f, ...) __attribute__((format(printf, 2, 3))) {
    va_list ap;
    va_start(ap, f);
    va_list ap2;
    va_copy(ap2, ap);
    const int n = vsnprintf(nullptr, 0, f, ap);
    va_end(ap);
    std::vector<char> b((size_t)n + 1);
    vsnprintf(b.data(), b.size(), f, ap2);
    va_end(ap2);
    return write((const uint8_t *)b.data(), (size_t)n);
  }
};

class Stream : public Print {
 public:
  virtual int available() = 0;
  virtual int read() = 0;
  virtual void flush() {}
  size_t readBytesUntil(char end, char *out, size_t n) {
    size_t k = 0;
    while (k < n) {
      const int c = read();
      if (c < 0 || (char)c == end) break;
      out[k++] = (char)c;
    }
    return k;
  }
  String readStringUntil(char end) {
    std::string s;
    for (int c = read(); c >= 0 && (char)c != end; c = read()) s += (char)c;
    return String(s);
  }
};

// ---- Serial ports --------------------------------------------------------
class FakeSerial : public Stream {
 public:
  std::deque<uint8_t> in;
  std::string out;
  bool plugged = false;
  void begin(unsigned long) {}
  void setTxTimeoutMs(uint32_t) {}
  bool isPlugged() const { return plugged; }
  int available() override { return (int)in.size(); }
  int read() override {
    if (in.empty()) return -1;
    const int c = in.front();
    in.pop_front();
    return c;
  }
  using Print::write;
  size_t write(const uint8_t *p, size_t n) override { out.append((const char *)p, n); return n; }
};
inline FakeSerial Serial;

#define SERIAL_8N1 0
namespace fake {
inline uint32_t gpsBaud = 0;         // the rate the attached GPS talks at; 0 = none attached
inline std::deque<uint8_t> gpsRx;
}  // namespace fake

class HardwareSerial : public Stream {
 public:
  explicit HardwareSerial(int) {}
  void begin(uint32_t baud, int, int, int) { baud_ = baud; }
  void end() { baud_ = 0; }
  int available() override { return ok() ? (int)fake::gpsRx.size() : 0; }
  int read() override {
    if (!ok() || fake::gpsRx.empty()) return -1;
    const int c = fake::gpsRx.front();
    fake::gpsRx.pop_front();
    return c;
  }
  using Print::write;
  size_t write(const uint8_t *, size_t n) override { return n; }

 private:
  bool ok() const { return baud_ && baud_ == fake::gpsBaud; }
  uint32_t baud_ = 0;
};

// ---- Chip ----------------------------------------------------------------
#define MALLOC_CAP_8BIT 0
namespace fake { inline uint32_t largestBlock = 69000; }
inline size_t heap_caps_get_largest_free_block(int) { return fake::largestBlock; }
inline unsigned uxTaskGetStackHighWaterMark(void *) { return 8192; }   // the host cannot measure the board's stack
// Only what goes through heap_caps_* is metered; tlsHeap is what is left of it.
#define MALLOC_CAP_INTERNAL 0
namespace fake { inline long tlsHeap = 1 << 30; }
inline void *heap_caps_calloc(size_t n, size_t size, int) {
  const size_t b = n * size;
  if (b > fake::largestBlock || (long)b > fake::tlsHeap) return nullptr;
  size_t *p = (size_t *)calloc(1, b + 16);
  *p = b; fake::tlsHeap -= (long)b;
  return p + 2;
}
inline void heap_caps_free(void *q) {
  if (!q) return;
  size_t *p = (size_t *)q - 2;
  fake::tlsHeap += (long)*p; free(p);
}
typedef void *TaskHandle_t;
inline TaskHandle_t xTaskGetCurrentTaskHandle() { static int loopTask; return &loopTask; }
struct FakeEsp {
  uint32_t getFreeHeap() const { return 120000; }
  uint32_t getPsramSize() const { return 0; }
};
inline FakeEsp ESP;
