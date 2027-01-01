#include "expr.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <map>
#include <stdexcept>

typedef std::shared_ptr<const Expr> Ref;
[[noreturn]] static void bad(const std::string &why) { throw std::runtime_error(why); }

// ---- colours ----

static const struct { const char *name; uint32_t rgb; } NAMED[] = {
    {"aliceblue", 0xf0f8ff}, {"antiquewhite", 0xfaebd7}, {"aqua", 0x00ffff}, {"aquamarine", 0x7fffd4}, {"azure", 0xf0ffff}, {"beige", 0xf5f5dc},
    {"bisque", 0xffe4c4}, {"black", 0}, {"blanchedalmond", 0xffebcd}, {"blue", 0x0000ff}, {"blueviolet", 0x8a2be2}, {"brown", 0xa52a2a},
    {"burlywood", 0xdeb887}, {"cadetblue", 0x5f9ea0}, {"chartreuse", 0x7fff00}, {"chocolate", 0xd2691e}, {"coral", 0xff7f50}, {"cornflowerblue", 0x6495ed},
    {"cornsilk", 0xfff8dc}, {"crimson", 0xdc143c}, {"cyan", 0x00ffff}, {"darkblue", 0x00008b}, {"darkcyan", 0x008b8b}, {"darkgoldenrod", 0xb8860b},
    {"darkgray", 0xa9a9a9}, {"darkgreen", 0x006400}, {"darkgrey", 0xa9a9a9}, {"darkkhaki", 0xbdb76b}, {"darkmagenta", 0x8b008b}, {"darkolivegreen", 0x556b2f},
    {"darkorange", 0xff8c00}, {"darkorchid", 0x9932cc}, {"darkred", 0x8b0000}, {"darksalmon", 0xe9967a}, {"darkseagreen", 0x8fbc8f}, {"darkslateblue", 0x483d8b},
    {"darkslategray", 0x2f4f4f}, {"darkslategrey", 0x2f4f4f}, {"darkturquoise", 0x00ced1}, {"darkviolet", 0x9400d3}, {"deeppink", 0xff1493}, {"deepskyblue", 0x00bfff},
    {"dimgray", 0x696969}, {"dimgrey", 0x696969}, {"dodgerblue", 0x1e90ff}, {"firebrick", 0xb22222}, {"floralwhite", 0xfffaf0}, {"forestgreen", 0x228b22},
    {"fuchsia", 0xff00ff}, {"gainsboro", 0xdcdcdc}, {"ghostwhite", 0xf8f8ff}, {"gold", 0xffd700}, {"goldenrod", 0xdaa520}, {"gray", 0x808080},
    {"green", 0x008000}, {"greenyellow", 0xadff2f}, {"grey", 0x808080}, {"honeydew", 0xf0fff0}, {"hotpink", 0xff69b4}, {"indianred", 0xcd5c5c},
    {"indigo", 0x4b0082}, {"ivory", 0xfffff0}, {"khaki", 0xf0e68c}, {"lavender", 0xe6e6fa}, {"lavenderblush", 0xfff0f5}, {"lawngreen", 0x7cfc00},
    {"lemonchiffon", 0xfffacd}, {"lightblue", 0xadd8e6}, {"lightcoral", 0xf08080}, {"lightcyan", 0xe0ffff}, {"lightgoldenrodyellow", 0xfafad2}, {"lightgray", 0xd3d3d3},
    {"lightgreen", 0x90ee90}, {"lightgrey", 0xd3d3d3}, {"lightpink", 0xffb6c1}, {"lightsalmon", 0xffa07a}, {"lightseagreen", 0x20b2aa}, {"lightskyblue", 0x87cefa},
    {"lightslategray", 0x778899}, {"lightslategrey", 0x778899}, {"lightsteelblue", 0xb0c4de}, {"lightyellow", 0xffffe0}, {"lime", 0x00ff00}, {"limegreen", 0x32cd32},
    {"linen", 0xfaf0e6}, {"magenta", 0xff00ff}, {"maroon", 0x800000}, {"mediumaquamarine", 0x66cdaa}, {"mediumblue", 0x0000cd}, {"mediumorchid", 0xba55d3},
    {"mediumpurple", 0x9370db}, {"mediumseagreen", 0x3cb371}, {"mediumslateblue", 0x7b68ee}, {"mediumspringgreen", 0x00fa9a}, {"mediumturquoise", 0x48d1cc}, {"mediumvioletred", 0xc71585},
    {"midnightblue", 0x191970}, {"mintcream", 0xf5fffa}, {"mistyrose", 0xffe4e1}, {"moccasin", 0xffe4b5}, {"navajowhite", 0xffdead}, {"navy", 0x000080},
    {"oldlace", 0xfdf5e6}, {"olive", 0x808000}, {"olivedrab", 0x6b8e23}, {"orange", 0xffa500}, {"orangered", 0xff4500}, {"orchid", 0xda70d6},
    {"palegoldenrod", 0xeee8aa}, {"palegreen", 0x98fb98}, {"paleturquoise", 0xafeeee}, {"palevioletred", 0xdb7093}, {"papayawhip", 0xffefd5}, {"peachpuff", 0xffdab9},
    {"peru", 0xcd853f}, {"pink", 0xffc0cb}, {"plum", 0xdda0dd}, {"powderblue", 0xb0e0e6}, {"purple", 0x800080}, {"rebeccapurple", 0x663399},
    {"red", 0xff0000}, {"rosybrown", 0xbc8f8f}, {"royalblue", 0x4169e1}, {"saddlebrown", 0x8b4513}, {"salmon", 0xfa8072}, {"sandybrown", 0xf4a460},
    {"seagreen", 0x2e8b57}, {"seashell", 0xfff5ee}, {"sienna", 0xa0522d}, {"silver", 0xc0c0c0}, {"skyblue", 0x87ceeb}, {"slateblue", 0x6a5acd},
    {"slategray", 0x708090}, {"slategrey", 0x708090}, {"snow", 0xfffafa}, {"springgreen", 0x00ff7f}, {"steelblue", 0x4682b4}, {"tan", 0xd2b48c},
    {"teal", 0x008080}, {"thistle", 0xd8bfd8}, {"tomato", 0xff6347}, {"turquoise", 0x40e0d0}, {"violet", 0xee82ee}, {"wheat", 0xf5deb3},
    {"white", 0xffffff}, {"whitesmoke", 0xf5f5f5}, {"yellow", 0xffff00}, {"yellowgreen", 0x9acd32}};

