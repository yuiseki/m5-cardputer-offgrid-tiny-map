// Damaged input. Cards get pulled out, copies get cut short, and vtile.h promises
// "never crashes on a corrupted tile". Every decoder is fed truncated, altered
// and forged input here; the only wrong answers are a crash, an out-of-range
// access (run with SAN=1) and never coming back.
#include <map>
#include <memory>

#include "../src/pmtiles.h"
#include "../src/inflate.h"
#include "../src/vtile.h"
#include "../src/vtrender.h"
#include "support/build.h"
#include "support/check.h"

static const char *const LAYERS[] = {"landcover", "landuse", "park", "water", "waterway", "building", "transportation", "boundary"};
struct ReadAll : vtile::Sink {
  long parts = 0, bad = 0;
  bool wantTags() override { return true; }
  void feature(vtile::GeomType, const vtile::Tags &t) override {
    char b[24]; t.str("class", b, sizeof(b)); t.str("name", b, 5); t.num("rank", 0); t.num("missing", 0);
  }
  void part(const vtile::Pt *p, int n, vtile::GeomType, bool) override {
    parts++; if (n < 1 || n > vtile::VTILE_MAX_RING) bad++;
    volatile int32_t s = p[0].x; s = p[n - 1].y; (void)s;
  }
};
static void feed(const std::string &t) {
  std::unique_ptr<uint8_t[]> exact(new uint8_t[t.size() + 0]);        // exact size: one byte over is caught
  memcpy(exact.get(), t.data(), t.size());
  MemSource s(exact.get(), t.size());
  ReadAll all; vtile::walk(s, all); OK(all.bad == 0);
  std::vector<uint16_t> fb(48 * 32); std::vector<uint8_t> prio(48 * 32);
  VtRender r(fb.data(), 48, 32); r.setView(0, -8, 48);
  for (auto l : LAYERS) r.renderLayer(s, l);
  r.setPriorityPlane(prio.data()); r.renderLayers(s, LAYERS, 8);
}
static std::string sampleTile() {
  mk::Layer w("water"), t("transportation"), l("landcover"), p("place");
  w.add(mk::POLYGON, {{{0, 0}, {4096, 0}, {4096, 4096}, {0, 4096}}, {{1000, 1000}, {1000, 2000}, {2000, 2000}}}, {{"class", mk::Layer::str("ocean")}});
  t.add(mk::LINE, {{{0, 0}, {4000, 3000}, {100, 4096}}, {{-80, 20}, {4176, 20}}}, {{"class", mk::Layer::str("motorway")}, {"rank", mk::Layer::integer(3)}});
  l.rect(500, 500, 900, 900, {{"class", mk::Layer::str("wood")}});
  p.add(mk::POINT, {{{2048, 2048}}}, {{"name", mk::Layer::str("Tokyo")}, {"rank", mk::Layer::integer(1)}});
  return mk::tile({l, p, t, w});
}
// Answers normally for a while and then never again: a card pulled mid-read.
struct Pulled : ByteSource {
  const std::string &d; long left;
  Pulled(const std::string &s, long n) : d(s), left(n) {}
  uint64_t size() const override { return d.size(); }
  size_t read(uint64_t off, uint8_t *dst, size_t n) override {
    if (left-- <= 0 || off >= d.size()) return 0;
    n = std::min<size_t>(n, d.size() - (size_t)off); memcpy(dst, d.data() + off, n); return n;
  }
};

