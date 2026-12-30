// `src/inflate.cpp` against zlib: whatever zlib compresses must come back exact.
// The hand-made streams in test_inflate.cpp pin single features; this covers the
// combinations a real tile has, including references a full 32 KiB back.
#if !__has_include(<zlib.h>)
#include <stdio.h>
int main() { printf("SKIP test_inflate_zlib (zlib.h missing; apt install zlib1g-dev)\n"); return 77; }
#else
#include <zlib.h>

#include <vector>

#include "../src/inflate.h"
#include "support/check.h"

static std::string gz(const std::string &raw, int level, int strategy, int wbits) {
  z_stream z; memset(&z, 0, sizeof(z));
  deflateInit2(&z, level, Z_DEFLATED, wbits, 8, strategy);
  std::string o(deflateBound(&z, raw.size()) + 64, 0);
  z.next_in = (Bytef *)raw.data(); z.avail_in = (uInt)raw.size();
  z.next_out = (Bytef *)&o[0]; z.avail_out = (uInt)o.size();
  if (deflate(&z, Z_FINISH) != Z_STREAM_END) abort();
  o.resize(z.total_out); deflateEnd(&z);
  return o;
}
// Keeps only 32 KiB behind the write position, as the device does.
struct Ring : inf::Output {
  std::vector<uint8_t> w = std::vector<uint8_t>(32768); std::string all; long n = 0;
  bool put(uint8_t b) override { w[(size_t)n++ & 0x7FFF] = b; all.push_back((char)b); return true; }
  bool copy(unsigned d, unsigned l) override { if ((long)d > n) return false; while (l--) put(w[(size_t)(n - (long)d) & 0x7FFF]); return true; }
  long total() const override { return n; }
};
static std::string sample(Rng &r, int kind, size_t n) {
  std::string s;
  while (s.size() < n) switch (kind) {
    case 0: s.push_back((char)r.next()); break;                                  // incompressible
    case 1: s.append(1 + r.below(600), (char)r.below(3)); break;                 // long runs
    case 2: s += "tile" + std::to_string(r.below(50)); break;                    // text
    case 3: if (s.size() > 40 && r.below(3)) { const size_t d = 1 + r.below((uint32_t)std::min<size_t>(s.size(), 32768)); const size_t l = 3 + r.below(400); for (size_t i = 0; i < l; i++) s.push_back(s[s.size() - d]); }
            else { s.push_back((char)r.next()); }
            break;                                                               // references at every distance
    default: s.push_back((char)(r.below(20) ? 0 : r.next())); break;             // sparse
  }
  s.resize(n);
  return s;
}

int main() {
  chk::watchdog(120);
  Rng r(7);
  SECTION("round trip");
  int streams = 0;
  for (int kind = 0; kind < 5; kind++)
    for (size_t n : {0, 1, 2, 257, 258, 259, 4096, 32767, 32768, 32769, 70000, 200000})
      for (int level : {0, 1, 6, 9})
        for (int strategy : {Z_DEFAULT_STRATEGY, Z_HUFFMAN_ONLY, Z_RLE, Z_FIXED}) {
          const std::string raw = sample(r, kind, n), g = gz(raw, level, strategy, 15 + 16);
          inf::MemInput in((const uint8_t *)g.data(), g.size()); Ring out;
          const long k = inf::gunzip(in, out); streams++;
          if (!OK(k == (long)n && out.all == raw)) printf("  kind=%d n=%zu level=%d strategy=%d got=%ld\n", kind, n, level, strategy, k);
        }
  SECTION("a reference exactly 32768 back");
  std::string far = sample(r, 0, 32768); far += far.substr(0, 300);
  { // zlib itself stops at 32768-262, so write this one by hand: stored block, then a fixed-Huffman match.
    std::string d; d.push_back(0); d += std::string("\x00\x80\xff\x7f", 4); d += far.substr(0, 32768);
    uint32_t bits = 0; int nb = 0; auto put = [&](uint32_t v, int k) { for (int i = 0; i < k; i++) { bits |= ((v >> i) & 1) << nb; if (++nb == 8) { d.push_back((char)bits); bits = 0; nb = 0; } } };
    auto msb = [&](uint32_t v, int k) { while (k--) put((v >> k) & 1, 1); };
    put(1, 1); put(1, 2); msb(0xC5, 8); msb(29, 5); put(8191, 13); msb(0, 7); put(0, 7);   // length 258, distance 24577+8191
    inf::MemInput in((const uint8_t *)d.data(), d.size()); Ring out;
    EQ(inf::inflate(in, out), 32768 + 258); OK(out.all == far.substr(0, 32768 + 258));
  }
  SECTION("cut short anywhere is an error");
  const std::string raw = sample(r, 2, 3000), g = gz(raw, 9, Z_DEFAULT_STRATEGY, 31);
  for (size_t k = 0; k + 8 < g.size(); k++) { std::vector<uint8_t> dst(4000), src(g.begin(), g.begin() + (long)k); OK(inf::gunzipMem(src.data(), k, dst.data(), dst.size()) < 0); }
  SECTION("output exactly full, and one short");
  { std::vector<uint8_t> dst(raw.size()); EQ(inf::gunzipMem((const uint8_t *)g.data(), g.size(), dst.data(), dst.size()), raw.size()); OK(!memcmp(dst.data(), raw.data(), raw.size()));
    std::vector<uint8_t> small(raw.size() - 1); OK(inf::gunzipMem((const uint8_t *)g.data(), g.size(), small.data(), small.size()) < 0); }
  printf("  [info] %d streams compared with zlib\n", streams);
  return chk::done();
}
#endif