static float unit(double v) { return (float)(v < 0 ? 0 : v > 1 ? 1 : v); }

bool parseColor(const std::string &css, Color *o) {
  std::string s;
  for (char c : css) s += (char)tolower((unsigned char)c);
  while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
  while (!s.empty() && isspace((unsigned char)s[0])) s.erase(0, 1);
  if (s.empty()) return false;
  if (s[0] == '#') {
    const size_t n = s.size() - 1;
    if ((n != 3 && n != 4 && n != 6 && n != 8) || s.find_first_not_of("0123456789abcdef", 1) != std::string::npos) return false;
    float v[4] = {0, 0, 0, 1};
    const size_t w = n < 6 ? 1 : 2;
    for (size_t i = 0; i * w < n; i++) { std::string h = s.substr(1 + i * w, w); if (w == 1) h += h; v[i] = (float)strtol(h.c_str(), nullptr, 16) / 255; }
    *o = {v[0], v[1], v[2], v[3]};
    return true;
  }
  if (s == "transparent") { *o = Color(); return true; }
  const size_t open = s.find('(');
  if (open == std::string::npos) {
    for (const auto &k : NAMED) if (s == k.name) { *o = {(float)(k.rgb >> 16) / 255, (float)(k.rgb >> 8 & 255) / 255, (float)(k.rgb & 255) / 255, 1}; return true; }
    return false;
  }
  const std::string fn = s.substr(0, open);
  const bool hsl = fn == "hsl" || fn == "hsla";
  if ((!hsl && fn != "rgb" && fn != "rgba") || s.back() != ')') return false;
  double v[4] = {0, 0, 0, 1}; bool pc[4] = {false, false, false, false};
  int n = 0;
  const char *p = s.c_str() + open + 1;
  for (;;) {
    while (*p && strchr(" ,/\t", *p)) p++;
    if (*p == ')') break;
    char *e;
    if (n == 4) return false;
    v[n] = strtod(p, &e);
    if (e == p) return false;
    p = e;
    if (*p == '%') { pc[n] = true; p++; } else if (!strncmp(p, "deg", 3)) p += 3;
    n++;
  }
  if (n < 3 || p[1]) return false;
  const float a = unit(pc[3] ? v[3] / 100 : v[3]);
  if (!hsl) { *o = {unit(pc[0] ? v[0] / 100 : v[0] / 255), unit(pc[1] ? v[1] / 100 : v[1] / 255), unit(pc[2] ? v[2] / 100 : v[2] / 255), a}; return true; }
  const double h = fmod(fmod(v[0], 360) + 360, 360), sat = unit(v[1] / 100), l = unit(v[2] / 100), m = sat * std::min(l, 1 - l);
  const auto f = [&](double k) { k = fmod(k + h / 30, 12); return unit(l - m * std::max(-1.0, std::min({k - 3, 9 - k, 1.0}))); };
  *o = {f(0), f(8), f(4), a};
  return true;
}

// ---- values ----

bool same(const Value &a, const Value &b) {
  if (a.type != b.type) return false;
  switch (a.type) {
    case Value::Bool: case Value::Num: return a.num == b.num;
    case Value::Str: return a.n == b.n && !memcmp(a.str, b.str, a.n);
    case Value::Col: return a.col.r == b.col.r && a.col.g == b.col.g && a.col.b == b.col.b && a.col.a == b.col.a;
    case Value::Arr: case Value::Obj:
      if (a.n != b.n) return false;
      for (uint32_t i = 0; i < a.n; i++) if (!same(a.arr[i], b.arr[i])) return false;
      return true;
    default: return true;
  }
}

static std::string numText(double d) {       // as JavaScript writes it, near enough
  if (isnan(d)) return "NaN";
  if (isinf(d)) return d < 0 ? "-Infinity" : "Infinity";
  char b[40];
  if (d == (double)(long long)d && fabs(d) < 1e15) { snprintf(b, sizeof(b), "%lld", (long long)d); return b; }
  for (int p = 1; p <= 17; p++) { snprintf(b, sizeof(b), "%.*g", p, d); if (strtod(b, nullptr) == d) break; }
  return b;
}

static std::string toText(const Value &v, bool quoted = false) {
  switch (v.type) {
    case Value::Bool: return v.num != 0 ? "true" : "false";
    case Value::Num: return numText(v.num);
    case Value::Str: {
      if (!quoted) return v.text();
      std::string o = "\"";
      for (uint32_t i = 0; i < v.n; i++) { if (v.str[i] == '"' || v.str[i] == '\\') o += '\\'; if (v.str[i] == '\n') o += "\\n"; else o += v.str[i]; }
      return o + "\"";
    }
    case Value::Col: return "rgba(" + numText(round(v.col.r * 255)) + "," + numText(round(v.col.g * 255)) + "," + numText(round(v.col.b * 255)) + "," + numText(round(v.col.a * 1e4) / 1e4) + ")";
    case Value::Arr: { std::string o = "["; for (uint32_t i = 0; i < v.n; i++) o += (i ? "," : "") + toText(v.arr[i], true); return o + "]"; }
    case Value::Obj: { std::string o = "{"; for (uint32_t i = 0; i + 1 < v.n; i += 2) o += (i ? "," : "") + toText(v.arr[i], true) + ":" + toText(v.arr[i + 1], true); return o + "}"; }
    default: return quoted ? "null" : "";
  }
}

static bool truthy(const Value &v) {
  switch (v.type) {
    case Value::Bool: case Value::Num: return v.num != 0 && !isnan(v.num);
    case Value::Str: return v.n > 0;
    case Value::Col: case Value::Arr: case Value::Obj: return true;
    default: return false;
  }
}

static bool toNumber(const Value &v, double *o) {
  if (v.type == Value::Num || v.type == Value::Bool) { *o = v.num; return true; }
  if (v.type == Value::Null) { *o = 0; return true; }
  if (v.type != Value::Str) return false;
  const std::string s = v.text();
  char *e;
  *o = strtod(s.c_str(), &e);
  while (isspace((unsigned char)*e)) e++;
  return !*e;                                // an empty text is 0
}

