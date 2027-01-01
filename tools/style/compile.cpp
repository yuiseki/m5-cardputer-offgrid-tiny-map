#include "compile.h"

#include <math.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

#include "../../src/style_table.h"

typedef std::shared_ptr<const Expr> Ref;
[[noreturn]] static void bad(const std::string &why) { throw std::runtime_error(why); }

// ---- what is known of a feature on the way down a tree ----

// A question about one property. A missing property answers no to all of them
struct Test {
  int key; StyleTable::Op op; std::vector<Value> set; double than;       // Is: one of the set. Less, LessEq: than
};
static bool numeric(const Value &v) { return v.type == Value::Num || v.type == Value::Bool; }
static bool alike(const Value &a, const Value &b) { return numeric(a) && numeric(b) ? a.num == b.num : same(a, b); }    // the device has no booleans
static bool holds(const Test &t, const Value &v) {
  if (t.op == StyleTable::Less) return numeric(v) && v.num < t.than;
  if (t.op == StyleTable::LessEq) return numeric(v) && v.num <= t.than;
  for (const Value &s : t.set) if (alike(s, v)) return true;
  return t.op == StyleTable::Has;
}

struct Fact { Test t; bool yes; };
struct Ask { Test t; };                      // thrown when the answer is not known yet

// Evaluates an expression for a feature of which only the facts are known. It answers as
// the real evaluation would, or throws the question that decides how to go on
class Planner {
 public:
  Planner(Env &env, int geom, const std::vector<Fact> &facts) : env_(env), geom_(geom), facts_(facts) {}
  struct Got { Value v; int key = -1; };     // key >= 0: the value of that property, whatever it is

  Got eval(const Expr &e) {
    if (!e.feature_) return {e.eval(env_)};
    const auto arg = [&](size_t i) { return eval(*e.a_[i]); };
    const auto yes = [](bool b) { Got g; g.v = Value::of(b); return g; };
    switch (e.op_) {
      case GET: return property(e.key_);
      case GEOM: case OLD_TYPE: return property(geom_);
      case HAS: return yes(decide({e.key_, StyleTable::Has, {}, 0}));
      case ALL: for (const Ref &r : e.a_) { const int b = truth(eval(*r)); if (b < 0) return {Value::error()}; if (!b) return yes(false); } return yes(true);
      case ANY: case NONE: for (const Ref &r : e.a_) { const int b = truth(eval(*r)); if (b < 0) return {Value::error()}; if (b) return yes(e.op_ == ANY); } return yes(e.op_ == NONE);
      case NOT: { const int b = truth(arg(0)); if (b < 0) return {Value::error()}; return yes(!b); }
      case CASE: for (size_t i = 0; i + 1 < e.a_.size(); i += 2) { const int b = truth(arg(i)); if (b < 0) return {Value::error()}; if (b) return arg(i + 1); } return eval(*e.a_.back());
      case COALESCE: { Got g; for (const Ref &r : e.a_) { g = eval(*r); if (g.key >= 0 ? decide({g.key, StyleTable::Has, {}, 0}) : g.v.type != Value::Null) return g; } return {Value()}; }
      case EQ: case OLD_EQ: return yes(equal(arg(0), arg(1)));
      case NE: return yes(!equal(arg(0), arg(1)));
      case LT: case GT: case LE: case GE: case OLD_LT: case OLD_GT: case OLD_LE: case OLD_GE: return compare(e.op_, arg(0), arg(1));
      case MATCH: {
        const Got in = arg(0);
        for (size_t o = 1; o + 1 < e.a_.size(); o++) {
          std::vector<Value> labels;
          for (size_t i = 0; i < e.lit_.size(); i++) if (e.jump_[i] == (int)o) labels.push_back(e.lit_[i]);
          if (in.key >= 0 ? isOne(in.key, labels) : std::any_of(labels.begin(), labels.end(), [&](const Value &l) { return same(l, in.v); })) return arg(o);
        }
        return eval(*e.a_.back());
      }
      case STEP: case INTERP: {
        const Got in = arg(0);
        if (in.key >= 0) {
          if (e.op_ == INTERP) bad("a smooth change along a property is not supported");
          for (size_t i = 0; i < e.lit_.size(); i++) if (decide({in.key, StyleTable::Less, {}, e.lit_[i].num})) return arg(1 + i);
          if (!decide({in.key, StyleTable::Has, {}, 0})) return {Value::error()};
          return eval(*e.a_.back());
        }
        if (in.v.type != Value::Num) return {Value::error()};
        size_t i = 0; while (i < e.lit_.size() && in.v.num >= e.lit_[i].num) i++;
        if (e.op_ == STEP) return arg(1 + i);
        if (i == 0) return arg(1);
        if (i == e.lit_.size()) return arg(i);
        return {Expr::mix(env_, constant(arg(i)), constant(arg(i + 1)), e.between(i, in.v.num))};
      }
      // Of a property these only make sure of a type, or change it to one the device does not tell apart
      case TO_STR: case TO_NUM: case TO_BOOL: case IS_NUM: case IS_STR: case IS_BOOL: case FORMAT: case CONCAT: case IMAGE: if (e.a_.size() == 1) { const Got g = arg(0); if (g.key >= 0) return g; } break;
    }
    // The rest works on values. If they are all known by now, so is the result
    Expr known = e;
    known.feature_ = false;
    for (Ref &r : known.a_) { const Value v = constant(eval(*r)); Expr l; l.op_ = LIT; l.lit_ = {v}; r = std::make_shared<Expr>(l); }
    return {known.eval(env_)};
  }
  int truth(const Got &g) { if (g.key >= 0) return isOne(g.key, {Value::of(true)}); return g.v.type == Value::Bool ? g.v.num != 0 : -1; }
  Value constant(const Got &g) { if (g.key >= 0) bad("a calculation with a property is not supported"); return g.v; }

