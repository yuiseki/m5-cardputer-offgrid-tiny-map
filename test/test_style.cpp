// Map styles, from the JSON to the pixels: tools/style/compile.cpp makes the table that
// src/style_table.cpp reads and src/vtrender.cpp draws with.
#include "../src/style_table.h"
#include "../src/vtile.h"
#include "../src/vtrender.h"
#include "../tools/style/compile.h"

#include <math.h>

#include <fstream>
#include <functional>
#include <set>
#include <sstream>

#include "support/build.h"
#include "support/check.h"

typedef std::map<std::string, std::string> Tags;     // value: "text, or #12 for a number
static mk::Layer layerOf(const std::string &name, int type, const std::vector<std::vector<mk::P>> &g, const Tags &t) {
  mk::Layer l(name); std::map<std::string, std::string> e;
  for (auto &kv : t) e[kv.first] = kv.second[0] == '#' ? mk::Layer::integer((uint64_t)atoi(kv.second.c_str() + 1)) : mk::Layer::str(kv.second);
  l.add(type, g, e); return l;
}
static std::string slurp(const std::string &p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static std::string wrap(const std::string &layers) { return R"({"version":8,"sources":{"m":{"type":"vector"}},"layers":[)" + layers + "]}"; }
static std::string road(const std::string &id, const std::string &filter, const std::string &paint, const std::string &more = "") {
  return R"({"id":")" + id + R"(","type":"line","source":"m","source-layer":"r")" + more + (filter.empty() ? "" : R"(,"filter":)" + filter) + R"(,"paint":)" + paint + "}";
}
static StyleResult make(const std::string &json) { StyleResult r; std::string why; if (!compileStyle(json, &r, &why)) { printf("  NG %s\n", why.c_str()); chk::fails++; } return r; }

// One zoom of a file, aligned as on the device
struct Loaded {
  std::vector<uint16_t> mem; StyleTable t; StyleFile h; bool ok = false;
  Loaded(const std::string &file, int z) {
    memcpy(&h, file.data(), sizeof(h));
    mem.assign(h.zoom[z].len / 2u + 1, 0);
    memcpy(mem.data(), file.data() + h.zoom[z].at, h.zoom[z].len);
    ok = h.ok() && t.load((const uint8_t *)mem.data(), h.zoom[z].len);
  }
};
struct Matcher : vtile::Sink {
  const StyleTable *t; int source = -1; std::vector<StylePaint> hits;
  bool wantLayer(const char *n) override { for (source = t->sources() - 1; source >= 0 && strcmp(n, t->source(source));) source--; return source >= 0; }
  bool wantTags() override { return t->needsTags(source); }
  void feature(vtile::GeomType g, const vtile::Tags &tags) override { StylePaint p[StyleTable::MAX_HITS]; const int n = t->match(source, tags, g, p); hits.assign(p, p + n); }
  void part(const vtile::Pt *, int, vtile::GeomType, bool) override {}
};
static const std::vector<std::vector<mk::P>> LINE = {{{0, 2048}, {4095, 2048}}}, AREA = {{{0, 0}, {4095, 0}, {4095, 4095}, {0, 4095}}}, DOT = {{{9, 9}}};
static std::vector<StylePaint> match(const StyleTable &t, const std::string &layer, int type, const Tags &tags) {
  const std::string b = mk::tile({layerOf(layer, type, type == mk::LINE ? LINE : type == mk::POINT ? DOT : AREA, tags)});
  MemSource s((const uint8_t *)b.data(), b.size());
  Matcher m; m.t = &t; vtile::walk(s, m); return m.hits;
}

// The same feature for the expressions themselves, to compare with
struct Real : Feature {
  const Tags &t; const Keys &k; int g;
  Real(const Tags &tags, const Keys &keys, int geom) : t(tags), k(keys), g(geom) {}
  Value get(int key) const override {
    const auto i = t.find(k.names[(size_t)key]);
    if (i == t.end()) { Value v; v.type = Value::None; return v; }
    return i->second[0] == '#' ? Value::of((double)atoi(i->second.c_str() + 1)) : Value::of(i->second.data(), i->second.size());
  }
  Geom geom() const override { return g == mk::POINT ? Point : g == mk::LINE ? Line : Polygon; }
};
static uint16_t rgb565(const Color &c) { return (uint16_t)((int)lroundf(c.r * 31) << 11 | (int)lroundf(c.g * 63) << 5 | (int)lroundf(c.b * 31)); }
static unsigned seed = 7;
static unsigned rnd(unsigned n) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % n; }