static bool toColor(const Value &v, Color *o) {
  if (v.type == Value::Col) { *o = v.col; return true; }
  if (v.type == Value::Str) return parseColor(v.text(), o);
  if (v.type != Value::Arr || v.n < 3 || v.n > 4) return false;
  double c[4] = {0, 0, 0, 1};
  for (uint32_t i = 0; i < v.n; i++) { if (v.arr[i].type != Value::Num) return false; c[i] = v.arr[i].num; if (c[i] < 0 || c[i] > (i < 3 ? 255 : 1)) return false; }
  *o = {(float)(c[0] / 255), (float)(c[1] / 255), (float)(c[2] / 255), (float)c[3]};
  return true;
}

bool asColor(const Value &v, Color *o) { return toColor(v, o); }
std::string asText(const Value &v) { return toText(v); }

std::string changeCase(const std::string &s, bool up) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    const unsigned char a = (unsigned char)s[i];
    if (a < 0x80) { o += (char)(up ? toupper(a) : tolower(a)); continue; }
    if (a < 0xC3 || a > 0xD1 || i + 1 >= s.size()) { o += (char)a; continue; }
    unsigned c = (a & 0x1Fu) << 6 | ((unsigned char)s[++i] & 0x3Fu);
    const auto shift = [&](unsigned lo, unsigned hi, unsigned by) { if (up && c >= lo + by && c <= hi + by) c -= by; else if (!up && c >= lo && c <= hi) c += by; else return false; return true; };
    const bool oddUp = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E);          // pairs that start at an odd number
    if (c == 0xD7 || c == 0xF7 || c == 0xFF || c == 0x130 || c == 0x131 || c == 0x138 || c == 0x149 || c == 0x178 || c == 0x17F || c == 0x3A2 || c == 0x3C2) {}
    else if (c >= 0x100 && c <= 0x17E) { if (oddUp) { if (up && c % 2 == 0) c--; else if (!up && c % 2) c++; } else c = up ? c & ~1u : c | 1u; }
    else if (shift(0xC0, 0xDE, 32) || shift(0x391, 0x3A9, 32) || shift(0x410, 0x42F, 32) || shift(0x400, 0x40F, 80)) {}
    o += (char)(0xC0 | c >> 6); o += (char)(0x80 | (c & 63));
  }
  return o;
}

static size_t chars(const Value &s) { size_t k = 0; for (uint32_t i = 0; i < s.n; i++) k += (s.str[i] & 0xC0) != 0x80; return k; }
static uint32_t byteAt(const Value &s, long chr) { uint32_t i = 0; while (i < s.n && chr > 0) { i++; while (i < s.n && (s.str[i] & 0xC0) == 0x80) i++; chr--; } return i; }

Value Expr::mix(Env &env, const Value &a, const Value &b, double t) {
  if (a.type == Value::Num && b.type == Value::Num) return Value::of(a.num + (b.num - a.num) * t);
  const float f = (float)t;
  if (a.type == Value::Col && b.type == Value::Str) { Color c; return toColor(b, &c) ? mix(env, a, Value::of(c), t) : Value::error(); }
  if (b.type == Value::Col && a.type == Value::Str) { Color c; return toColor(a, &c) ? mix(env, Value::of(c), b, t) : Value::error(); }
  if (a.type == Value::Col && b.type == Value::Col)
    return Value::of(Color{a.col.r + (b.col.r - a.col.r) * f, a.col.g + (b.col.g - a.col.g) * f, a.col.b + (b.col.b - a.col.b) * f, a.col.a + (b.col.a - a.col.a) * f});
  if (a.type == Value::Arr && b.type == Value::Arr && a.n == b.n) {
    std::vector<Value> o;
    for (uint32_t i = 0; i < a.n; i++) { o.push_back(mix(env, a.arr[i], b.arr[i], t)); if (o.back().type == Value::Error) return Value::error(); }
    return env.keep(std::move(o));
  }
  return Value::error();
}

// ---- operators ----

static const struct { const char *name; Op op; int lo, hi; } PLAIN[] = {      // operators that only evaluate their arguments
    {"id", ID, 0, 0}, {"geometry-type", GEOM, 0, 0}, {"zoom", ZOOM, 0, 0}, {"==", EQ, 2, 2}, {"!=", NE, 2, 2}, {"<", LT, 2, 2}, {">", GT, 2, 2}, {"<=", LE, 2, 2},
    {">=", GE, 2, 2}, {"all", ALL, 0, 999}, {"any", ANY, 0, 999}, {"none", NONE, 0, 999}, {"!", NOT, 1, 1}, {"concat", CONCAT, 1, 999}, {"to-string", TO_STR, 1, 1},
    {"to-number", TO_NUM, 1, 999}, {"to-boolean", TO_BOOL, 1, 1}, {"to-color", TO_COLOR, 1, 999}, {"to-rgba", TO_RGBA, 1, 1}, {"number", IS_NUM, 1, 999},
    {"string", IS_STR, 1, 999}, {"boolean", IS_BOOL, 1, 999}, {"object", IS_OBJ, 1, 999}, {"rgb", RGB, 3, 3}, {"rgba", RGB, 4, 4}, {"upcase", UP, 1, 1},
    {"downcase", DOWN, 1, 1}, {"+", ADD, 0, 999}, {"-", SUB, 1, 2}, {"*", MUL, 0, 999}, {"/", DIV, 2, 2}, {"%", MOD, 2, 2}, {"^", POW, 2, 2}, {"min", MIN, 0, 999},
    {"max", MAX, 0, 999}, {"abs", ABS, 1, 1}, {"ceil", CEIL, 1, 1}, {"floor", FLOOR, 1, 1}, {"round", ROUND, 1, 1}, {"sqrt", SQRT, 1, 1}, {"ln", LN, 1, 1},
    {"log2", LOG2, 1, 1}, {"log10", LOG10, 1, 1}, {"sin", SIN, 1, 1}, {"cos", COS, 1, 1}, {"tan", TAN, 1, 1}, {"asin", ASIN, 1, 1}, {"acos", ACOS, 1, 1},
    {"atan", ATAN, 1, 1}, {"length", LENGTH, 1, 1}, {"at", AT, 2, 2}, {"index-of", INDEX_OF, 2, 3}, {"slice", SLICE, 2, 3}, {"in", IN, 2, 2}, {"typeof", TYPEOF, 1, 1},
    {"split", SPLIT, 2, 2}, {"join", JOIN, 2, 2}};

