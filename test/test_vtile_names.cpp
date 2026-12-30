// Names in `src/vtile.cpp`: a place carries its name in up to 88 languages, and a tile
// of the world has 37,000 of them. Every one must be found.
#include "../src/vtile.h"

#include "support/build.h"
#include "support/check.h"

static std::string key(int k) { return "name:x" + std::to_string(k); }
static std::string name(int f, int k) { return "n" + std::to_string(f) + "-" + std::to_string(k); }

struct Names : vtile::Sink {
  int f = 0, bad = 0, keys;
  explicit Names(int k) : keys(k) {}
  bool wantTags() override { return true; }
  void feature(vtile::GeomType, const vtile::Tags &t) override {
    char b[32];
    for (int k = 0; k < keys; k++) bad += !t.str(key(k).c_str(), b, sizeof(b)) || name(f, k) != b;
    bad += t.num("rank", -1) != f % 7;
    bad += t.str("absent", b, sizeof(b));
    f++;
  }
  void part(const vtile::Pt *, int, vtile::GeomType, bool) override {}
};

static void run(int feats, int keys) {
  mk::Layer p("place");
  for (int f = 0; f < feats; f++) {
    std::map<std::string, std::string> tags = {{"rank", mk::Layer::integer((uint64_t)(f % 7))}};
    for (int k = 0; k < keys; k++) tags[key(k)] = mk::Layer::str(name(f, k));
    p.add(mk::POINT, {{{f, f}}}, tags);
  }
  const std::string t = mk::tile({p});
  MemSource src((const uint8_t *)t.data(), t.size());
  Names s(keys); vtile::walk(src, s);
  EQ(s.f, feats); EQ(s.bad, 0);
}

int main() {
  chk::watchdog(60);
  SECTION("one"); run(1, 1);
  SECTION("88 languages"); run(3, 88);
  SECTION("around the size of the index"); for (int f : {766, 767, 768, 769, 1536, 1537}) run(f, 1);
  SECTION("a tile of the world"); run(120, 88);
  return chk::done();
}
