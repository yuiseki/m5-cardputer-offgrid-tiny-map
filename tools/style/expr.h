// Expressions, filters and functions of the MapLibre Style Spec.
//
// Written from the specification, https://maplibre.org/maplibre-style-spec/expressions/
// An expression is compiled once and evaluated for every feature, so names of properties
// are numbers by then, and nothing is allocated unless the result is a new text.
#pragma once

#include <stdint.h>
#include <string.h>

#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "json.h"

struct Color { float r = 0, g = 0, b = 0, a = 0; };          // 0..1, not premultiplied
bool parseColor(const std::string &css, Color *out);

// Points into the style, the tile or the arena of the Env: valid until the next feature
struct Value {
  enum Type : uint8_t { None, Error, Null, Bool, Num, Str, Col, Arr, Obj } type = Null;   // None: the property is missing
  uint32_t n = 0;                            // bytes of a Str, items of an Arr, 2 x members of an Obj
  union { double num; const char *str; const Value *arr; Color col; };
  Value() : num(0) {}
  static Value of(double d) { Value v; v.type = Num; v.num = d; return v; }
  static Value of(bool b) { Value v; v.type = Bool; v.num = b; return v; }
  static Value of(const char *s, size_t n) { Value v; v.type = Str; v.n = (uint32_t)n; v.str = s; return v; }
  static Value of(Color c) { Value v; v.type = Col; v.col = c; return v; }
  static Value error() { Value v; v.type = Error; return v; }
  bool isText(const char *s) const { return type == Str && strlen(s) == n && !memcmp(str, s, n); }
  std::string text() const { return type == Str ? std::string(str, n) : std::string(); }
};
bool same(const Value &a, const Value &b);
bool asColor(const Value &v, Color *out);    // what a property of that type makes of it
std::string asText(const Value &v);
std::string changeCase(const std::string &s, bool up);      // Latin letters with and without accents, Greek, Cyrillic

// What an expression is evaluated on. `key`: a number from Keys
struct Feature {
  enum Geom { Unknown, Point, Line, Polygon };
  virtual ~Feature() {}
  virtual Value get(int key) const = 0;
  virtual Value id() const { return Value(); }
  virtual Geom geom() const { return Unknown; }
  virtual bool multi() const { return false; }
};

class Keys {                                 // the properties a style looks at
 public:
  int of(const std::string &name) { for (size_t i = 0; i < names.size(); i++) if (names[i] == name) return (int)i; names.push_back(name); return (int)names.size() - 1; }
  std::vector<std::string> names;
};

struct Env {
  double zoom = 0;
  const Feature *feature = nullptr;
  std::deque<std::string> texts;             // the arena
  std::deque<std::vector<Value>> lists;
  void reset() { if (!texts.empty()) texts.clear(); if (!lists.empty()) lists.clear(); }
  Value keep(std::string s) { texts.push_back(std::move(s)); return Value::of(texts.back().data(), texts.back().size()); }
  Value keep(std::vector<Value> v, Value::Type t = Value::Arr) { lists.push_back(std::move(v)); Value o; o.type = t; o.n = (uint32_t)lists.back().size(); o.arr = lists.back().data(); return o; }
};

enum Op {
  LIT, GET, HAS, GET_IN, HAS_IN, ID, GEOM, ZOOM, EQ, NE, LT, GT, LE, GE, ALL, ANY, NONE, NOT, CASE, MATCH, COALESCE, STEP, INTERP, CONCAT,
  TO_STR, TO_NUM, TO_BOOL, TO_COLOR, TO_RGBA, IS_NUM, IS_STR, IS_BOOL, IS_ARR, IS_OBJ, RGB, UP, DOWN, ADD, SUB, MUL, DIV, MOD, POW, MIN, MAX, ABS, CEIL, FLOOR,
  ROUND, SQRT, LN, LOG2, LOG10, SIN, COS, TAN, ASIN, ACOS, ATAN, LENGTH, AT, INDEX_OF, SLICE, IN, TYPEOF, NUM_FORMAT, FORMAT, IMAGE, LIST, SPLIT, JOIN,
  OLD_EQ, OLD_LT, OLD_GT, OLD_LE, OLD_GE, OLD_TYPE
};

class Expr {
 public:
  enum Want { Any, WantColor, WantText };    // WantText: "{name}" in a plain text is a property
  // Throw std::runtime_error for what is wrong or not supported
  static Expr compile(const Json &j, Keys &keys, Want want = Any);   // a constant, an expression or a function
  static Expr filter(const Json &j, Keys &keys);                     // both kinds of filter
  Value eval(Env &env) const;                // Error: the property's default applies
  bool usesFeature() const { return feature_; }
  bool usesZoom() const { return zoom_; }
  bool usesGeom() const { return geom_; }
  bool mentions(int key) const;              // get or has of that property

  static Value mix(Env &env, const Value &a, const Value &b, double t);      // Error: they cannot be mixed

 private:
  friend struct Compiler;
  friend class Planner;                      // the style compiler of the Cardputer map walks the tree itself
  static double ease(double base, double x, double lo, double hi);
  double between(size_t i, double x) const;  // how far x is from stop i - 1 to stop i of an INTERP
  int op_ = 0, key_ = -1;
  bool feature_ = false, zoom_ = false, geom_ = false;
  double base_ = 1;                          // of an interpolation
  std::vector<std::shared_ptr<const Expr>> a_;
  std::vector<Value> lit_;                   // constant, stops, labels
  std::vector<Value> curve_;                 // x1, y1, x2, y2 of a cubic-bezier
  std::vector<int> jump_;                    // match: which output a label leads to
  std::shared_ptr<Env> own_;                 // holds the texts of lit_
};