// The y of the curve (0,0) (x1,y1) (x2,y2) (1,1) at x
static double bezier(const std::vector<Value> &c, double x) {
  const auto f = [](double a, double b, double t) { const double u = 1 - t; return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t; };
  double lo = 0, hi = 1;
  for (int i = 0; i < 40; i++) { const double t = (lo + hi) / 2; (f(c[0].num, c[2].num, t) < x ? lo : hi) = t; }
  return f(c[1].num, c[3].num, (lo + hi) / 2);
}
double Expr::ease(double base, double x, double lo, double hi) {
  const double d = hi - lo, p = x - lo;
  return d == 0 ? 0 : base == 1 ? p / d : (pow(base, p) - 1) / (pow(base, d) - 1);
}

double Expr::between(size_t i, double x) const {
  const double t = ease(base_, x, lit_[i - 1].num, lit_[i].num);
  return curve_.empty() ? t : bezier(curve_, t);
}

struct Compiler {
  Keys &keys;
  std::map<std::string, Ref> vars;

  static Ref done(Expr &e) {
    for (const Ref &r : e.a_) { e.feature_ |= r->feature_; e.zoom_ |= r->zoom_; e.geom_ |= r->geom_; }
    return std::make_shared<Expr>(std::move(e));
  }
  static Env &own(Expr &e) { if (!e.own_) e.own_ = std::make_shared<Env>(); return *e.own_; }

  static Value literal(Env &o, const Json &j) {
    switch (j.type) {
      case Json::Bool: return Value::of(j.num != 0);
      case Json::Num: return Value::of(j.num);
      case Json::Str: return o.keep(j.str);
      case Json::Arr: { std::vector<Value> v; for (const Json &x : j.arr) v.push_back(literal(o, x)); return o.keep(std::move(v)); }
      case Json::Obj: { std::vector<Value> v; for (const auto &m : j.obj) { v.push_back(o.keep(m.first)); v.push_back(literal(o, m.second)); } return o.keep(std::move(v), Value::Obj); }
      default: return Value();
    }
  }
  Ref lit(const Json &j, Expr::Want want = Expr::Any) {
    Expr e;
    Color c;
    if (want == Expr::WantColor && j.is(Json::Str)) { if (!parseColor(j.str, &c)) bad("not a colour: " + j.str); e.lit_.push_back(Value::of(c)); }
    else e.lit_.push_back(literal(own(e), j));
    return done(e);
  }
  Ref get(const std::string &name, int op = GET) { Expr e; e.op_ = op; e.key_ = keys.of(name); e.feature_ = true; return done(e); }
  Ref node(int op, std::vector<Ref> a) { Expr e; e.op_ = op; e.a_ = std::move(a); return done(e); }

  Ref tokens(const std::string &s) {         // "{name:latin} {ele}"
    std::vector<Ref> parts;
    size_t at = 0;
    for (;;) {
      const size_t o = s.find('{', at), c = o == std::string::npos ? o : s.find('}', o);
      if (c == std::string::npos) break;
      if (o > at) { Json j; j.type = Json::Str; j.str = s.substr(at, o - at); parts.push_back(lit(j)); }
      parts.push_back(get(s.substr(o + 1, c - o - 1)));
      at = c + 1;
    }
    if (at < s.size() || parts.empty()) { Json j; j.type = Json::Str; j.str = s.substr(at); parts.push_back(lit(j)); }
    return parts.size() == 1 && parts[0]->op_ == LIT ? parts[0] : node(CONCAT, std::move(parts));
  }

  static void rising(const std::vector<Value> &s) { for (size_t i = 1; i < s.size(); i++) if (!(s[i].num > s[i - 1].num)) bad("stops must rise"); }