 private:
  Got property(int key) {
    Got g; g.key = key;
    for (const Fact &f : facts_) if (f.t.key == key) {
      if (f.t.op == StyleTable::Has && !f.yes) return {Value()};
      if (f.t.op == StyleTable::Is && f.yes && f.t.set.size() == 1) return {f.t.set[0]};
    }
    return g;
  }
  bool isOne(int key, std::vector<Value> set) {
    if (key == geom_) for (Value &v : set) if (v.type == Value::Str && v.n > 5 && !memcmp(v.str, "Multi", 5)) v = Value::of(v.str + 5, v.n - 5);      // not told apart
    return decide({key, StyleTable::Is, set, 0});
  }
  bool equal(const Got &a, const Got &b) {
    if (a.key < 0 && b.key < 0) return same(a.v, b.v);
    if (a.key >= 0 && b.key >= 0) bad("comparing two properties is not supported");
    const Got &p = a.key >= 0 ? a : b; const Value &v = a.key >= 0 ? b.v : a.v;
    if (v.type == Value::Null) return !decide({p.key, StyleTable::Has, {}, 0});
    return isOne(p.key, {v});
  }
  Got compare(int op, const Got &a, const Got &b) {
    bool less = op == LT || op == LE || op == OLD_LT || op == OLD_LE;
    const bool orEqual = op == LE || op == GE || op == OLD_LE || op == OLD_GE;
    Got g;
    if (a.key >= 0 && b.key >= 0) bad("comparing two properties is not supported");
    const Value &v = a.key >= 0 ? b.v : a.v;
    if (a.key < 0 && b.key < 0) {
      if (a.v.type != Value::Num || b.v.type != Value::Num) return {op >= OLD_EQ ? Value::of(false) : Value::error()};
      g.v = Value::of(less ? (orEqual ? a.v.num <= b.v.num : a.v.num < b.v.num) : (orEqual ? a.v.num >= b.v.num : a.v.num > b.v.num));
      return g;
    }
    if (v.type != Value::Num) bad("comparing a property with something else than a number is not supported");
    const int key = a.key >= 0 ? a.key : b.key;
    if (a.key < 0) less = !less;             // 3 < x
    const bool below = decide({key, less == orEqual ? StyleTable::LessEq : StyleTable::Less, {}, v.num});
    // A missing property is not above the number either. To an expression that is an error
    if (!below && !decide({key, StyleTable::Has, {}, 0})) g.v = op >= OLD_EQ ? Value::of(false) : Value::error();
    else g.v = Value::of(below == less);
    return g;
  }

