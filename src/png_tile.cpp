#include "png_tile.h"

#include <string.h>

namespace png {
namespace {

bool take(inf::Input &in, uint8_t *dst, uint32_t n) {
  while (n--) {
    const int c = in.get();
    if (c < 0) return false;
    *dst++ = (uint8_t)c;
  }
  return true;
}
bool skip(inf::Input &in, uint32_t n) {
  while (n--) if (in.get() < 0) return false;
  return true;
}
uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

// The image data is one zlib stream cut into IDAT chunks. Joins them back together
struct IdatInput : inf::Input {
  inf::Input &in;
  uint32_t left;                       // of the current chunk
  IdatInput(inf::Input &i, uint32_t n) : in(i), left(n) {}
  int get() override {
    while (!left) {
      uint8_t h[12];                   // CRC of the last chunk, then length and type of the next
      if (!take(in, h, sizeof(h)) || memcmp(h + 8, "IDAT", 4)) return -1;
      left = be32(h + 4);
    }
    left--;
    return in.get();
  }
};

// Receives the inflated bytes, undoes the row filters and hands rows out
struct Rows : inf::Output {
  uint8_t *win; long n = 0;
  int w, h, depth, type;
  int bpp, stride;                     // bytes per pixel (at least 1) and per row
  int y = 0, x = -1, filter = 0;       // x == -1: the next byte is the filter type
  uint8_t rows[2][MAX_W * 4] = {}, rgba[MAX_W * 4], pal[256][4] = {};
  uint8_t *cur = rows[0], *prev = rows[1];
  RowFn fn; void *ctx;

  bool put(uint8_t b) override {
    win[n++ & 0x7FFF] = b;
    if (y >= h) return true;           // trailing bytes are harmless
    if (x < 0) { filter = b; x = 0; return b <= 4; }
    const int a = x >= bpp ? cur[x - bpp] : 0, up = prev[x], c = x >= bpp ? prev[x - bpp] : 0;
    int p = 0;
    switch (filter) {
      case 1: p = a; break;
      case 2: p = up; break;
      case 3: p = (a + up) >> 1; break;
      case 4: {
        const int e = a + up - c, da = e > a ? e - a : a - e, db = e > up ? e - up : up - e, dc = e > c ? e - c : c - e;
        p = (da <= db && da <= dc) ? a : db <= dc ? up : c;
      } break;
      default: break;
    }
    cur[x++] = (uint8_t)(b + p);
    if (x == stride) emit();
    return true;
  }
  bool copy(unsigned dist, unsigned len) override {
    if ((long)dist > n) return false;
    while (len--) if (!put(win[(n - (long)dist) & 0x7FFF])) return false;
    return true;
  }
  long total() const override { return n; }

  void emit() {
    for (int i = 0; i < w; i++) {
      uint8_t *o = rgba + i * 4;
      const uint8_t *s = cur + i * bpp;
      o[3] = 255;
      switch (type) {
        case 2: memcpy(o, s, 3); break;
        case 6: memcpy(o, s, 4); break;
        case 4: o[0] = o[1] = o[2] = s[0]; o[3] = s[1]; break;
        default: {                     // gray or palette, possibly several pixels to a byte
          const int v = depth == 8 ? *s : (cur[i * depth / 8] >> (8 - depth - i * depth % 8)) & ((1 << depth) - 1);
          if (type == 3) memcpy(o, pal[v], 4);
          else o[0] = o[1] = o[2] = (uint8_t)(v * 255 / ((1 << depth) - 1));
        } break;
      }
    }
    fn(y++, rgba, w, ctx);
    uint8_t *t = cur; cur = prev; prev = t;
    x = -1;
  }
};

}  // namespace

Result decode(inf::Input &in, uint8_t *window, RowFn row, void *ctx) {
  uint8_t b[33];                       // signature, then the whole IHDR chunk
  if (!take(in, b, sizeof(b)) || memcmp(b, "\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16)) return Result::Corrupt;
  const uint32_t w = be32(b + 16), h = be32(b + 20);
  const int depth = b[24], type = b[25];
  static const uint8_t channels[7] = {1, 0, 3, 1, 2, 0, 4};
  if (!w || !h || type > 6 || !channels[type]) return Result::Corrupt;
  const bool depthOk = depth == 8 || ((type == 0 || type == 3) && (depth == 1 || depth == 2 || depth == 4));
  if (w > (uint32_t)MAX_W || h > 4096 || !depthOk || b[28]) return Result::Unsupported;

  Rows out;
  for (int i = 0; i < 256; i++) out.pal[i][3] = 255;
  for (;;) {
    uint8_t c[8];
    if (!take(in, c, sizeof(c))) return Result::Corrupt;
    const uint32_t len = be32(c);
    if (!memcmp(c + 4, "IDAT", 4)) {
      IdatInput z(in, len);
      if ((z.get() & 0x0F) != 8 || z.get() < 0) return Result::Corrupt;   // zlib header: method 8 = deflate
      out.win = window; out.w = (int)w; out.h = (int)h; out.depth = depth; out.type = type;
      out.bpp = channels[type]; out.stride = ((int)w * channels[type] * depth + 7) / 8;
      out.fn = row; out.ctx = ctx;
      return inf::inflate(z, out) >= 0 && out.y == out.h ? Result::Ok : Result::Corrupt;
    }
    if (!memcmp(c + 4, "PLTE", 4)) {
      if (len > 768 || len % 3) return Result::Corrupt;
      for (uint32_t i = 0; i < len / 3; i++) if (!take(in, out.pal[i], 3)) return Result::Corrupt;
    } else if (!memcmp(c + 4, "tRNS", 4) && type == 3) {
      if (len > 256) return Result::Corrupt;
      for (uint32_t i = 0; i < len; i++) if (!take(in, &out.pal[i][3], 1)) return Result::Corrupt;
    } else if (!skip(in, len)) return Result::Corrupt;
    if (!skip(in, 4)) return Result::Corrupt;          // CRC
  }
}

}  // namespace png
