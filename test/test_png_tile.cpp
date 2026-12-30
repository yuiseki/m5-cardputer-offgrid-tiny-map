// `src/png_tile.cpp`: every colour type and filter, against images built here
// with zlib, plus damaged input. Runs in the caller's window and nothing else.
#if !__has_include(<zlib.h>)
#include <stdio.h>
int main() { printf("SKIP test_png_tile (zlib.h missing; apt install zlib1g-dev)\n"); return 77; }
#else
#include <zlib.h>

#include <memory>
#include <vector>

#include "../src/png_tile.h"
#include "support/check.h"

typedef std::vector<uint8_t> Bytes;
static void chunk(std::string &o, const char *type, const std::string &d) {
  auto be = [&](uint32_t v) { for (int i = 3; i >= 0; i--) o += (char)(v >> (8 * i)); };
  be((uint32_t)d.size()); const std::string t = type + d; o += t; be((uint32_t)crc32(0, (const Bytef *)t.data(), (uInt)t.size()));
}
static int paeth(int a, int b, int c) { const int p = a + b - c, x = abs(p - a), y = abs(p - b), z = abs(p - c); return x <= y && x <= z ? a : y <= z ? b : c; }
struct Img { int w, h, depth, type; std::string raw, pal, trns; };        // raw: unfiltered rows
static int channels(int t) { return t == 2 ? 3 : t == 6 ? 4 : t == 4 ? 2 : 1; }
static int strideOf(const Img &m) { return (m.w * channels(m.type) * m.depth + 7) / 8; }
// filter 0-4, or 5 to change every row. idat: bytes per IDAT chunk
static std::string encode(const Img &m, int filter, size_t idat, int interlace = 0) {
  const int st = strideOf(m), bpp = channels(m.type);
  std::string f;
  for (int y = 0; y < m.h; y++) {
    const int k = filter == 5 ? y % 5 : filter; f += (char)k;
    for (int x = 0; x < st; x++) {
      auto at = [&](int xx, int yy) { return xx < 0 || yy < 0 ? 0 : (int)(uint8_t)m.raw[(size_t)(yy * st + xx)]; };
      const int a = at(x - bpp, y), b = at(x, y - 1), c = y && x >= bpp ? at(x - bpp, y - 1) : 0;
      f += (char)(at(x, y) - (k == 1 ? a : k == 2 ? b : k == 3 ? (a + b) / 2 : k == 4 ? paeth(a, b, c) : 0));
    }
  }
  uLongf n = compressBound((uLong)f.size()); std::string z(n, 0); compress2((Bytef *)&z[0], &n, (const Bytef *)f.data(), (uLong)f.size(), 9); z.resize(n);
  std::string o("\x89PNG\r\n\x1a\n", 8), h;
  for (int v : {m.w, m.h}) for (int i = 3; i >= 0; i--) h += (char)(v >> (8 * i));
  h += (char)m.depth; h += (char)m.type; h += '\0'; h += '\0'; h += (char)interlace;
  chunk(o, "IHDR", h); chunk(o, "tEXt", "Software\0x"); if (m.pal.size()) chunk(o, "PLTE", m.pal); if (m.trns.size()) chunk(o, "tRNS", m.trns);
  for (size_t i = 0; i < z.size(); i += idat) chunk(o, "IDAT", z.substr(i, idat));
  chunk(o, "IEND", ""); return o;
}
struct Got { std::string rgba; int rows = 0; bool order = true; };
static png::Result run(const std::string &p, Got &g) {
  std::unique_ptr<uint8_t[]> win(new uint8_t[32768]), src(new uint8_t[p.size()]); memcpy(src.get(), p.data(), p.size());
  inf::MemInput in(src.get(), p.size());
  return png::decode(in, win.get(), [](int y, const uint8_t *c, int w, void *x) { Got &t = *(Got *)x; t.order &= y == t.rows++; t.rgba.append((const char *)c, (size_t)w * 4); }, &g);
}
static std::string expect(const Img &m) {
  std::string o; const int st = strideOf(m), ch = channels(m.type);
  for (int y = 0; y < m.h; y++) for (int x = 0; x < m.w; x++) {
    const uint8_t *row = (const uint8_t *)m.raw.data() + y * st; int r, g, b, a = 255;
    if (m.type == 2 || m.type == 6) { r = row[x * ch]; g = row[x * ch + 1]; b = row[x * ch + 2]; if (ch == 4) a = row[x * 4 + 3]; }
    else if (m.type == 4) { r = g = b = row[x * 2]; a = row[x * 2 + 1]; }
    else {
      int v = 0; for (int i = 0; i < m.depth; i++) { const int bit = x * m.depth + i; v = v * 2 + ((row[bit / 8] >> (7 - bit % 8)) & 1); }
      if (m.type == 0) r = g = b = v * 255 / ((1 << m.depth) - 1);
      else { const bool in = (size_t)v * 3 < m.pal.size(); auto at = [&](int k) { return in ? (int)(uint8_t)m.pal[(size_t)(v * 3 + k)] : 0; }; r = at(0); g = at(1); b = at(2); if ((size_t)v < m.trns.size()) a = (uint8_t)m.trns[(size_t)v]; }
    }
    for (int c : {r, g, b, a}) o += (char)c;
  }
  return o;
}
static Img make(Rng &r, int w, int h, int type, int depth) {
  Img m{w, h, depth, type, "", "", ""};
  for (int i = 0, n = strideOf(m) * h; i < n; i++) m.raw += (char)(r.below(3) ? i / 7 : r.next());
  if (type == 3) { for (int i = 0; i < (1 << depth) * 3; i++) m.pal += (char)r.next(); for (int i = 0; i < (1 << depth) / 2; i++) m.trns += (char)r.next(); }
  return m;
}