  bool decide(Test t) {
    for (const Fact &f : facts_) {
      if (f.t.key != t.key) continue;
      const bool exact = f.t.op == StyleTable::Is && f.yes;                 // it is one of these few
      if (f.t.op == StyleTable::Has && !f.yes) return false;
      if (t.op == StyleTable::Has) { if (f.yes) return true; continue; }
      if (t.op == StyleTable::Is) {
        // Only what fits with the fact can still be true
        std::vector<Value> left;
        for (const Value &v : t.set) if (holds(f.t, v) == f.yes) left.push_back(v);
        t.set = left;
        if (exact && std::all_of(f.t.set.begin(), f.t.set.end(), [&](const Value &v) { return holds(t, v); })) return true;
        if (t.set.empty()) return false;
        continue;
      }
      if (exact) {
        const size_t n = (size_t)std::count_if(f.t.set.begin(), f.t.set.end(), [&](const Value &v) { return holds(t, v); });
        if (n == f.t.set.size()) return true;
        if (n == 0) return false;
      } else if (f.t.op == StyleTable::Less || f.t.op == StyleTable::LessEq) {
        const bool strict = f.t.op == StyleTable::Less && t.op == StyleTable::LessEq, loose = f.t.op == StyleTable::LessEq && t.op == StyleTable::Less;
        if (f.yes && (f.t.than < t.than || (f.t.than == t.than && !loose))) return true;
        if (!f.yes && (f.t.than > t.than || (f.t.than == t.than && !strict))) return false;
      }
    }
    if (t.op == StyleTable::Is && t.set.empty()) return false;
    throw Ask{t};
  }
  Env &env_;
  const int geom_;
  const std::vector<Fact> &facts_;
};

// ---- one zoom of the table ----

namespace {

// Styles count zooms for tiles of 512 px and the Cardputer shows them at 256, one zoom less.
// Zoom 14 is the exception: it is also what is enlarged for 15 to 18
double styleZoom(int z) { return z == 0 ? 0 : z == 14 ? 14 : z - 1; }
const double RASTER = 176;                   // px of a tile on the device
uint16_t to565(const Color &c) { const auto f = [](float v, int m) { return (int)lroundf(v * (float)m); }; return (uint16_t)(f(c.r, 31) << 11 | f(c.g, 63) << 5 | f(c.b, 31)); }
Color over(const Color &under, const Color &c, double alpha) { const float a = (float)std::max(0.0, std::min(1.0, alpha)); return {under.r + (c.r - under.r) * a, under.g + (c.g - under.g) * a, under.b + (c.b - under.b) * a, 1}; }

struct Layer {
  std::string id, type, source; double lo = 0, hi = 99;
  bool filtered = false; Expr filter;
  std::map<std::string, Expr> p;
};

struct Section {
  std::vector<std::string> sources, props, strings;
  std::vector<StyleTable::Root> roots; std::vector<StyleTable::Node> nodes; std::vector<StylePaint> paints; std::vector<uint16_t> lists;