  Ref expr(const Json &j, Expr::Want want) {
    if (j.is(Json::Obj)) bad("an object has to be in [\"literal\", ...]");
    if (!j.is(Json::Arr)) return lit(j, want);
    if (j.arr.empty() || !j.arr[0].is(Json::Str)) bad("an expression starts with the name of an operator");
    const std::string &op = j.arr[0].str;
    const std::vector<Json> &a = j.arr;
    const size_t n = a.size() - 1;
    const auto need = [&](size_t lo, size_t hi) { if (n < lo || n > hi) bad("wrong number of arguments for \"" + op + "\""); };
    if (op == "literal") { need(1, 1); return lit(a[1]); }
    if (op == "get" || op == "has") {
      need(1, 2);
      if (n == 1 && a[1].is(Json::Str)) return get(a[1].str, op == "get" ? GET : HAS);
      if (n == 1) bad("the name of a property has to be a plain text");
      return node(op == "get" ? GET_IN : HAS_IN, {expr(a[1], Expr::Any), expr(a[2], Expr::Any)});
    }
    if (op == "let") {
      if (n < 1 || n % 2 == 0) bad("\"let\" takes pairs and a result");
      const auto before = vars;
      for (size_t i = 1; i < n; i += 2) { if (!a[i].is(Json::Str)) bad("the name of a variable has to be a text"); Ref r = expr(a[i + 1], Expr::Any); vars[a[i].str] = r; }
      Ref r = expr(a[n], want);
      vars = before;
      return r;
    }
    if (op == "var") { need(1, 1); const auto v = vars.find(a[1].str); if (v == vars.end()) bad("unknown variable " + a[1].str); return v->second; }
    if (op == "case") {
      if (n < 3 || n % 2 == 0) bad("\"case\" takes pairs and a fallback");
      std::vector<Ref> r;
      for (size_t i = 1; i <= n; i++) r.push_back(expr(a[i], i % 2 && i < n ? Expr::Any : want));
      return node(CASE, std::move(r));
    }
    if (op == "coalesce") { need(1, 999); std::vector<Ref> r; for (size_t i = 1; i <= n; i++) r.push_back(expr(a[i], want)); return node(COALESCE, std::move(r)); }
    if (op == "match") {
      if (n < 4 || n % 2) bad("\"match\" takes an input, pairs and a fallback");
      Expr e; e.op_ = MATCH;
      e.a_.push_back(expr(a[1], Expr::Any));
      for (size_t i = 2; i < n; i += 2) {
        const auto label = [&](const Json &l) {
          if (!l.is(Json::Str) && !l.is(Json::Num)) bad("labels have to be texts or numbers");
          if (l.is(Json::Num) && l.num != floor(l.num)) bad("labels have to be whole numbers");
          const Value v = literal(own(e), l);
          for (const Value &o : e.lit_) { if (o.type != v.type) bad("labels of two kinds"); if (same(o, v)) bad("the same label twice"); }
          e.lit_.push_back(v); e.jump_.push_back((int)e.a_.size());
        };
        if (a[i].is(Json::Arr)) { if (a[i].arr.empty()) bad("no labels"); for (const Json &l : a[i].arr) label(l); } else label(a[i]);
        e.a_.push_back(expr(a[i + 1], want));
      }
      e.a_.push_back(expr(a[n], want));
      return done(e);
    }
    if (op == "step") {
      if (n < 2 || n % 2) bad("\"step\" takes an input, an output and pairs");
      Expr e; e.op_ = STEP;
      e.a_ = {expr(a[1], Expr::Any), expr(a[2], want)};
      for (size_t i = 3; i < n; i += 2) { if (!a[i].is(Json::Num)) bad("stops have to be numbers"); e.lit_.push_back(Value::of(a[i].num)); e.a_.push_back(expr(a[i + 1], want)); }
      rising(e.lit_);
      return done(e);
    }
    if (op.compare(0, 11, "interpolate") == 0) {     // the other colour spaces are mixed as RGB
      if (n < 4 || n % 2 || !a[1].is(Json::Arr) || a[1].arr.empty()) bad("\"interpolate\" takes a curve, an input and pairs");
      Expr e; e.op_ = INTERP;
      const std::vector<Json> &c = a[1].arr;
      if (c[0].str == "exponential") { if (c.size() != 2 || !c[1].is(Json::Num)) bad("no base"); e.base_ = c[1].num; }
      else if (c[0].str == "cubic-bezier" && c.size() == 5) { for (size_t i = 1; i < 5; i++) { if (!(c[i].num >= 0 && c[i].num <= 1)) bad("the curve leaves 0..1"); e.curve_.push_back(Value::of(c[i].num)); } }
      else if (c[0].str != "linear") bad("the curve \"" + c[0].str + "\" is not supported");
      if (op != "interpolate") want = Expr::WantColor;
      e.a_.push_back(expr(a[2], Expr::Any));
      for (size_t i = 3; i < n; i += 2) { if (!a[i].is(Json::Num)) bad("stops have to be numbers"); e.lit_.push_back(Value::of(a[i].num)); e.a_.push_back(expr(a[i + 1], want)); }
      rising(e.lit_);
      return done(e);
    }
    if (op == "array") {                     // the item type and the length are checked when they are given
      Expr e; e.op_ = IS_ARR;
      need(1, 3);
      if (n > 1) { if (!a[1].is(Json::Str) || (a[1].str != "string" && a[1].str != "number" && a[1].str != "boolean")) bad("unknown item type"); e.key_ = a[1].str == "string" ? Value::Str : a[1].str == "number" ? Value::Num : Value::Bool; }
      e.base_ = n > 2 && a[2].is(Json::Num) ? a[2].num : -1;
      e.a_.push_back(expr(a[n], Expr::Any));
      return done(e);
    }
    if (op == "format") {                    // one font and size a label: only the texts are used
      std::vector<Ref> r;
      for (size_t i = 1; i <= n; i++) if (!a[i].is(Json::Obj)) r.push_back(expr(a[i], Expr::Any));
      if (r.empty()) bad("\"format\" without a text");
      return node(FORMAT, std::move(r));
    }
    if (op == "image") { need(1, 2); return node(IMAGE, {expr(a[1], Expr::Any)}); }
    if (op == "number-format") {
      need(2, 2);
      Expr e; e.op_ = NUM_FORMAT;
      e.a_.push_back(expr(a[1], Expr::Any));
      const Json *lo = a[2].find("min-fraction-digits"), *hi = a[2].find("max-fraction-digits");
      if (a[2].find("currency") || a[2].find("unit")) bad("currencies and units are not supported");
      e.lit_ = {Value::of(lo ? lo->num : 0.0), Value::of(hi ? hi->num : std::max(3.0, lo ? lo->num : 0))};
      return done(e);
    }
    if (op == "pi" || op == "e" || op == "ln2") { need(0, 0); Json k; k.type = Json::Num; k.num = op == "pi" ? M_PI : op == "e" ? M_E : M_LN2; return lit(k); }
    for (const auto &p : PLAIN) if (op == p.name) {
      need((size_t)p.lo, (size_t)p.hi);
      Expr e; e.op_ = p.op;
      e.zoom_ = p.op == ZOOM; e.feature_ = p.op == ID || p.op == GEOM; e.geom_ = p.op == GEOM;
      for (size_t i = 1; i <= n; i++) e.a_.push_back(expr(a[i], Expr::Any));
      return done(e);
    }
    bad("\"" + op + "\" is not supported");
  }

