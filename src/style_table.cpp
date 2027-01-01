#include "style_table.h"

#include <limits.h>
#include <string.h>

#include "vtile.h"

bool styleNameOk(const char *s) {
  size_t n = 0;
  for (; s[n]; n++) {
    const char c = s[n];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
  }
  return n > 0 && n <= 23;
}

bool StyleTable::load(const uint8_t *d, size_t n) {
  n_[SRC] = n_[ROOT] = 0;
  if (!d || n < 16 || ((uintptr_t)d & 1)) return false;
  uint16_t c[COUNTS];
  memcpy(c, d, sizeof(c));
  const size_t names = (size_t)c[SRC] + c[PROP] + c[STR];
  const size_t need = 16 + names * 2 + (size_t)c[ROOT] * sizeof(Root) + (size_t)c[NODE] * sizeof(Node) + (size_t)c[PAINT] * sizeof(StylePaint) + (size_t)c[LIST] * 2 + c[TEXT];
  if (need != n || c[PROP] > MAX_PROPS || c[STR] >= OTHER || (names && !c[TEXT]) || (c[TEXT] && d[n - 1])) return false;
  off_ = (const uint16_t *)(d + 16);
  root_ = (const Root *)(off_ + names);
  node_ = (const Node *)(root_ + c[ROOT]);
  paint_ = (const StylePaint *)(node_ + c[NODE]);
  list_ = (const uint16_t *)(paint_ + c[PAINT]);
  text_ = (const char *)(list_ + c[LIST]);
  // Everything that leads somewhere is checked here, once, and match() need not
  for (size_t i = 0; i < names; i++) if (off_[i] >= c[TEXT]) return false;
  const auto leads = [&](uint16_t to, int from) { return to == NOTHING || ((to & LEAF) ? (to & ~LEAF) < c[PAINT] : to > from && to < c[NODE]); };
  for (int i = 0; i < c[ROOT]; i++) if (root_[i].source >= c[SRC] || !leads(root_[i].at, -1)) return false;
  for (int i = 0; i < c[NODE]; i++) {
    const Node &k = node_[i];
    if (k.prop >= c[PROP] || k.op < Has || k.op > LessEq || !leads(k.yes, i) || !leads(k.no, i)) return false;
    if (k.op == In && (k.val >= c[LIST] || (size_t)k.val + list_[k.val] >= c[LIST])) return false;
  }
  memcpy(n_, c, sizeof(c));
  return true;
}

bool StyleTable::needsTags(int source) const {
  for (int i = 0; i < n_[ROOT]; i++) if (root_[i].source == source && !(root_[i].at & LEAF)) return true;
  return false;
}

uint16_t StyleTable::stringCode(const char *s) const {
  const uint16_t *o = off_ + n_[SRC] + n_[PROP];
  for (int i = 0; i < n_[STR]; i++) { const char *t = text_ + o[i]; if (t[0] == s[0] && !strcmp(t, s)) return (uint16_t)i; }
  return OTHER;
}

uint16_t StyleTable::codeOf(int prop, const vtile::Tags &tags, vtile::GeomType type) const {
  const char *name = text_ + off_[n_[SRC] + prop];
  if (name[0] == '$') return stringCode(type == vtile::GeomType::Point ? "Point" : type == vtile::GeomType::Line ? "LineString" : "Polygon");
  if (tags.nPairs <= 0 || tags.valIndexOf(name) < 0) return NONE;
  char b[32];
  if (tags.str(name, b, sizeof(b))) return stringCode(b);
  const long v = tags.num(name, LONG_MIN);
  return v == LONG_MIN ? OTHER : number(v);
}

int StyleTable::match(int source, const vtile::Tags &tags, vtile::GeomType type, StylePaint *out) const {
  uint16_t code[MAX_PROPS];                  // looked up when a test first asks
  uint32_t known = 0;
  int hits = 0;
  const uint16_t kinds = type == vtile::GeomType::Polygon ? Fill | Line : type == vtile::GeomType::Line ? Line : 0;
  for (int i = 0; i < n_[ROOT] && hits < MAX_HITS; i++) {
    const Root &r = root_[i];
    if (r.source != source || !(r.kind & kinds)) continue;
    uint16_t at = r.at;
    while (!(at & LEAF)) {
      const Node &k = node_[at];
      if (!(known >> k.prop & 1)) { code[k.prop] = codeOf(k.prop, tags, type); known |= 1u << k.prop; }
      const uint16_t c = code[k.prop];
      bool yes = false;
      switch (k.op) {
        case Has: yes = c != NONE; break;
        case Is: yes = c == k.val; break;
        case In: { const uint16_t *l = list_ + k.val; for (int j = 1; j <= l[0] && !yes; j++) yes = l[j] == c; break; }
        case Less: yes = (c & NUMBER) && c < k.val; break;
        case LessEq: yes = (c & NUMBER) && c <= k.val; break;
      }
      at = yes ? k.yes : k.no;
    }
    if (at == NOTHING) continue;
    out[hits] = paint_[at & ~LEAF];
    out[hits++].prio = r.prio;
  }
  return hits;
}
