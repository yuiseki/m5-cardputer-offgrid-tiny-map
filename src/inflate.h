// DEFLATE (RFC1951) / gzip (RFC1952) decompression. **Both input and output can be streamed**.
//
// PMTiles gzips both the directory and the tiles. The Cardputer has no PSRAM, and a
// Taito-ku z14 tile is 822KB compressed / 1.47MB decompressed, neither of which fits in RAM.
// So input is read sequentially from SD, and output is streamed to SD keeping a 32KB
// ring window. Directories are small, so we use the memory-to-memory bulk version for those.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace inf {

// **One 32 KiB window, reserved once and shared.**
//
// DEFLATE back-references reach 32768 bytes, so both the directory pass and
// the tile output need a window that size, and neither can use less. They
// never run at the same time -- a lookup finishes before its tile is
// decompressed -- so one window serves both.
//
// Allocating per use does not work on the device. Measured 2026-10-01 with
// everything else running: 62 KB free but a largest block of 31,732 bytes,
// 1036 short. Reserving two 32 KB windows does not work either; that was the
// same failure moved one step later. Reserve this at boot, while the heap is
// still whole, and hand it out.
//
// It is never given back: 32 KB in one piece does not come again. PNG tiles are
// decoded in it as well.
bool reserveWindow();              // true once the window is held
uint8_t *acquireWindow();          // the window, or nullptr if it is in use
void releaseWindow(uint8_t *w);    // give it back (ignores a pointer we do not own)

// Input: returns the next byte. -1 when exhausted.
// Optional bulk read hook avoids per-byte virtual dispatch on stored blocks.
struct Input {
  virtual ~Input() {}
  virtual int get() = 0;
  virtual size_t readBuf(uint8_t *dst, size_t maxN) {
    for (size_t i = 0; i < maxN; ++i) {
      const int c = get();
      if (c < 0) return i;
      dst[i] = (uint8_t)c;
    }
    return maxN;
  }
};

// Output: write 1 byte / bulk bytes / copy via a back-reference.
// DEFLATE distances are at most 32768, so implementations must retain at least
// the most recent 32768 bytes.
struct Output {
  virtual ~Output() {}
  virtual bool put(uint8_t b) = 0;
  virtual bool write(const uint8_t *p, size_t n) {
    for (size_t i = 0; i < n; ++i) {
      if (!put(p[i])) return false;
    }
    return true;
  }
  virtual bool copy(unsigned dist, unsigned len) = 0;
  virtual long total() const = 0;
};

// Memory input (sequential)
struct MemInput : Input {
  const uint8_t *p; size_t n, i = 0;
  MemInput(const uint8_t *d, size_t len) : p(d), n(len) {}
  int get() override { return i < n ? p[i++] : -1; }
  size_t readBuf(uint8_t *dst, size_t maxN) override {
    if (i >= n) return 0;
    const size_t k = (n - i < maxN) ? (n - i) : maxN;
    memcpy(dst, p + i, k);
    i += k;
    return k;
  }
};

// Memory output (for directories. Accumulates into dst. Back-references read from dst itself)
struct MemOutput : Output {
  uint8_t *dst; size_t cap, n = 0;
  MemOutput(uint8_t *d, size_t c) : dst(d), cap(c) {}
  bool put(uint8_t b) override { if (n >= cap) return false; dst[n++] = b; return true; }
  bool write(const uint8_t *p, size_t len) override {
    if (len > cap - n) return false;
    if (len) memcpy(dst + n, p, len);
    n += len;
    return true;
  }
  bool copy(unsigned dist, unsigned len) override {
    if (dist == 0 || dist > n || len > cap - n) return false;
    if (dist >= len) {
      memcpy(dst + n, dst + n - dist, len);
      n += len;
    } else if (dist == 1) {
      memset(dst + n, dst[n - 1], len);
      n += len;
    } else {
      uint8_t *d = dst + n;
      const uint8_t *s = d - dist;
      for (unsigned k = 0; k < len; k++) d[k] = s[k];
      n += len;
    }
    return true;
  }
  long total() const override { return (long)n; }
};

// Decompresses raw DEFLATE. Return value is the output byte count; negative is an error
long inflate(Input &in, Output &out);
// Strips the gzip wrapper (RFC1952) and decompresses
long gunzip(Input &in, Output &out);

// Memory-to-memory bulk version (a thin wrapper for directories). Negative is an error
long gunzipMem(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap);

inline bool isGzip(const uint8_t *p, size_t len) {
  return len >= 2 && p[0] == 0x1F && p[1] == 0x8B;
}

}  // namespace inf
