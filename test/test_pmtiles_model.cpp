// `src/pmtiles.cpp` against a plain model of the specification: a directory held
// in memory, searched entry by entry.
#include "../src/pmtiles.h"
#include "support/build.h"
#include "support/check.h"

static std::string gen(Rng &r, std::vector<mk::Entry> &es, int n) {
  uint64_t id = r.below(5), off = 0;
  for (int i = 0; i < n; i++) {
    const uint32_t len = 1 + r.below(90000), run = r.below(8) ? 1 + r.below(4) : 0;
    if (r.below(3) == 0) off = r.below(1u << 30) * 97ull;      // tiles are shared, so offsets also go back
    es.push_back({id, off, len, run});
    off += len; id += std::max(1u, run) + (r.below(3) ? 0 : r.below(100000));
  }
  return mk::directory(es);
}

// Answers `left` reads and then nothing: a card pulled during a lookup.
struct Pulled : ByteSource {
  const std::string &d; int left;
  Pulled(const std::string &s, int n) : d(s), left(n) {}
  uint64_t size() const override { return d.size(); }
  size_t read(uint64_t off, uint8_t *dst, size_t n) override {
    if (left-- <= 0 || off >= d.size()) return 0;
    n = std::min<size_t>(n, d.size() - (size_t)off); memcpy(dst, d.data() + off, n); return n;
  }
};

int main() {
  chk::watchdog(60);
  Rng r(3);
  SECTION("findEntry agrees with a linear search");
  for (int round = 0; round < 150; round++) {
    std::vector<mk::Entry> es;
    const std::string d = gen(r, es, 1 + (int)r.below(120)), g = mk::gzipStored(d), pad(r.below(600), 'x');
    const std::string a = pad + d, b = pad + g;
    MemSource sa((const uint8_t *)a.data(), a.size()), sb((const uint8_t *)b.data(), b.size());
    for (int q = 0; q < 60; q++) {
      const uint64_t id = r.below(4) ? es[r.below((uint32_t)es.size())].id + r.below(5) : r.below((uint32_t)es.back().id + 10);
      const mk::Entry *want = nullptr;
      for (auto &e : es) if (e.id <= id) want = &e;
      if (want && want->run && id >= want->id + want->run) want = nullptr;
      pmt::Entry e1, e2;
      const bool f1 = pmt::findEntry(sa, pad.size(), (uint32_t)d.size(), pmt::Comp::None, id, e1);
      const bool f2 = pmt::findEntry(sb, pad.size(), (uint32_t)g.size(), pmt::Comp::Gzip, id, e2);
      EQ(f1, want != nullptr); EQ(f2, want != nullptr);
      if (want && f1 && f2) { EQ(e1.offset, want->off); EQ(e1.length, want->len); EQ(e1.run_length, want->run); EQ(e2.offset, want->off); EQ(e2.length, want->len); }
    }
  }
  SECTION("a directory cut short finds nothing it cannot vouch for");
  {
    std::vector<mk::Entry> es; const std::string d = gen(r, es, 30);
    for (size_t k = 0; k < d.size(); k++) for (int i : {0, 7, 29}) {
      const std::vector<uint8_t> cut(d.begin(), d.begin() + (long)k);
      MemSource s(cut.data(), k); pmt::Entry e;
      if (pmt::findEntry(s, 0, (uint32_t)d.size(), pmt::Comp::None, es[(size_t)i].id, e))
        OK(e.offset == es[(size_t)i].off && e.length == es[(size_t)i].len);
    }
  }
  SECTION("a card pulled during a lookup never yields a wrong entry");
  {
    std::vector<mk::Entry> es; const std::string d = gen(r, es, 400);
    int found = 0;
    for (int left = 0; left < 60; left++) for (size_t i = 0; i < es.size(); i += 37) {
      Pulled s(d, left); pmt::Entry e;
      if (!pmt::findEntry(s, 0, (uint32_t)d.size(), pmt::Comp::None, es[i].id, e)) continue;
      found++; OK(e.offset == es[i].off && e.length == es[i].len);
    }
    OK(found > 0);
  }
  SECTION("zxyToTileId follows the Hilbert curve");
  for (int z = 0; z <= 4; z++) for (uint32_t x = 0; x < 1u << z; x++) for (uint32_t y = 0; y < 1u << z; y++)
    EQ(pmt::zxyToTileId((uint8_t)z, x, y), mk::tileId(z, x, y));
  for (int z = 5; z <= 8; z++) {                               // a bijection onto a block, neighbours one step apart
    const uint32_t n = 1u << z; std::vector<int> px(n * n, -1), py(n * n, -1);
    const uint64_t base = pmt::zxyToTileId((uint8_t)z, 0, 0); bool ok = true;
    for (uint32_t x = 0; x < n; x++) for (uint32_t y = 0; y < n; y++) {
      const uint64_t k = pmt::zxyToTileId((uint8_t)z, x, y) - base;
      if (k >= n * n || px[k] >= 0) { ok = false; continue; }
      px[k] = (int)x; py[k] = (int)y;
    }
    for (uint32_t k = 1; ok && k < n * n; k++) ok = std::abs(px[k] - px[k - 1]) + std::abs(py[k] - py[k - 1]) == 1;
    OK(ok);
  }
  SECTION("whole archives, root only and with leaves");
  for (size_t leaf : {0, 1, 3, 50}) {
    std::map<uint64_t, std::string> t;
    for (int z = 0; z <= 4; z++) for (uint32_t x = 0; x < 1u << z; x++) for (uint32_t y = 0; y < 1u << z; y++)
      if ((x * 7 + y * 3 + (unsigned)z) % 4) t[mk::tileId(z, x, y)] = std::to_string(z) + "/" + std::to_string(x) + "/" + std::to_string(y);
    const std::string a = mk::pmtiles(t, 4, leaf);
    MemSource s((const uint8_t *)a.data(), a.size()); pmt::Archive arc(s); OK(arc.open());
    for (int z = 0; z <= 5; z++) for (uint32_t x = 0; x < 1u << z; x++) for (uint32_t y = 0; y < 1u << z; y++) {
      uint64_t off = 0; uint32_t len = 0;
      const bool want = z <= 4 && (x * 7 + y * 3 + (unsigned)z) % 4 != 0, got = arc.locate((uint8_t)z, x, y, off, len);
      EQ(got, want);
      if (got && want) EQS(a.substr(off, len), std::to_string(z) + "/" + std::to_string(x) + "/" + std::to_string(y));
    }
  }
  return chk::done();
}