  template <class T> static int find(std::vector<T> &v, const T &x) { for (size_t i = 0; i < v.size(); i++) if (!memcmp(&v[i], &x, sizeof(T))) return (int)i; v.push_back(x); return (int)v.size() - 1; }
  static int name(std::vector<std::string> &v, const std::string &s) { for (size_t i = 0; i < v.size(); i++) if (v[i] == s) return (int)i; v.push_back(s); return (int)v.size() - 1; }
  uint16_t code(const Value &v) {
    if (numeric(v)) { if (v.num != floor(v.num) || fabs(v.num) > 16000) bad("the number " + asText(v) + " does not fit"); return StyleTable::number((long)v.num); }
    if (v.type != Value::Str) bad("a property can only be compared with texts and numbers");
    return (uint16_t)name(strings, v.text().substr(0, 31));
  }
  std::string bytes() const {
    std::vector<uint16_t> off; std::string text;
    for (const auto *v : {&sources, &props, &strings}) for (const std::string &s : *v) { off.push_back((uint16_t)text.size()); text += s; text += '\0'; }
    if (text.size() % 2) text += '\0';
    const uint16_t n[8] = {(uint16_t)sources.size(), (uint16_t)props.size(), (uint16_t)strings.size(), (uint16_t)roots.size(), (uint16_t)nodes.size(), (uint16_t)paints.size(), (uint16_t)lists.size(), (uint16_t)text.size()};
    std::string o((const char *)n, 16);
    const auto put = [&](const void *p, size_t k) { if (k) o.append((const char *)p, k); };
    put(off.data(), off.size() * 2); put(roots.data(), roots.size() * sizeof(roots[0])); put(nodes.data(), nodes.size() * sizeof(nodes[0])); put(paints.data(), paints.size() * sizeof(paints[0])); put(lists.data(), lists.size() * 2);
    return o + text;
  }
};

class Builder {
 public:
  Builder(const Layer &l, const Keys &keys, int geom, int z, const Color &bg, Section &s) : l_(l), keys_(keys), geom_(geom), z_(z), bg_(bg), s_(s) {}
  // Where the tree of this layer starts. NOTHING: it draws nothing at this zoom
  uint16_t build() { return settle(grow({})); }

 private:
  struct Tree { bool leaf = false; uint16_t to = StyleTable::NOTHING; Test t{}; std::shared_ptr<Tree> yes, no; };
  typedef std::shared_ptr<Tree> T;

  static bool equalTrees(const T &a, const T &b) { return a->leaf && b->leaf && a->to == b->to; }
  T grow(const std::vector<Fact> &facts) {
    if (++count_ > 3000) bad("its conditions are too many");
    auto t = std::make_shared<Tree>();
    Env env; env.zoom = styleZoom(z_);
    try { t->to = leaf(env, facts); t->leaf = true; return t; }
    catch (const Ask &a) { t->t = a.t; }
    std::vector<Fact> f = facts;
    f.push_back({t->t, true}); t->yes = grow(f);
    f.back().yes = false; t->no = grow(f);
    return equalTrees(t->yes, t->no) ? t->yes : t;
  }
  // Writes the tree with every node before those it leads to
  uint16_t settle(const T &t) {
    if (t->leaf) return t->to;
    StyleTable::Node n{};
    const std::string name = t->t.key == geom_ ? "$type" : keys_.names[(size_t)t->t.key];
    n.prop = (uint8_t)Section::name(s_.props, name);
    if (s_.props.size() > (size_t)StyleTable::MAX_PROPS) bad("the style looks at too many properties");
    n.op = t->t.op;
    if (n.op == StyleTable::Less || n.op == StyleTable::LessEq) {
      double v = t->t.than;
      if (v != floor(v)) { v = floor(v); n.op = StyleTable::LessEq; }
      n.val = s_.code(Value::of(v));
    } else if (n.op == StyleTable::Is) {
      if (t->t.set.size() == 1) n.val = s_.code(t->t.set[0]);
      else {
        std::vector<uint16_t> l = {(uint16_t)t->t.set.size()};
        for (const Value &v : t->t.set) l.push_back(s_.code(v));
        const auto at = std::search(s_.lists.begin(), s_.lists.end(), l.begin(), l.end());
        n.op = StyleTable::In; n.val = (uint16_t)(at - s_.lists.begin());
        if (at == s_.lists.end()) s_.lists.insert(s_.lists.end(), l.begin(), l.end());
      }
    }
    const size_t at = s_.nodes.size();
    s_.nodes.push_back(n);
    const uint16_t yes = settle(t->yes), no = settle(t->no);
    s_.nodes[at].yes = yes; s_.nodes[at].no = no;
    if (s_.nodes.size() > 2000) bad("the style has too many conditions");
    return (uint16_t)at;
  }