  // {"base": 1.2, "stops": [[5, 1], [10, 4]], "property": "ele", "type": "exponential", "default": 0}
  Ref function(const Json &j, Expr::Want want) {
    const Json *prop = j.find("property"), *stops = j.find("stops"), *type = j.find("type"), *base = j.find("base"), *def = j.find("default");
    const std::string kind = type ? type->str : "";
    Expr in; in.op_ = ZOOM; in.zoom_ = true;
    Ref input = prop ? get(prop->str) : done(in);
    const Ref other = def ? value(*def, want) : nullptr;
    if (kind == "identity") return other ? node(COALESCE, {input, other}) : input;
    if (!stops || stops->arr.empty()) bad("a function without stops");
    Expr e;
    bool smooth = true;
    for (const Json &s : stops->arr) {
      if (s.arr.size() != 2 || s.arr[0].is(Json::Obj)) bad("stops with both a zoom and a property are not supported");
      const Json &v = s.arr[1];
      smooth &= v.is(Json::Num) || (want == Expr::WantColor && v.is(Json::Str)) || (v.is(Json::Arr) && !v.arr.empty() && v.arr[0].is(Json::Num));
    }
    const bool words = !stops->arr[0].arr[0].is(Json::Num);
    if (kind == "categorical" || (prop && words)) {
      e.op_ = MATCH; e.a_.push_back(input);
      for (const Json &s : stops->arr) { e.lit_.push_back(literal(own(e), s.arr[0])); e.jump_.push_back((int)e.a_.size()); e.a_.push_back(value(s.arr[1], want)); }
      e.a_.push_back(other ? other : lit(Json()));
      return done(e);
    }
    if (words) bad("stops have to be numbers");
    if (kind == "interval" || !smooth) {
      e.op_ = STEP; e.a_ = {input, value(stops->arr[0].arr[1], want)};
      for (size_t i = 1; i < stops->arr.size(); i++) { e.lit_.push_back(Value::of(stops->arr[i].arr[0].num)); e.a_.push_back(value(stops->arr[i].arr[1], want)); }
    } else {
      e.op_ = INTERP; e.base_ = base ? base->num : 1; e.a_.push_back(input);
      for (const Json &s : stops->arr) { e.lit_.push_back(Value::of(s.arr[0].num)); e.a_.push_back(value(s.arr[1], want)); }
    }
    for (size_t i = 1; i < e.lit_.size();) {       // of two stops at the same place the first counts
      if (e.lit_[i].num != e.lit_[i - 1].num) { i++; continue; }
      e.lit_.erase(e.lit_.begin() + (long)i); e.a_.erase(e.a_.begin() + (long)(i + (e.op_ == STEP ? 2 : 1)));
    }
    rising(e.lit_);
    if (!prop || !other) return done(e);
    return node(CASE, {node(EQ, {node(TYPEOF, {input}), lit(text("number"))}), done(e), other});
  }
  static Json text(const char *s) { Json j; j.type = Json::Str; j.str = s; return j; }

  Ref value(const Json &j, Expr::Want want) {        // a constant, which an array without an operator is too
    if (j.is(Json::Obj)) return function(j, want);
    if (j.is(Json::Arr) && !j.arr.empty() && j.arr[0].is(Json::Str)) return expr(j, want);
    if (j.is(Json::Str) && want == Expr::WantText) return tokens(j.str);
    return lit(j, want);
  }

