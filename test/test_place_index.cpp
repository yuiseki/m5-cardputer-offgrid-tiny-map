// Searching names by their start: against a plain scan of the same names, and on damaged files.
#include "../src/place_index.h"

#include <math.h>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

#include "support/check.h"
#include "support/places.h"

using mk::Name; using mk::build;

static unsigned seed = 3;
static unsigned rnd(unsigned n) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % n; }
static uint8_t buf[PlaceIndex::BLOCK];
static std::vector<Place> ask(const std::string &file, const char *q, int cap = 6, int *reads = nullptr) {
  MemSource s((const uint8_t *)file.data(), file.size()); PlaceIndex ix; std::vector<Place> r((size_t)cap);
  if (!ix.open(s)) return {};
  r.resize((size_t)ix.find(q, r.data(), cap, buf)); if (reads) *reads = ix.reads(); return r;
}

static void likeAPlainScan() {
  std::vector<Name> v;
  for (int i = 0; i < 40000; i++) {                            // few letters, so that there are many of the same
    std::string k; const int n = 1 + (int)rnd(9); for (int j = 0; j < n; j++) k += (char)('a' + rnd(j < 2 ? 5 : 3));
    v.push_back({k, k + "#" + std::to_string(i), "", (int)(rnd(40) ? rnd(200) : 200 + rnd(55)), (int)rnd(12), 0, rnd(17000) / 100.0 - 85, rnd(35900) / 100.0 - 179});
  }
  const std::string f = build(v);
  int most = 0;
  for (const char *q : {"a", "b", "e", "ab", "ce", "abc", "abca", "aaaaaa", "dbbac", "ecccccccc", "eeb", "z", "0", "ba"}) for (int cap : {1, 6}) {
    const std::string key = q; std::vector<int> whole, start;
    for (const Name &n : v) { if (n.key == key) whole.push_back(n.score); if (!n.key.compare(0, key.size(), key)) start.push_back(n.score); }
    std::sort(whole.rbegin(), whole.rend()); std::sort(start.rbegin(), start.rend());
    int reads = 0; const auto got = ask(f, q, cap, &reads); most = std::max(most, reads);
    EQ(got.size(), std::min((size_t)cap, start.size()));
    const size_t w = std::min({whole.size(), (size_t)(cap > 2 ? cap / 2 + 1 : cap), got.size()});
    for (size_t i = 0; i < got.size(); i++) {
      OK(!got[i].latin[0] || !strncmp(got[i].latin, q, strlen(q)));
      EQ(got[i].exact, i < w); if (i < w) EQ(got[i].score, whole[i]);
      if (i && i != w) OK(got[i].score <= got[i - 1].score);
    }
    if (got.size() > w && !w) for (size_t i = 0; i < got.size(); i++) EQ(got[i].score, start[i]);
  }
  OK(most > 3); OK(most < 60); printf("  [info] at most %d blocks of %zu\n", most, f.size() / PlaceIndex::BLOCK);
}

static void places() {
  std::vector<Name> v = {
    {"osaka", "Osaka", "大阪市", 240, PlaceIndex::City, 1, 34.6937, 135.5023}, {"osakasayama", "Osakasayama", "大阪狭山市", 120, PlaceIndex::City, 1, 34.5036, 135.5556},
    {"oosaka", "Osaka", "大阪市", 240, PlaceIndex::City, 1, 34.6937, 135.5023}, {"osaka", "Osaka", "大阪", 130, PlaceIndex::Station, 1, 34.7025, 135.4959},
    {"umeda", "Umeda", "梅田", 120, PlaceIndex::Station, 1, 34.7030, 135.4980}, {"umeda", "Umeda", "梅田", 110, PlaceIndex::Station, 1, 34.7005, 135.4990},      // two companies
    {"springfield", "Springfield", "", 150, PlaceIndex::City, 0, 39.7990, -89.6440}, {"newyork", "New York", "", 250, PlaceIndex::City, 0, 40.7128, -74.0060}, {"punta", "Punta", "", 10, PlaceIndex::Village, 0, -53.1, -179.99} };
  const std::string f = build(v);
  auto r = ask(f, "osaka"); EQ(r.size(), 3); EQS(r[0].local, "大阪市"); EQ(r[0].kind, PlaceIndex::City); OK(fabs(r[0].lat - 34.6937) < 2e-5); OK(fabs(r[0].lon - 135.5023) < 4e-5); EQS(r[1].local, "大阪"); EQS(r[2].latin, "Osakasayama"); OK(!r[2].exact);
  EQ(ask(f, "umeda").size(), 1); EQ(ask(f, "umeda")[0].score, 120);
  for (const char *q : {"New York", "new-york", "NEWY", " n "}) { r = ask(f, q); EQ(r.size(), 1); EQS(r[0].latin, "New York"); }
  EQ(ask(f, "o").size(), 3);      // the city counts once under both spellings
  for (const char *q : {"", "  ", "-", "xyz", "osakaz"}) EQ(ask(f, q).size(), 0);
  r = ask(f, "punta"); OK(fabs(r[0].lon + 179.99) < 1e-4); OK(fabs(r[0].lat + 53.1) < 1e-4);
  MemSource s((const uint8_t *)f.data(), f.size()); PlaceIndex ix; OK(ix.open(s)); EQ(ix.names(), v.size());
  char b[40]; OK(ix.region(1, false, b, sizeof(b))); EQS(b, "Osaka, JP"); OK(ix.region(1, true, b, sizeof(b))); EQS(b, "大阪府"); OK(ix.region(0, true, b, sizeof(b))); EQS(b, "Illinois, US"); OK(!ix.region(2, true, b, sizeof(b))); EQS(b, "");
  char tiny[6]; OK(ix.region(1, true, tiny, sizeof(tiny))); EQS(tiny, "大");
  char k[PlaceIndex::KEY + 1]; EQ(PlaceIndex::normalise("St. John's 2nd, abcdefghijklmnopqrstuvwxyz", k), PlaceIndex::KEY); EQ(strlen(k), PlaceIndex::KEY);
  for (int i = 0; i < 256; i++) { OK(PlaceIndex::zoomFor((uint8_t)i) >= 5 && PlaceIndex::zoomFor((uint8_t)i) <= 15); OK(PlaceIndex::kindName((uint8_t)i) != nullptr); }
}

static void damage() {
  std::vector<Name> v; for (int i = 0; i < 3000; i++) v.push_back({"a" + std::to_string(i * 7919 % 3000), "A name " + std::to_string(i), "名前", (int)rnd(256), 2, 0, 1, (double)(i % 170)});
  const std::string f = build(v);
  for (int i = 0; i < 3000; i++) {
    std::string s = f;
    if (i % 4 == 0) s.resize(rnd((unsigned)s.size())); else for (int k = 0; k < 40; k++) s[i % 4 == 1 ? rnd(32) : i % 4 == 2 ? s.size() - 1 - rnd(6000) : rnd((unsigned)s.size())] = (char)rnd(256);
    std::vector<uint8_t> tight(s.begin(), s.end()); MemSource m(tight.data(), tight.size()); PlaceIndex ix; Place out[6]; char b[20];
    if (!ix.open(m)) continue;
    const int n = ix.find("a1", out, 6, buf); OK(n >= 0 && n <= 6); ix.region((uint16_t)rnd(70000), true, b, sizeof(b));
  }
}
int main() {
  chk::watchdog(60);
  SECTION("like a plain scan"); likeAPlainScan();
  SECTION("places"); places();
  SECTION("damage"); damage();
  return chk::done();
}