int main() {
  chk::watchdog(60);
  const std::string t = sampleTile();
  SECTION("tile cut short at every byte"); chk::watchdog(20);
  for (size_t k = 0; k <= t.size(); k++) feed(t.substr(0, k));

  SECTION("card pulled during a tile"); chk::watchdog(20);
  for (long k = 0; k < 60; k++) { Pulled s(t, k); ReadAll a; vtile::walk(s, a); OK(a.bad == 0); }

  SECTION("forged lengths"); chk::watchdog(20);
  // A length near 2^64 wraps an addition and sends the reader back to where it was.
  for (uint64_t len : std::vector<uint64_t>{1u << 20, 0xFFFFFFFFull, ~0ull, ~0ull - 1, ~0ull - 9, ~0ull - 10, ~0ull - 11, ~0ull - 12, ~0ull - 20})
    for (uint32_t field : {1u, 2u, 3u, 4u, 5u}) {
      std::string l; mk::bytes(l, 1, "water"); mk::key(l, field, 2); mk::varint(l, len); l += "abcdefgh";
      std::string a; mk::bytes(a, 3, l); feed(a);
      std::string b; mk::key(b, field, 2); mk::varint(b, len); b += l; feed(b);
      std::string f; mk::num(f, 3, 3); mk::key(f, field, 2); mk::varint(f, len); f += "abc";
      std::string l2; mk::bytes(l2, 1, "water"); mk::bytes(l2, 2, f); std::string c; mk::bytes(c, 3, l2); feed(c);
      std::string v; mk::key(v, 9, 2); mk::varint(v, len); mk::Layer w("water"); w.rect(0, 0, 9, 9, {{"class", v}, {"rank", v}}); feed(mk::tile({w}));
    }
  SECTION("forged point counts"); chk::watchdog(20);
  for (uint32_t op : {1u, 2u, 7u, 3u}) for (int type = 0; type < 9; type++) {
    std::string g; mk::varint(g, 1 | 1 << 3); mk::varint(g, 0); mk::varint(g, 0); mk::varint(g, op | 0x1FFFFFFFu << 3); g += "\x02\x02\x02";
    std::string f; mk::num(f, 3, (uint64_t)type); mk::bytes(f, 4, g);
    std::string l; mk::bytes(l, 1, "water"); mk::bytes(l, 2, f); std::string a; mk::bytes(a, 3, l); feed(a);
  }
  SECTION("coordinates far outside the tile"); chk::watchdog(20);
  for (int32_t far : {40000, 1 << 24, 1 << 30, INT32_MAX}) for (const char *name : {"water", "transportation"}) {
    std::string g; mk::varint(g, 1 | 1 << 3); mk::varint(g, mk::zz(-far)); mk::varint(g, mk::zz(far)); mk::varint(g, 2 | 4 << 3);
    for (int i = 0; i < 4; i++) { mk::varint(g, mk::zz(i & 1 ? -far : far)); mk::varint(g, mk::zz(i & 2 ? far : -far)); }
    std::string f; mk::num(f, 3, 3); mk::bytes(f, 4, g); std::string l; mk::bytes(l, 1, name); mk::bytes(l, 2, f); std::string a; mk::bytes(a, 3, l); feed(a);
    // Magnified past 1:1, the pixel position no longer fits an int.
    MemSource big((const uint8_t *)a.data(), a.size()); std::vector<uint16_t> fb(48 * 32);
    VtRender r(fb.data(), 48, 32); r.setView(-100, -100, 16384); r.renderLayer(big, name);
  }
  SECTION("endless varints");
  feed(std::string(300, '\xff')); feed("\x1a" + std::string(300, '\x80'));

  SECTION("more of everything than there is room for"); chk::watchdog(40);
  { mk::Layer w("water"); std::map<std::string, std::string> tags;
    for (int i = 0; i < 90; i++) tags[(i ? "key" + std::to_string(i) : "class") + std::string((size_t)(i % 60), 'k')] = mk::Layer::str("v" + std::to_string(i));
    w.rect(0, 0, 4096, 4096, tags);
    for (int i = 0; i < 900; i++) w.rect(i, i, i + 9, i + 9, {{"class", mk::Layer::str("c" + std::to_string(i))}});
    std::vector<std::vector<mk::P>> many; for (int i = 0; i < 300; i++) many.push_back({{i, i}, {i + 50, i}, {i, i + 50}});
    std::vector<mk::P> longRing; for (int i = 0; i < 5000; i++) longRing.push_back({(i * 37) % 4096, (i * 91) % 4096});
    w.add(mk::POLYGON, many); w.add(mk::POLYGON, {longRing, longRing, longRing, longRing}); w.add(mk::LINE, {longRing});
    mk::Layer longName(std::string(500, 'n')); longName.rect(0, 0, 9, 9);
    feed(mk::tile({w, longName})); }

  SECTION("tile with bytes changed at random"); chk::watchdog(120);
  Rng r(11);
  for (int i = 0; i < 6000; i++) {
    std::string m = t;
    for (uint32_t k = 1 + r.below(4); k--;) switch (r.below(4)) {
      case 0: m[r.below((uint32_t)m.size())] = (char)r.next(); break;
      case 1: m[r.below((uint32_t)m.size())] ^= (char)(1 << r.below(8)); break;
      case 2: m.erase(r.below((uint32_t)m.size()), 1 + r.below(6)); break;
      default: m.insert(r.below((uint32_t)m.size()), std::string(1 + r.below(12), (char)(r.below(2) ? 0xFF : r.next()))); break;
    }
    chk::watchdog(20); feed(m);
  }

  SECTION("archive with bytes changed at random"); chk::watchdog(60);
  std::map<uint64_t, std::string> tiles; for (uint64_t i = 0; i < 85; i++) tiles[i] = "x";
  const std::string a = mk::pmtiles(tiles, 3, 10);
  for (int i = 0; i < 6000; i++) {
    std::string m = a; for (uint32_t k = 1 + r.below(4); k--;) m[r.below((uint32_t)std::min<size_t>(m.size(), 700))] = (char)r.next();
    m.resize(r.below(4) ? m.size() : r.below((uint32_t)m.size()));
    std::vector<uint8_t> e(m.begin(), m.end()); MemSource s(e.data(), e.size()); pmt::Archive arc(s);
    uint64_t off; uint32_t len; chk::watchdog(20);
    if (arc.open()) for (int z = 0; z < 4; z++) arc.locate((uint8_t)z, r.below(1u << z), r.below(1u << z), off, len);
  }
  SECTION("noise as a compressed stream"); chk::watchdog(60);
  for (int i = 0; i < 30000; i++) {
    std::vector<uint8_t> n(1 + r.below(300)), dst(500); for (auto &c : n) c = (uint8_t)r.next();
    inf::MemInput in(n.data(), n.size()); inf::MemOutput out(dst.data(), dst.size());
    const long k = inf::inflate(in, out); if (k > 500) OK(!"wrote past the end");
  }
  return chk::done();
}