  uint16_t leaf(Env &env, const std::vector<Fact> &facts) {
    Planner plan(env, geom_, facts);
    if (l_.filtered && plan.truth(plan.eval(l_.filter)) != 1) return StyleTable::NOTHING;
    const auto get = [&](const std::string &n) { const auto i = l_.p.find(l_.type + "-" + n); return i == l_.p.end() ? Value::error() : plan.constant(plan.eval(i->second)); };
    const auto number = [&](const char *n, double def) { const Value v = get(n); return v.type == Value::Num ? v.num : def; };
    Color c{0, 0, 0, 1};
    asColor(get("color"), &c);
    double alpha = number("opacity", 1) * c.a;
    StylePaint p{};
    if (l_.type == "line") {
      const double scale = RASTER / (z_ == 14 ? 512 : 256), gap = number("gap-width", 0);
      double w = number("width", 1) * scale;
      if (w <= 0) return StyleTable::NOTHING;
      if (gap > 0) w = gap * scale + 2 * w;
      if (w < 1) { alpha *= std::min(1.0, w * 1.3); w = 1; }       // no smooth edges here: thinner is paler
      // A casing adds about half a pixel to each side of a road, and gets a whole one here
      if (w < 6 && (l_.id.find("casing") != std::string::npos || l_.id.find("_case") != std::string::npos)) alpha *= 0.5;
      p.kind = StyleTable::Line; p.width = (uint8_t)std::min(31.0, 2 * floor((w - 0.4) / 2) + 1);
      // Odd widths only: a casing one pixel wider than its road would show as loose dots.
      // This way it shows on both sides or not at all
      const Value d = get("dasharray");
      if (d.type == Value::Arr && d.n >= 2 && d.arr[0].type == Value::Num && d.arr[1].type == Value::Num) {
        const double on = d.arr[0].num * w, off = d.arr[1].num * w;
        if (on > 0 && off >= 0.5) { p.on = (uint8_t)std::min(100.0, std::max(1.0, round(on))); p.off = (uint8_t)std::min(100.0, std::max(1.0, round(off))); }
      }
    } else {
      p.kind = StyleTable::Fill;
      Color e;
      if (asColor(get("outline-color"), &e) && e.a > 0) { p.edge = to565(over(bg_, e, alpha * e.a)); p.hasEdge = 1; }
    }
    if (alpha < 0.08) return StyleTable::NOTHING;
    p.color = to565(over(bg_, c, alpha));
    if (p.hasEdge && p.edge == p.color) { p.hasEdge = 0; p.edge = 0; }
    return (uint16_t)(StyleTable::LEAF | Section::find(s_.paints, p));
  }

  const Layer &l_; const Keys &keys_; const int geom_, z_; const Color bg_; Section &s_;
  int count_ = 0;
};

}  // namespace