// Each condition is a style of one layer. Thousands of features must get from the table what
// the expression says, whatever shape the compiler gave it
static void sameAsTheExpressions() {
  const char *filters[] = {
    R"(["==",["get","class"],"a"])", R"(["!=",["get","class"],"a"])", R"(["match",["get","class"],["a","b"],true,false])", R"(["match",["get","class"],["a","b"],false,true])",
    R"(["all",["==",["get","class"],"a"],["!=",["get","brunnel"],"t"]])", R"(["any",["==",["get","class"],"a"],[">=",["get","n"],3]])", R"(["all",[">",["get","n"],2],["<",["get","n"],5]])",
    R"(["<=",["get","n"],2.5])", R"([">",["get","n"],2.5])", R"(["<",3,["get","n"]])", R"(["has","brunnel"])", R"(["!",["has","brunnel"]])", R"(["==",["geometry-type"],"LineString"])", R"(["==",["geometry-type"],"Polygon"])",
    R"(["==","class","a"])", R"(["!=","class","a"])", R"(["in","class","a","c"])", R"(["!in","class","a","c"])", R"(["all",["==","$type","LineString"],["in","class","b","c"],["!has","brunnel"]])", R"(["none",["==","class","a"],[">","n",3]])",
    R"([">=","n",2])", R"(["<","n",4])", R"(["case",["==",["get","brunnel"],"t"],false,["==",["get","class"],"b"],true,[">",["get","n"],1]])", R"(["==",["coalesce",["get","brunnel"],["get","class"]],"t"])", R"(["<=",["get","n"],["step",["zoom"],1,8,4]])",
    R"(["all",["match",["get","class"],"a",true,"b",true,false],["match",["get","class"],["b","c"],true,false]])", R"(["==",["to-string",["get","class"]],"c"])", R"(["match",["get","n"],[1,3],true,false])",
    R"(["any",["all",["<",["get","n"],3],[">=",["get","n"],3]],["==",["get","n"],4]])", R"(["==",["get","gone"],null])",
    R"(["!",["<",["get","n"],3]])", R"(["!",[">=",["get","n"],3]])", R"(["any",[">",["get","n"],3],["==",["get","class"],"a"]])", R"(["==",["<",["get","n"],3],false])", R"(["!",["match",["get","n"],[1,2],true,false]])" };
  const char *colors[] = { R"("#ff0000")", R"(["match",["get","class"],"a","#00ff00",["b","c"],"#0000ff","#ffffff"])", R"(["case",["has","brunnel"],"#102030","#405060"])", R"(["step",["get","n"],"#111111",2,"#555555",4,"#eeeeee"])", R"(["interpolate",["linear"],["zoom"],4,"#000000",12,"#ffffff"])" };
  int drawn = 0, not_ = 0;
  for (const char *f : filters) for (const char *c : colors) {
    const StyleResult r = make(wrap(road("x", f, std::string(R"({"line-width":4,"line-color":)") + c + "}")));
    OK(r.notes.empty());
    Keys keys; Json jf, jc; std::string why; Json::parse(f, &jf, &why); Json::parse(c, &jc, &why);
    const Expr filter = Expr::filter(jf, keys), color = Expr::compile(jc, keys, Expr::WantColor);
    for (int z : {5, 10}) {
      const Loaded l(r.file, z); OK(l.ok);
      for (int i = 0; i < 60; i++) {
        Tags t;
        if (rnd(5)) t["class"] = std::string(1, "abcd"[rnd(4)]);
        if (!rnd(3)) t["brunnel"] = rnd(2) ? "t" : "bridge";
        if (rnd(4)) t["n"] = "#" + std::to_string(rnd(6));
        const int g = rnd(2) ? mk::LINE : mk::POLYGON;
        const Real real(t, keys, g); Env env; env.zoom = z - 1; env.feature = &real;
        const Value v = filter.eval(env); const bool want = v.type == Value::Bool && v.num != 0;
        const auto hit = match(l.t, "r", g, t);
        if ((int)hit.size() != (want ? 1 : 0)) { printf("  NG z%d %s: %zu of %d\n", z, f, hit.size(), want); chk::fails++; return; }
        if (!want) { not_++; continue; }
        Color k{0, 0, 0, 1}; asColor(color.eval(env), &k); EQ(hit[0].color, rgb565(k)); drawn++;
      }
    }
  }
  OK(drawn > 3000); OK(not_ > 3000);
}

static void whatIsDrawn() {
  const StyleResult r = make(wrap(
    R"({"id":"bg","type":"background","paint":{"background-color":"#000000"}},)"
    R"({"id":"f","type":"fill","source":"m","source-layer":"w","paint":{"fill-color":"#ffffff","fill-opacity":0.5,"fill-outline-color":"#ff0000"}},)" +
    road("casing", "", R"({"line-color":"#00ff00","line-width":40})", R"(,"minzoom":5,"maxzoom":9)") + "," + road("top", "", R"({"line-color":"#0000ff","line-width":["interpolate",["linear"],["zoom"],4,4,8,12],"line-dasharray":[2,1]})") + "," +
    R"({"id":"n","type":"symbol","source":"m","source-layer":"place","paint":{"text-color":"#ffff00","text-halo-color":"#0000ff"}})"));
  const Loaded a(r.file, 5), b(r.file, 6), c(r.file, 10);
  EQ(a.h.zoom[5].background, 0); EQ(a.h.zoom[5].label, vtRgb(255, 255, 0)); EQ(a.h.zoom[5].halo, vtRgb(0, 0, 255));
  const auto w = match(a.t, "w", mk::POLYGON, {});
  EQ(w.size(), 1); EQ(w[0].color, rgb565({.5f, .5f, .5f, 1})); EQ(w[0].hasEdge, 1); EQ(w[0].edge, rgb565({.5f, 0, 0, 1})); EQ(w[0].kind, StyleTable::Fill);
  EQ(match(a.t, "r", mk::LINE, {}).size(), 1); EQ(match(b.t, "r", mk::LINE, {}).size(), 2); EQ(match(c.t, "r", mk::LINE, {}).size(), 1);      // zoom 5 of the style is 6 here
  EQ(match(a.t, "r", mk::POINT, {}).size(), 0); EQ(match(a.t, "w", mk::LINE, {}).size(), 0); EQ(match(a.t, "other", mk::LINE, {}).size(), 0);
  const auto two = match(b.t, "r", mk::LINE, {});
  OK(two[0].prio < two[1].prio); EQ(two[0].width % 2, 1); EQ(two[0].width, 27); OK(two[1].on > two[1].off && two[1].off > 0);
  EQ(two[0].off, 0);
}

// What the device cannot do is said, and the rest is still drawn
static void limitsAreTold() {
  const StyleResult r = make(wrap(road("ok", "", R"({"line-color":"red"})") + "," + road("sum", R"([">",["+",["get","a"],1],2])", "{}") + "," + road("two", R"(["==",["get","a"],["get","b"]])", "{}") + "," +
    road("grow", "", R"({"line-width":["interpolate",["linear"],["get","n"],0,1,9,9]})") + R"(,{"id":"hill","type":"hillshade","source":"m"},{"id":"pat","type":"fill","source":"m","source-layer":"w","paint":{"fill-pattern":"x"}},{"id":"poi","type":"symbol","source":"m","source-layer":"poi"})"));
  EQ(r.notes.size(), 6);
  const Loaded l(r.file, 9); OK(l.ok); EQ(match(l.t, "r", mk::LINE, {{"a", "#5"}}).size(), 1);
  StyleResult x; std::string why;
  for (const char *s : {"", "[]", "{}", R"({"layers":[]})", R"({"layers":[{"id":"b","type":"background"}]})"}) { why.clear(); OK(!compileStyle(s, &x, &why)); OK(!why.empty()); }
}

// A damaged file is refused or harmless: never a loop, never a read outside
static void damage() {
  const StyleResult r = make(slurp("styles/dark.json"));
  StyleFile h; memcpy(&h, r.file.data(), sizeof(h));
  const std::string b = mk::tile({layerOf("transportation", mk::LINE, LINE, {{"class", "motorway"}}), layerOf("landuse", mk::POLYGON, AREA, {{"class", "pitch"}})});
  int refused = 0, taken = 0;
  for (int i = 0; i < 6000; i++) {
    std::string s = r.file.substr(h.zoom[12].at, h.zoom[12].len);
    if (i % 3 == 0) s.resize(rnd((unsigned)s.size())); else for (unsigned k = 0; k <= rnd(3); k++) s[rnd(i % 3 == 1 ? 200 : (unsigned)s.size())] = (char)rnd(256);
    std::vector<uint16_t> mem(s.size() / 2 + (s.size() & 1)); if (!s.empty()) memcpy(mem.data(), s.data(), s.size());
    StyleTable t;
    if (!t.load((const uint8_t *)mem.data(), s.size())) { refused++; EQ(t.sources(), 0); continue; }
    taken++;
    static uint16_t fb[32 * 32]; static uint8_t plane[32 * 32]; memset(plane, 0, sizeof(plane));
    VtRender d(fb, 32, 32); d.setPriorityPlane(plane); d.setView(0, 0, 32); d.clear(0);
    MemSource m((const uint8_t *)b.data(), b.size()); d.renderStyle(m, t);
  }
  OK(refused > 2000); OK(taken > 300);
}

static const int N = 176;
static uint16_t fb[N * N];
static void draw(const std::string &tile, const StyleTable &t, int h = N) {     // in strips of h, like the device
  for (int y = 0; y < N; y += h) {
    static uint8_t plane[N * N]; memset(plane, 0, sizeof(plane));
    const int rows = y + h > N ? N - y : h;
    VtRender r(fb + y * N, N, rows); r.setPriorityPlane(plane); r.setView(0, -y, N); r.clear(0);
    MemSource s((const uint8_t *)tile.data(), tile.size()); r.renderStyle(s, t);
  }
}
static int count(uint16_t c) { int n = 0; for (uint16_t p : fb) n += p == c; return n; }
static void pixels() {
  const StyleResult r = make(wrap(
    R"({"id":"w","type":"fill","source":"m","source-layer":"w","paint":{"fill-color":"#0000ff"}},)" +
    road("casing", "", R"({"line-color":"#00ff00","line-width":16})") + "," + road("top", "", R"({"line-color":"#ff0000","line-width":["match",["get","class"],"a",10,1.5],"line-dasharray":["literal",[1,0]]})") + "," +
    R"({"id":"dash","type":"line","source":"m","source-layer":"d","paint":{"line-color":"#ffffff","line-width":1.5,"line-dasharray":[4,4]}})"));
  const Loaded l(r.file, 8); OK(l.ok);
  const uint16_t R = vtRgb(255, 0, 0), G = vtRgb(0, 255, 0), B = vtRgb(0, 0, 255);
  // Two roads that cross: no casing may lie across the other road. The layers come in the wrong order
  mk::Layer roads = layerOf("r", mk::LINE, {{{0, 2048}, {4095, 2048}}}, {{"class", "a"}});
  roads.add(mk::LINE, {{{2048, 0}, {2048, 4095}}}, {{"class", mk::Layer::str("a")}});
  const std::string t = mk::tile({layerOf("d", mk::LINE, {{{0, 512}, {1800, 512}}}, {}), roads, layerOf("w", mk::POLYGON, AREA, {})});
  draw(t, l.t);
  for (int i = 0; i < N; i++) { EQ(fb[88 * N + i], R); EQ(fb[i * N + 88], R); }
  EQ(fb[30 * N + 88 - 5], G); EQ(fb[30 * N + 88 + 5], G); EQ(fb[30 * N + 88 - 7], B);
  int white = 0; for (int x = 0; x < 77; x++) white += fb[22 * N + x] == 0xFFFF; OK(white > 30 && white < 48);
  static uint16_t whole[N * N]; memcpy(whole, fb, sizeof(fb));
  for (int h : {62, 40, 7}) { draw(t, l.t, h); OK(!memcmp(whole, fb, sizeof(fb))); }      // strips leave no seams, not even in dashes
  // A hole in a polygon stays open
  draw(mk::tile({layerOf("w", mk::POLYGON, {{{0, 0}, {4096, 0}, {4096, 4096}, {0, 4096}}, {{1024, 1024}, {1024, 3072}, {3072, 3072}, {3072, 1024}}}, {})}), l.t);
  EQ(fb[88 * N + 88], 0); OK(count(B) > N * N * 7 / 10 && count(B) < N * N * 8 / 10);
}

// What is in styles/ for people without a compiler is made from what is next to it
static void shippedTablesAreCurrent() {
  std::set<uint32_t> ids;
  for (const char *n : {"dark", "red"}) {
    const StyleResult r = make(slurp(std::string("styles/") + n + ".json"));
    OK(r.notes.empty()); OK(r.file == slurp(std::string("styles/") + n + ".tms"));
    StyleFile h; memcpy(&h, r.file.data(), sizeof(h)); ids.insert(h.id);
    for (int z = 0; z < StyleFile::ZOOMS; z++) { OK(Loaded(r.file, z).ok); OK(h.zoom[z].len < 2048); }
  }
  EQ(ids.size(), 2);
}
static void names() {
  for (const char *s : {"dark", "my-style_2", "A"}) OK(styleNameOk(s));
  for (const char *s : {"", "../x", "a b", "a.b", "a/b", "é", "abcdefghijklmnopqrstuvwx"}) OK(!styleNameOk(s));
}

int main() {
  chk::watchdog(60);
  SECTION("same as the expressions"); sameAsTheExpressions();
  SECTION("what is drawn"); whatIsDrawn();
  SECTION("limits are told"); limitsAreTold();
  SECTION("damage"); damage();
  SECTION("pixels"); pixels();
  SECTION("shipped tables"); shippedTablesAreCurrent();
  SECTION("names"); names();
  return chk::done();
}
