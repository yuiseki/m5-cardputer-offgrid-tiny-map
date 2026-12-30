// What `src/vtrender.cpp` draws at low zoom, where one tile covers a country in 176
// pixels: long coastlines, and which lines are left out.
#include "../src/vtrender.h"

#include <vector>

#include "support/build.h"
#include "support/check.h"

static const int N = 176;
static uint16_t fb[N * N];
static const uint16_t WATER = vtRgb(0x9C, 0xC2, 0xE5), LAND = VtRender::background();

static void draw(const mk::Layer &l, int zoom) {
  const std::string t = mk::tile({l});
  MemSource src((const uint8_t *)t.data(), t.size());
  VtRender r(fb, N, N); r.setView(0, 0, N); r.setZoom(zoom); r.clear(LAND);
  r.renderLayer(src, l.name.c_str());
}
static int drawn() { int n = 0; for (uint16_t p : fb) n += p != LAND; return n; }
// Pixels painted by one horizontal line of this class
static int line(const char *layer, const char *cls, int zoom, bool maritime = false) {
  mk::Layer l(layer); std::map<std::string, std::string> tags = {{"class", mk::Layer::str(cls)}};
  if (maritime) tags["maritime"] = mk::Layer::integer(1);
  l.add(mk::LINE, {{{0, 2048}, {4095, 2048}}}, tags);
  draw(l, zoom); return drawn();
}

int main() {
  chk::watchdog(60);
  SECTION("a coastline of 8000 points, four times what one ring can hold");
  for (int step : {1, 3}) {                                  // tile units between neighbours
    std::vector<mk::P> ring; Rng rnd(7);
    for (int i = 0; i < 8000; i++) ring.push_back({i * 4096 / 8000, 1000 + (int)rnd.below(4) * step});
    ring.push_back({4096, 4096}); ring.push_back({0, 4096});
    mk::Layer w("water"); w.add(mk::POLYGON, {ring}); draw(w, 6);
    int wrong = 0;
    for (int y = 0; y < N; y++) for (int x = 0; x < N - 1; x++)
      if (y < 41 || y > 45) wrong += fb[y * N + x] != (y > 45 ? WATER : LAND);
    EQ(wrong, 0);
  }
  SECTION("more small polygons in a feature than are kept at once");
  {
    std::vector<std::vector<mk::P>> many;
    for (int i = 0; i < 900; i++) { const int x = i % 30 * 130, y = i / 30 * 130; many.push_back({{x, y}, {x + 5, y}, {x + 5, y + 5}, {x, y + 5}}); }
    many.push_back({{0, 0}, {4096, 0}, {4096, 4096}, {0, 4096}}); many.push_back({{1024, 1024}, {3072, 1024}, {3072, 3072}, {1024, 3072}});
    mk::Layer w("water"); w.add(mk::POLYGON, many); draw(w, 6);
    EQ(fb[10 * N + 100], WATER); EQ(fb[88 * N + 88], LAND);  // the island is still a hole
  }
  SECTION("roads thin out with the zoom");
  EQ(line("transportation", "motorway", 4), 0); EQ(line("transportation", "motorway", 5), N); EQ(line("transportation", "motorway", 10), N * 3);
  EQ(line("transportation", "trunk", 6), 0);    EQ(line("transportation", "trunk", 8), N);
  EQ(line("transportation", "primary", 8), 0);  EQ(line("transportation", "primary", 9), N);
  EQ(line("transportation", "primary", 12), N * 3); EQ(line("transportation", "minor", 12), N);
  SECTION("ferries and sea borders");
  EQ(line("transportation", "ferry", 6), 0); EQ(line("transportation", "ferry", 10), N);
  EQ(line("boundary", "x", 6), N); EQ(line("boundary", "x", 6, true), 0); EQ(line("boundary", "x", 12, true), N);
  return chk::done();
}