bool compileStyle(const std::string &text, StyleResult *out, std::string *error) {
  Json j;
  *out = StyleResult();
  if (!Json::parse(text, &j, error)) return false;
  const Json *list = j.find("layers"), *sources = j.find("sources");
  if (!list || !list->is(Json::Arr)) { *error = "a style has \"layers\""; return false; }
  const auto note = [&](const std::string &s) { if (std::find(out->notes.begin(), out->notes.end(), s) == out->notes.end()) out->notes.push_back(s); };
  Keys keys; const int geom = keys.of("$type");
  std::vector<Layer> layers;
  for (const Json &l : list->arr) {
    const auto str = [&](const char *k) { const Json *v = l.find(k); return v ? v->str : std::string(); };
    const Json *layout = l.find("layout"), *paint = l.find("paint"), *vis = layout ? layout->find("visibility") : nullptr;
    if (vis && vis->str == "none") continue;
    Layer n; n.id = str("id"); n.type = str("type"); n.source = str("source-layer");
    if (n.type != "background" && n.type != "fill" && n.type != "line" && n.type != "symbol" && n.type != "fill-extrusion") { note(n.id + ": layers of type \"" + n.type + "\" are not drawn"); continue; }
    const Json *src = sources ? sources->find(str("source").c_str()) : nullptr, *kind = src ? src->find("type") : nullptr;
    if (n.type != "background" && (!kind || kind->str != "vector")) { note(n.id + ": its source is not made of vector tiles"); continue; }
    if (n.type == "symbol" && n.source != "place") { note(n.id + ": only the names of places are shown"); continue; }
    if (paint && (paint->find("fill-pattern") || paint->find("line-pattern") || paint->find("background-pattern"))) { note(n.id + ": patterns are not drawn"); continue; }
    if (const Json *z = l.find("minzoom")) n.lo = z->num;
    if (const Json *z = l.find("maxzoom")) n.hi = z->num;
    try {
      if (const Json *f = l.find("filter")) { n.filter = Expr::filter(*f, keys); n.filtered = true; }
      for (const char *p : {"color", "opacity", "width", "gap-width", "dasharray", "outline-color", "halo-color", "halo-width"}) {
        const std::string full = (n.type == "symbol" ? std::string("text") : n.type) + "-" + p;
        if (const Json *v = paint ? paint->find(full.c_str()) : nullptr) n.p[n.type + "-" + p] = Expr::compile(*v, keys, strstr(p, "color") ? Expr::WantColor : Expr::Any);
      }
    } catch (const std::runtime_error &e) { note(n.id + ": left out, " + e.what()); continue; }
    layers.push_back(std::move(n));
  }

  StyleFile head{}; memcpy(head.magic, "TMS1", 4);
  std::string body; bool any = false;
  for (int z = 0; z < StyleFile::ZOOMS; z++) {
    const double at = styleZoom(z);
    Env env; env.zoom = at;
    Color bg{1, 1, 1, 1}, label{0, 0, 0, 1}, halo{1, 1, 1, 1}; bool haloed = false;
    const std::vector<Fact> none;
    const auto plain = [&](const Layer &l, const char *p, Color *c) {       // of a style layer as a whole
      const auto i = l.p.find(p);
      if (i == l.p.end()) return false;
      try { Planner plan(env, geom, none); return asColor(plan.constant(plan.eval(i->second)), c); } catch (const Ask &) { return false; } catch (const std::runtime_error &) { return false; }
    };
    for (const Layer &l : layers) if (at >= l.lo && at < l.hi) {
      if (l.type == "background") plain(l, "background-color", &bg);
      if (l.type == "symbol") { Color c; if (plain(l, "symbol-color", &c)) { label = c; haloed = plain(l, "symbol-halo-color", &halo) && halo.a >= 0.3f; } }     // the last one counts: the largest places
    }
    if (!haloed) halo = bg;
    Section s; int prio = 0;
    for (const Layer &l : layers) {
      if (l.type == "background" || l.type == "symbol" || at < l.lo || at >= l.hi) continue;
      const Section before = s;
      try {
        StyleTable::Root r{};
        r.at = Builder(l, keys, geom, z, bg, s).build();
        if (r.at == StyleTable::NOTHING) { s = before; continue; }
        if (++prio > 250) bad("the style has too many layers");
        r.source = (uint8_t)Section::name(s.sources, l.source); r.prio = (uint8_t)prio; r.kind = l.type == "line" ? StyleTable::Line : StyleTable::Fill;
        s.roots.push_back(r);
        any = true;
      } catch (const std::runtime_error &e) { s = before; note(l.id + ": left out, " + e.what()); }
    }
    const std::string b = s.bytes();
    if (b.size() > 65535) { *error = "zoom " + std::to_string(z) + " takes more than 64 KB"; return false; }
    head.zoom[z] = {(uint32_t)(sizeof(head) + body.size()), (uint16_t)b.size(), to565(bg), to565(label), to565(halo)};
    body += b;
  }
  if (!any) { *error = "none of its layers can be drawn"; return false; }
  std::string file((const char *)&head, sizeof(head));
  file += body;
  uint32_t h = 2166136261u;
  for (char c : file) h = (h ^ (uint8_t)c) * 16777619u;
  head.id = h;
  out->file = std::string((const char *)&head, sizeof(head)) + body;
  return true;
}
