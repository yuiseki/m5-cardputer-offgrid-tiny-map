// Builders for the binary formats the firmware reads: MVT, gzip, PMTiles.
// Written from the specifications and sharing no code with src/.
#pragma once
#include <stdint.h>

#include <map>
#include <string>
#include <vector>

namespace mk {

inline void varint(std::string &o, uint64_t v) {
  do { uint8_t b = v & 0x7F; v >>= 7; if (v) b |= 0x80; o.push_back((char)b); } while (v);
}
inline void key(std::string &o, uint32_t field, uint32_t wire) { varint(o, ((uint64_t)field << 3) | wire); }
inline void bytes(std::string &o, uint32_t field, const std::string &v) { key(o, field, 2); varint(o, v.size()); o += v; }
inline void num(std::string &o, uint32_t field, uint64_t v) { key(o, field, 0); varint(o, v); }
inline uint32_t zz(int32_t v) { return ((uint32_t)v << 1) ^ (uint32_t)(v >> 31); }

// ---- MVT ----
enum { POINT = 1, LINE = 2, POLYGON = 3 };
struct P { int32_t x, y; };

inline std::string geom(int type, const std::vector<std::vector<P>> &parts) {
  std::string g;
  int32_t x = 0, y = 0;
  auto pt = [&](P p) { varint(g, zz(p.x - x)); varint(g, zz(p.y - y)); x = p.x; y = p.y; };
  for (auto &part : parts) {
    varint(g, 1 | (1u << 3));
    pt(part[0]);
    if (part.size() > 1) {
      varint(g, 2 | ((uint32_t)(part.size() - 1) << 3));
      for (size_t i = 1; i < part.size(); i++) pt(part[i]);
    }
    if (type == POLYGON) varint(g, 7 | (1u << 3));
  }
  return g;
}

struct Layer {
  std::string name, feats;
  std::vector<std::string> keys, vals;
  explicit Layer(std::string n) : name(std::move(n)) {}
  static uint32_t idx(std::vector<std::string> &v, const std::string &s) {
    for (size_t i = 0; i < v.size(); i++) if (v[i] == s) return (uint32_t)i;
    v.push_back(s);
    return (uint32_t)v.size() - 1;
  }
  static std::string str(const std::string &s) { std::string v; bytes(v, 1, s); return v; }
  static std::string integer(uint64_t n) { std::string v; num(v, 4, n); return v; }
  // tags: key -> encoded Value message
  Layer &add(int type, const std::vector<std::vector<P>> &parts, const std::map<std::string, std::string> &tags = {}) {
    std::string t, f;
    for (auto &kv : tags) { varint(t, idx(keys, kv.first)); varint(t, idx(vals, kv.second)); }
    if (!t.empty()) bytes(f, 2, t);
    num(f, 3, (uint64_t)type);
    bytes(f, 4, geom(type, parts));
    bytes(feats, 2, f);
    return *this;
  }
  Layer &rect(int x0, int y0, int x1, int y1, const std::map<std::string, std::string> &tags = {}) {
    return add(POLYGON, {{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}}, tags);
  }
  std::string enc() const {
    std::string l;
    bytes(l, 1, name);
    l += feats;
    for (auto &k : keys) bytes(l, 3, k);
    for (auto &v : vals) bytes(l, 4, v);
    num(l, 5, 4096);
    num(l, 15, 2);
    return l;
  }
};
inline std::string tile(const std::vector<Layer> &ls) {
  std::string t;
  for (auto &l : ls) bytes(t, 3, l.enc());
  return t;
}

// ---- gzip with stored blocks, so no compressor is needed ----
inline std::string gzipStored(const std::string &raw) {
  std::string g("\x1f\x8b\x08\0\0\0\0\0\0\x03", 10);
  size_t o = 0;
  do {
    const size_t n = raw.size() - o < 65535 ? raw.size() - o : 65535;
    g.push_back(o + n == raw.size() ? 1 : 0);
    g.push_back((char)(n & 0xFF)); g.push_back((char)(n >> 8));
    g.push_back((char)(~n & 0xFF)); g.push_back((char)((~n >> 8) & 0xFF));
    g.append(raw, o, n);
    o += n;
  } while (o < raw.size());
  g.append(8, 0);
  return g;
}

// ---- PNG ----
// w x h in two colours, green with a red top-left pixel. CRCs are left at zero;
// the inflated size is what the decoder checks.
inline std::string png(int w, int h) {
  auto chunk = [](const char *type, const std::string &d) {
    std::string o; for (int i = 3; i >= 0; i--) o += (char)(d.size() >> (8 * i));
    return o + type + d + std::string(4, 0);
  };
  std::string hd; for (int v : {w, h}) for (int i = 3; i >= 0; i--) hd += (char)(v >> (8 * i));
  hd += std::string("\x01\x03\0\0\0", 5);
  std::string raw; for (int y = 0; y < h; y++) raw += std::string(1 + (size_t)(w + 7) / 8, 0);
  raw[1] = (char)0x80;
  std::string z = gzipStored(raw); z = "\x78\x01" + z.substr(10, z.size() - 18) + std::string(4, 0);
  return std::string("\x89PNG\r\n\x1a\n", 8) + chunk("IHDR", hd) + chunk("PLTE", std::string("\0\xff\0\xff\0\0", 6)) + chunk("IDAT", z) + chunk("IEND", "");
}

// ---- PMTiles ----
struct Entry { uint64_t id, off; uint32_t len, run; };
inline std::string directory(const std::vector<Entry> &es) {
  std::string d;
  varint(d, es.size());
  uint64_t prev = 0;
  for (auto &e : es) { varint(d, e.id - prev); prev = e.id; }
  for (auto &e : es) varint(d, e.run);
  for (auto &e : es) varint(d, e.len);
  for (size_t i = 0; i < es.size(); i++)
    varint(d, i && es[i].off == es[i - 1].off + es[i - 1].len ? 0 : es[i].off + 1);
  return d;
}

// Tile id by walking the Hilbert curve one step at a time (slow, and written
// differently from src/pmtiles.cpp on purpose). Good for small z.
inline uint64_t tileId(int z, uint32_t x, uint32_t y) {
  uint64_t base = 0;
  for (int i = 0; i < z; i++) base += 1ull << (2 * i);
  for (uint64_t d = 0; d < (1ull << (2 * z)); d++) {
    uint64_t t = d, tx = 0, ty = 0;
    for (uint64_t s = 1; s < (1ull << z); s *= 2) {
      const uint64_t rx = 1 & (t / 2), ry = 1 & (t ^ rx);
      if (ry == 0) {
        if (rx == 1) { tx = s - 1 - tx; ty = s - 1 - ty; }
        std::swap(tx, ty);
      }
      tx += s * rx; ty += s * ry; t /= 4;
    }
    if (tx == x && ty == y) return base + d;
  }
  return ~0ull;
}

// tiles: id -> tile bytes (stored as given). leafSize 0 = everything in the root.
inline std::string pmtiles(const std::map<uint64_t, std::string> &tiles, int maxZoom, size_t leafSize = 0) {
  std::string data;
  std::vector<Entry> es;
  for (auto &kv : tiles) { es.push_back({kv.first, data.size(), (uint32_t)kv.second.size(), 1}); data += kv.second; }
  std::string leaves, root;
  if (leafSize) {
    std::vector<Entry> r;
    for (size_t i = 0; i < es.size(); i += leafSize) {
      const std::string l = gzipStored(directory({es.begin() + (long)i, es.begin() + (long)std::min(es.size(), i + leafSize)}));
      r.push_back({es[i].id, leaves.size(), (uint32_t)l.size(), 0});
      leaves += l;
    }
    root = gzipStored(directory(r));
  } else {
    root = gzipStored(directory(es));
  }
  std::string h(127, 0);
  h.replace(0, 8, "PMTiles\x03");
  auto u64 = [&](size_t o, uint64_t v) { for (int i = 0; i < 8; i++) h[o + (size_t)i] = (char)(v >> (8 * i)); };
  u64(8, 127); u64(16, root.size());
  u64(40, 127 + root.size()); u64(48, leaves.size());
  u64(56, 127 + root.size() + leaves.size()); u64(64, data.size());
  h[97] = 2; h[98] = 2; h[99] = 1; h[100] = 0; h[101] = (char)maxZoom;
  return h + root + leaves + data;
}

}  // namespace mk
