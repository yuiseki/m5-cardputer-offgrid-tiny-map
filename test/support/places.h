// Builds the file `/` searches, from the description in src/place_index.h.
#pragma once
#include <math.h>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

#include "../../src/place_index.h"

namespace mk {
struct Name { std::string key, latin, local; int score, kind, region; double lat, lon; };
inline void putn(std::string &o, uint64_t v, int n) { for (int i = 0; i < n; i++) o.push_back((char)(v >> (8 * i))); }
inline void txt(std::string &o, const std::string &s) { o.push_back((char)s.size()); o += s; }

// Written from the description in place_index.h
inline std::string build(std::vector<Name> v) {
  std::stable_sort(v.begin(), v.end(), [](const Name &a, const Name &b) { return a.key < b.key; });
  std::string blocks; uint32_t nb = 0;
  struct Up { std::string key; int score; uint32_t block; };
  std::vector<Up> level;
  const auto pack = [&](int lvl, size_t n, const std::function<std::string(size_t)> &enc, const std::function<Up(size_t)> &up) {
    std::vector<Up> out; std::string b; int count = 0; Up cur{};
    const auto flush = [&] { if (!count) return; std::string h; h.push_back((char)lvl); h.push_back((char)count); h += b; h.resize(PlaceIndex::BLOCK); blocks += h; cur.block = nb++; out.push_back(cur); b.clear(); count = 0; };
    for (size_t i = 0; i < n; i++) {
      const std::string e = enc(i); const Up u = up(i);
      if (2 + b.size() + e.size() > (size_t)PlaceIndex::BLOCK || count == 255) flush();
      if (!count) cur = u; else cur.score = std::max(cur.score, u.score);
      b += e; count++;
    }
    flush(); return out;
  };
  level = pack(0, v.size(), [&](size_t i) { const Name &n = v[i]; std::string e; putn(e, (uint64_t)n.score, 1); putn(e, (uint64_t)n.kind, 1); putn(e, (uint64_t)n.region, 2);
    putn(e, (uint64_t)(int64_t)lround(n.lat / 90 * 8388607), 3); putn(e, (uint64_t)(int64_t)lround(n.lon / 180 * 8388607), 3); txt(e, n.key); txt(e, n.latin); txt(e, n.local); return e; },
    [&](size_t i) { return Up{v[i].key, v[i].score, 0}; });
  for (int l = 1; level.size() > 1; l++) { const auto in = level; level = pack(l, in.size(), [&](size_t i) { std::string e; putn(e, (uint64_t)in[i].score, 1); putn(e, in[i].block, 4); txt(e, in[i].key); return e; }, [&](size_t i) { return in[i]; }); }
  std::string regions, a, c; txt(a, "Illinois, US"); txt(a, ""); txt(c, "Osaka, JP"); txt(c, "大阪府");
  putn(regions, 8, 4); putn(regions, 8 + a.size(), 4); regions += a + c;
  std::string h = "TPI1"; putn(h, nb, 4); putn(h, level[0].block, 4); putn(h, v.size(), 4); putn(h, 32 + blocks.size(), 4); putn(h, 2, 2); h.resize(32);
  return h + blocks + regions;
}
}  // namespace mk