  static bool isNew(const Json &f) {         // the rule is the one of the specification
    if (f.is(Json::Bool)) return true;
    if (!f.is(Json::Arr) || f.arr.empty()) return false;
    const std::string &op = f.arr[0].str;
    const size_t n = f.arr.size();
    if (op == "has") return n >= 2 && f.arr[1].str != "$id" && f.arr[1].str != "$type";
    if (op == "in") return n >= 3 && (!f.arr[1].is(Json::Str) || f.arr[2].is(Json::Arr));
    if (op == "!in" || op == "!has" || op == "none") return false;
    if (op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=") return n != 3 || f.arr[1].is(Json::Arr) || f.arr[2].is(Json::Arr);
    if (op == "any" || op == "all") { for (size_t i = 1; i < n; i++) if (!isNew(f.arr[i])) return false; return true; }
    return true;
  }
  Ref old(const Json &f) {
    if (f.is(Json::Null)) { Json t; t.type = Json::Bool; t.num = 1; return lit(t); }
    if (!f.is(Json::Arr) || f.arr.empty()) bad("not a filter");
    const std::string &op = f.arr[0].str;
    const size_t n = f.arr.size();
    if (op == "all" || op == "any" || op == "none") {
      std::vector<Ref> r;
      for (size_t i = 1; i < n; i++) r.push_back(isNew(f.arr[i]) && f.arr[i].is(Json::Arr) && f.arr[i].arr[0].str != "has" ? expr(f.arr[i], Expr::Any) : old(f.arr[i]));
      return node(op == "all" ? ALL : op == "any" ? ANY : NONE, std::move(r));
    }
    if (n < 2 || !f.arr[1].is(Json::Str)) bad("a filter without a property");
    const std::string &k = f.arr[1].str;
    const auto subject = [&] { Expr e; e.feature_ = true; if (k == "$type") e.op_ = OLD_TYPE; else if (k == "$id") e.op_ = ID; else return get(k); return done(e); };
    const auto negated = [&](Ref r) { return node(NOT, {r}); };
    if (op == "has" || op == "!has") { Ref r = k == "$id" ? node(NOT, {node(OLD_EQ, {subject(), lit(Json())})}) : get(k, HAS); return op == "has" ? r : negated(r); }
    if (op == "in" || op == "!in") { std::vector<Ref> r; for (size_t i = 2; i < n; i++) r.push_back(node(OLD_EQ, {subject(), lit(f.arr[i])})); Ref x = node(ANY, std::move(r)); return op == "in" ? x : negated(x); }
    if (n != 3) bad("a comparison takes a property and a value");
    const std::vector<Ref> two = {subject(), lit(f.arr[2])};
    if (op == "==") return node(OLD_EQ, two);
    if (op == "!=") return negated(node(OLD_EQ, two));
    if (op == "<") return node(OLD_LT, two);
    if (op == ">") return node(OLD_GT, two);
    if (op == "<=") return node(OLD_LE, two);
    if (op == ">=") return node(OLD_GE, two);
    bad("the filter \"" + op + "\" is not supported");
  }
};

Expr Expr::compile(const Json &j, Keys &keys, Want want) { Compiler c{keys, {}}; return *c.value(j, want); }
Expr Expr::filter(const Json &j, Keys &keys) { Compiler c{keys, {}}; return *(Compiler::isNew(j) ? c.expr(j, Any) : c.old(j)); }

bool Expr::mentions(int key) const {
  if ((op_ == GET || op_ == HAS) && key_ == key) return true;
  for (const Ref &r : a_) if (r->mentions(key)) return true;
  return false;
}

// ---- evaluation ----

static Value grouped(Env &env, double v, int lo, int hi) {
  char b[64]; snprintf(b, sizeof(b), "%.*f", hi < 0 ? 0 : hi > 20 ? 20 : hi, fabs(v));
  std::string s = b;
  size_t dot = s.find('.');
  if (dot != std::string::npos) { while (s.size() - dot - 1 > (size_t)lo && s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); } else dot = s.size();
  for (long i = (long)dot - 3; i > 0; i -= 3) s.insert((size_t)i, ",");
  return env.keep((v < 0 ? "-" : "") + s);
}

Value Expr::eval(Env &env) const {
  if (op_ == LIT) return lit_[0];
  const auto arg = [&](size_t i) { return a_[i]->eval(env); };
  switch (op_) {                             // those that do not evaluate everything
    case GET: { if (!env.feature) return Value(); const Value v = env.feature->get(key_); return v.type == Value::None ? Value() : v; }
    case HAS: return Value::of(env.feature && env.feature->get(key_).type != Value::None);
    case ID: return env.feature ? env.feature->id() : Value();
    case ZOOM: return Value::of(env.zoom);
    case GEOM: case OLD_TYPE: {
      static const char *const ONE[] = {"Unknown", "Point", "LineString", "Polygon"}, *const MANY[] = {"Unknown", "MultiPoint", "MultiLineString", "MultiPolygon"};
      const int g = env.feature ? env.feature->geom() : 0;
      const char *s = op_ == GEOM && env.feature && env.feature->multi() ? MANY[g] : ONE[g];
      return Value::of(s, strlen(s));
    }
    case ALL: for (const Ref &r : a_) { const Value v = r->eval(env); if (v.type != Value::Bool) return Value::error(); if (v.num == 0) return v; } return Value::of(true);
    case ANY: case NONE: for (const Ref &r : a_) { const Value v = r->eval(env); if (v.type != Value::Bool) return Value::error(); if (v.num != 0) return Value::of(op_ == ANY); } return Value::of(op_ == NONE);
    case CASE: for (size_t i = 0; i + 1 < a_.size(); i += 2) { const Value v = arg(i); if (v.type != Value::Bool) return Value::error(); if (v.num != 0) return arg(i + 1); } return a_.back()->eval(env);
    case COALESCE: { Value v; for (const Ref &r : a_) { v = r->eval(env); if (v.type != Value::Null) return v; } return v; }
    case MATCH: { const Value v = arg(0); for (size_t i = 0; i < lit_.size(); i++) if (same(v, lit_[i])) return arg((size_t)jump_[i]); return v.type == Value::Error ? v : a_.back()->eval(env); }
    case STEP: {
      const Value x = arg(0);
      if (x.type != Value::Num || isnan(x.num)) return Value::error();
      size_t i = 0; while (i < lit_.size() && x.num >= lit_[i].num) i++;
      return arg(1 + i);
    }
    case INTERP: {
      const Value x = arg(0);
      if (x.type != Value::Num || isnan(x.num)) return Value::error();
      size_t i = 0; while (i < lit_.size() && x.num >= lit_[i].num) i++;
      if (i == 0) return arg(1);
      if (i == lit_.size()) return arg(i);
      return mix(env, arg(i), arg(i + 1), between(i, x.num));
    }
    case IS_NUM: case IS_STR: case IS_BOOL: case IS_OBJ: {
      const Value::Type t = op_ == IS_NUM ? Value::Num : op_ == IS_STR ? Value::Str : op_ == IS_BOOL ? Value::Bool : Value::Obj;
      for (const Ref &r : a_) { const Value v = r->eval(env); if (v.type == t) return v; }
      return Value::error();
    }
    case TO_NUM: for (const Ref &r : a_) { double d; if (toNumber(r->eval(env), &d)) return Value::of(d); } return Value::error();
    case TO_COLOR: for (const Ref &r : a_) { Color c; if (toColor(r->eval(env), &c)) return Value::of(c); } return Value::error();
    case CONCAT: case FORMAT: { std::string s; for (const Ref &r : a_) { const Value v = r->eval(env); if (v.type == Value::Error) return v; s += toText(v); } return env.keep(std::move(s)); }
    case ADD: case MUL: case MIN: case MAX: {
      double d = op_ == ADD ? 0 : op_ == MUL ? 1 : op_ == MIN ? INFINITY : -INFINITY;
      for (const Ref &r : a_) { const Value v = r->eval(env); if (v.type != Value::Num) return Value::error(); d = op_ == ADD ? d + v.num : op_ == MUL ? d * v.num : op_ == MIN ? std::min(d, v.num) : std::max(d, v.num); }
      return Value::of(d);
    }
    case RGB: {
      double c[4] = {0, 0, 0, 1};
      for (size_t i = 0; i < a_.size(); i++) { const Value v = arg(i); if (v.type != Value::Num || v.num < 0 || v.num > (i < 3 ? 255 : 1)) return Value::error(); c[i] = v.num; }
      return Value::of(Color{(float)(c[0] / 255), (float)(c[1] / 255), (float)(c[2] / 255), (float)c[3]});
    }
  }
  Value v[3];
  for (size_t i = 0; i < a_.size() && i < 3; i++) { v[i] = arg(i); if (v[i].type == Value::Error) return v[i]; }
  const Value &x = v[0], &y = v[1];
  const double d = x.num;
  const bool num = x.type == Value::Num && (a_.size() < 2 || y.type == Value::Num);
  const auto math = [&](double r) { return num ? Value::of(r) : Value::error(); };
  const auto order = [&](bool old) {         // -2: cannot be compared
    if (num) return d < y.num ? -1 : d > y.num ? 1 : d == y.num ? 0 : -2;
    if (x.type != Value::Str || y.type != Value::Str) return old ? -2 : -3;
    const int c = memcmp(x.str, y.str, std::min(x.n, y.n));
    return c ? (c < 0 ? -1 : 1) : x.n < y.n ? -1 : x.n > y.n;
  };
  switch (op_) {
    case EQ: case OLD_EQ: return Value::of(same(x, y));
    case NE: return Value::of(!same(x, y));
    case LT: case GT: case LE: case GE: { const int c = order(false); if (c == -3) return Value::error(); return Value::of(op_ == LT ? c == -1 : op_ == GT ? c == 1 : op_ == LE ? c == -1 || c == 0 : c == 1 || c == 0); }
    case OLD_LT: return Value::of(order(true) == -1);
    case OLD_GT: return Value::of(order(true) == 1);
    case OLD_LE: { const int c = order(true); return Value::of(c == -1 || c == 0); }
    case OLD_GE: { const int c = order(true); return Value::of(c == 1 || c == 0); }
    case NOT: return x.type == Value::Bool ? Value::of(d == 0) : Value::error();
    case TO_STR: return x.type == Value::Str ? x : env.keep(toText(x));
    case TO_BOOL: return Value::of(truthy(x));
    case TO_RGBA: { Color c; if (!toColor(x, &c)) return Value::error(); return env.keep(std::vector<Value>{Value::of(c.r * 255.0), Value::of(c.g * 255.0), Value::of(c.b * 255.0), Value::of((double)c.a)}); }
    case IS_ARR: if (x.type != Value::Arr || (base_ >= 0 && x.n != base_)) return Value::error(); if (key_ >= 0) for (uint32_t i = 0; i < x.n; i++) if (x.arr[i].type != key_) return Value::error(); return x;
    case UP: case DOWN: { if (x.type != Value::Str) return Value::error(); return env.keep(changeCase(x.text(), op_ == UP)); }
    case SUB: return a_.size() == 1 ? math(-d) : math(d - y.num);
    case DIV: return math(d / y.num);
    case MOD: return math(fmod(d, y.num));
    case POW: return math(pow(d, y.num));
    case ABS: return math(fabs(d));
    case CEIL: return math(ceil(d));
    case FLOOR: return math(floor(d));
    case ROUND: return math(round(d));
    case SQRT: return math(sqrt(d));
    case LN: return math(log(d));
    case LOG2: return math(log2(d));
    case LOG10: return math(log10(d));
    case SIN: return math(sin(d));
    case COS: return math(cos(d));
    case TAN: return math(tan(d));
    case ASIN: return math(asin(d));
    case ACOS: return math(acos(d));
    case ATAN: return math(atan(d));
    case LENGTH: return x.type == Value::Str ? Value::of((double)chars(x)) : x.type == Value::Arr ? Value::of((double)x.n) : Value::error();
    case AT: return x.type == Value::Num && y.type == Value::Arr && d >= 0 && d < y.n && d == floor(d) ? y.arr[(uint32_t)d] : Value::error();
    case GET_IN: case HAS_IN: {
      if (x.type != Value::Str || y.type != Value::Obj) return Value::error();
      for (uint32_t i = 0; i + 1 < y.n; i += 2) if (same(y.arr[i], x)) return op_ == GET_IN ? y.arr[i + 1] : Value::of(true);
      return op_ == GET_IN ? Value() : Value::of(false);
    }
    case IN: case INDEX_OF: {
      if (x.type == Value::Arr || x.type == Value::Obj) return Value::error();
      long at = -1, from = a_.size() > 2 && v[2].type == Value::Num ? (long)v[2].num : 0;
      if (y.type == Value::Arr) { if (from < 0) from = std::max(0L, (long)y.n + from); for (uint32_t i = (uint32_t)from; i < y.n && at < 0; i++) if (same(x, y.arr[i])) at = (long)i; }
      else if (y.type == Value::Str) {
        const std::string s = y.text(), what = toText(x, x.type == Value::Null);
        const size_t p = s.find(what, byteAt(y, from));
        if (p != std::string::npos) at = (long)chars(Value::of(y.str, p));
      } else if (op_ == IN && y.type == Value::Null) return Value::of(false);
      else return Value::error();
      return op_ == IN ? Value::of(at >= 0) : Value::of((double)at);
    }
    case SLICE: {
      if (y.type != Value::Num || (x.type != Value::Str && x.type != Value::Arr)) return Value::error();
      const long n = x.type == Value::Str ? (long)chars(x) : (long)x.n;
      long b = (long)y.num, e = a_.size() > 2 && v[2].type == Value::Num ? (long)v[2].num : n;
      b = std::min(n, b < 0 ? std::max(0L, n + b) : b); e = std::min(n, e < 0 ? std::max(0L, n + e) : e);
      if (e < b) e = b;
      Value o = x;
      if (x.type == Value::Arr) { o.arr = x.arr + b; o.n = (uint32_t)(e - b); } else { const uint32_t p = byteAt(x, b); o.str = x.str + p; o.n = byteAt(x, e) - p; }
      return o;
    }
    case TYPEOF: {
      std::string s;
      switch (x.type) { case Value::Bool: s = "boolean"; break; case Value::Num: s = "number"; break; case Value::Str: s = "string"; break; case Value::Col: s = "color"; break; case Value::Obj: s = "object"; break;
        case Value::Arr: { Value::Type t = x.n ? x.arr[0].type : Value::Null; for (uint32_t i = 1; i < x.n; i++) if (x.arr[i].type != t) t = Value::Null;
          s = std::string("array<") + (t == Value::Num ? "number" : t == Value::Str ? "string" : t == Value::Bool ? "boolean" : "value") + ", " + std::to_string(x.n) + ">"; break; }
        default: s = "null"; }
      return env.keep(s);
    }
    case NUM_FORMAT: return x.type == Value::Num ? grouped(env, d, (int)lit_[0].num, (int)lit_[1].num) : Value::error();
    case IMAGE: return x;
    case SPLIT: {
      if (x.type != Value::Str || y.type != Value::Str) return Value::error();
      const std::string s = x.text(), by = y.text(); std::vector<Value> o; size_t at = 0;
      if (by.empty()) { for (long i = 0; i < (long)chars(x); i++) { const uint32_t p = byteAt(x, i); o.push_back(Value::of(x.str + p, byteAt(x, i + 1) - p)); } return env.keep(std::move(o)); }
      for (size_t p; (p = s.find(by, at)) != std::string::npos; at = p + by.size()) o.push_back(Value::of(x.str + at, p - at));
      o.push_back(Value::of(x.str + at, s.size() - at));
      return env.keep(std::move(o));
    }
    case JOIN: { if (x.type != Value::Arr || y.type != Value::Str) return Value::error(); std::string s; for (uint32_t i = 0; i < x.n; i++) s += (i ? y.text() : "") + toText(x.arr[i]); return env.keep(std::move(s)); }
  }
  return Value::error();
}