int main() {
  chk::watchdog(60); Rng r(5);
  SECTION("every colour type, depth, filter and chunk size");
  static const int kinds[][2] = {{0, 1}, {0, 2}, {0, 4}, {0, 8}, {2, 8}, {3, 1}, {3, 2}, {3, 4}, {3, 8}, {4, 8}, {6, 8}};
  for (auto &k : kinds) for (int w : {1, 7, 256}) for (int f = 0; f <= 5; f++) for (size_t idat : {(size_t)1, (size_t)8192}) {
    if (idat == 1 && w == 256) continue;
    const Img m = make(r, w, w == 256 ? 256 : 9, k[0], k[1]); Got g;
    const bool ok = run(encode(m, f, idat), g) == png::Result::Ok && g.order && g.rows == m.h && g.rgba == expect(m);
    if (!OK(ok)) printf("  type=%d depth=%d w=%d filter=%d idat=%zu\n", k[0], k[1], w, f, idat);
  }
  SECTION("what it does not do, it says");
  { Got g; Img m = make(r, 257, 2, 6, 8); OK(run(encode(m, 0, 999), g) == png::Result::Unsupported);
    m = make(r, 8, 8, 2, 8); OK(run(encode(m, 0, 999, 1), g) == png::Result::Unsupported);
    std::string s = encode(m, 0, 999); s[24] = 16; OK(run(s, g) == png::Result::Unsupported); EQ(g.rows, 0); }
  SECTION("cut short anywhere is an error");
  const Img m = make(r, 20, 20, 6, 8); const std::string p = encode(m, 5, 100);
  for (size_t n = 0; n + 40 < p.size(); n++) { Got g; OK(run(p.substr(0, n), g) == png::Result::Corrupt); OK(g.rows <= 20); }
  OK([&] { Got g; return run("<html>captive portal</html>" + std::string(200, ' '), g) == png::Result::Corrupt; }());
  SECTION("damaged input never crashes");
  const std::string q = encode(make(r, 30, 30, 3, 4), 5, 60);
  for (int i = 0; i < 20000; i++) {
    std::string s = i & 1 ? p : q; for (uint32_t k = 1 + r.below(4); k--;) s[r.below((uint32_t)s.size())] = (char)r.next();
    Got g; run(s, g); if (g.rows > 4096) OK(!"too many rows");
  }
  return chk::done();
}
#endif
