#include "json.h"

#include <stdlib.h>
#include <string.h>

const Json *Json::find(const char *key) const {
  for (const auto &m : obj) if (m.first == key) return &m.second;
  return nullptr;
}

namespace {
struct Parser {
  const char *begin, *p, *end;
  const char *why = nullptr;

  bool fail(const char *w) { if (!why) why = w; return false; }
  void space() { while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; }
  bool word(const char *w) { const size_t n = strlen(w); if ((size_t)(end - p) < n || memcmp(p, w, n)) return fail("unknown word"); p += n; return true; }

  bool hex(unsigned *out) {
    if (end - p < 4) return fail("short \\u");
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
      const char c = *p++;
      const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
      if (d < 0) return fail("bad \\u");
      v = v * 16 + (unsigned)d;
    }
    *out = v;
    return true;
  }
  static void utf8(std::string *o, unsigned c) {
    if (c < 0x80) { *o += (char)c; return; }
    if (c < 0x800) { *o += (char)(0xC0 | c >> 6); }
    else {
      if (c < 0x10000) *o += (char)(0xE0 | c >> 12);
      else { *o += (char)(0xF0 | c >> 18); *o += (char)(0x80 | (c >> 12 & 63)); }
      *o += (char)(0x80 | (c >> 6 & 63));
    }
    *o += (char)(0x80 | (c & 63));
  }
  bool string(std::string *o) {
    p++;
    while (p < end && *p != '"') {
      if (*p != '\\') { *o += *p++; continue; }
      if (++p >= end) break;
      const char c = *p++;
      const char *at = strchr("\"\"\\\\//b\bf\fn\nr\rt\t", c);
      if (c == 'u') {
        unsigned v, w;
        if (!hex(&v)) return false;
        if (v >= 0xD800 && v < 0xDC00) {
          if (end - p < 2 || p[0] != '\\' || p[1] != 'u') return fail("half a surrogate pair");
          p += 2;
          if (!hex(&w)) return false;
          if (w < 0xDC00 || w > 0xDFFF) return fail("half a surrogate pair");
          v = 0x10000 + ((v - 0xD800) << 10) + (w - 0xDC00);
        }
        utf8(o, v);
      } else if (c && at) *o += at[1];
      else return fail("bad escape");
    }
    if (p >= end) return fail("unfinished string");
    p++;
    return true;
  }
  bool value(Json *o, int depth) {
    if (depth > 200) return fail("nested too deeply");
    space();
    if (p >= end) return fail("unfinished");
    switch (*p) {
      case '"': o->type = Json::Str; return string(&o->str);
      case 't': o->type = Json::Bool; o->num = 1; return word("true");
      case 'f': o->type = Json::Bool; return word("false");
      case 'n': return word("null");
      case '[': case '{': {
        const bool isObj = *p++ == '{';
        const char close = isObj ? '}' : ']';
        o->type = isObj ? Json::Obj : Json::Arr;
        space();
        if (p < end && *p == close) { p++; return true; }
        for (;;) {
          Json *into;
          if (isObj) {
            space();
            if (p >= end || *p != '"') return fail("a name was expected");
            o->obj.emplace_back();
            if (!string(&o->obj.back().first)) return false;
            space();
            if (p >= end || *p++ != ':') return fail("':' was expected");
            into = &o->obj.back().second;
          } else { o->arr.emplace_back(); into = &o->arr.back(); }
          if (!value(into, depth + 1)) return false;
          space();
          if (p < end && *p == ',') { p++; continue; }
          if (p < end && *p == close) { p++; return true; }
          return fail("',' was expected");
        }
      }
    }
    if (*p != '-' && (*p < '0' || *p > '9')) return fail("unexpected character");
    char *e;
    o->type = Json::Num;
    o->num = strtod(p, &e);                  // the text ends with a NUL, as std::string does
    p = e;
    return true;
  }
};
}  // namespace

bool Json::parse(const std::string &t, Json *out, std::string *error) {
  Parser s{t.data(), t.data(), t.data() + t.size()};
  *out = Json();
  bool ok = s.value(out, 0);
  if (ok) { s.space(); if (s.p != s.end) ok = s.fail("something follows the end"); }
  if (!ok && error) {
    int line = 1;
    for (const char *c = s.begin; c < s.p && c < s.end; c++) line += *c == '\n';
    *error = "line " + std::to_string(line) + ": " + (s.why ? s.why : "not JSON");
  }
  return ok;
}
