#include "place_index.h"

#include <math.h>
#include <string.h>

#include "utf8.h"

static uint32_t u32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static double deg(const uint8_t *p, double range) { const int32_t v = (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) >> 8; return v * range / 8388607.0; }

size_t PlaceIndex::normalise(const char *s, char *key) {
  size_t n = 0;
  for (; *s && n < (size_t)KEY; s++) {
    const char c = *s >= 'A' && *s <= 'Z' ? (char)(*s + 32) : *s;
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) key[n++] = c;
  }
  key[n] = 0;
  return n;
}

const char *PlaceIndex::kindName(uint8_t k, bool ja) {
  static const char *const NAMES[KINDS] = {"country", "state", "city", "town", "village", "suburb", "quarter", "hamlet", "island", "station", "peak", "airport", ""};
  static const char *const JA[KINDS] = {"国", "州・県", "都市", "町", "村", "地区", "町名", "集落", "島", "駅", "山", "空港", ""};
  return k < KINDS ? (ja ? JA : NAMES)[k] : "";
}
int PlaceIndex::zoomFor(uint8_t k) {
  static const uint8_t ZOOMS[KINDS] = {5, 7, 11, 12, 13, 14, 15, 15, 10, 15, 13, 13, 14};
  return k < KINDS ? ZOOMS[k] : 14;
}

bool PlaceIndex::open(ByteSource &src) {
  src_ = nullptr;
  uint8_t h[32];
  if (src.read(0, h, sizeof(h)) != sizeof(h) || memcmp(h, "TPI1", 4)) return false;
  blocks_ = u32(h + 4); root_ = u32(h + 8); names_ = u32(h + 12); regionsAt_ = u32(h + 16); regions_ = u16(h + 20);
  if (!blocks_ || root_ >= blocks_ || 32 + (uint64_t)blocks_ * BLOCK > src.size()) return false;
  src_ = &src;
  return true;
}

// One length-prefixed text inside the block
struct Text { const uint8_t *p; size_t n; };
static bool text(const uint8_t *b, size_t *at, Text *t) {
  if (*at >= (size_t)PlaceIndex::BLOCK || *at + 1 + b[*at] > (size_t)PlaceIndex::BLOCK) return false;
  t->n = b[*at]; t->p = b + *at + 1; *at += 1 + t->n;
  return true;
}
// Where a key is in relation to what is looked for: before (-1), in (0) or behind (1)
static int place(const Text &k, const char *key, size_t n, bool exact) {
  const int c = memcmp(k.p, key, k.n < n ? k.n : n);
  if (c) return c < 0 ? -1 : 1;
  if (k.n < n) return -1;
  return exact && k.n > n ? 1 : 0;
}
static void copy(char *out, size_t cap, const Text &t) {
  const size_t n = t.n < cap - 1 ? t.n : cap - 1;
  memcpy(out, t.p, n); out[n] = 0;
  if (n < t.n) utf8TrimTail(out);
}
// One place has several names, and a station one point for each company
static bool samePlace(const Place &a, const Place &b) {
  const double y = fabs(a.lat - b.lat), x = fabs(a.lon - b.lon);
  return (y < 1e-4 && x < 1e-4) || (y < 0.02 && x < 0.02 && a.kind == b.kind && !strcmp(a.latin, b.latin));
}

int PlaceIndex::collect(const char *key, size_t n, bool exact, Place *out, int have, int cap, uint8_t *b) {
  const int first = have;
  Branch open[FRONTIER];
  int nOpen = 1;
  open[0] = {root_, 255};
  // A tree this size has few levels. A damaged one may lead in circles
  for (int steps = 0; nOpen > 0 && steps < 400; steps++) {
    int best = 0;
    for (int i = 1; i < nOpen; i++) if (open[i].score > open[best].score) best = i;
    const Branch at = open[best];
    open[best] = open[--nOpen];
    if (have == cap && at.score <= out[cap - 1].score) break;      // nothing better is left
    if (at.block >= blocks_ || src_->read(32 + (uint64_t)at.block * BLOCK, b, BLOCK) != (size_t)BLOCK) continue;
    reads_++;
    const int count = b[1];
    size_t p = 2;
    if (b[0]) {
      // Names from the first key of a branch up to that of the next. So a branch counts if it
      // does not start behind what is looked for, and the next one does not start before it
      Branch last = {0, 0}; bool held = false;
      const auto keep = [&](const Branch &x) {
        if (have == cap && x.score <= out[cap - 1].score) return;
        if (nOpen < FRONTIER) { open[nOpen++] = x; return; }
        int low = 0;
        for (int i = 1; i < nOpen; i++) if (open[i].score < open[low].score) low = i;
        if (open[low].score < x.score) open[low] = x;
      };
      for (int i = 0; i < count; i++) {
        if (p + 5 > (size_t)BLOCK) break;
        const Branch c = {u32(b + p + 1), b[p]};
        Text k; p += 5;
        if (!text(b, &p, &k)) break;
        const int w = place(k, key, n, exact);
        if (held && w >= 0) keep(last);      // the one before reaches into the range, or may
        held = w <= 0; last = c;
        if (w > 0) break;
      }
      if (held) keep(last);
      continue;
    }
    for (int i = 0; i < count; i++) {
      if (p + 10 > (size_t)BLOCK) break;
      const uint8_t *e = b + p;
      Text k, latin, local; p += 10;
      if (!text(b, &p, &k) || !text(b, &p, &latin) || !text(b, &p, &local)) break;
      const int w = place(k, key, n, exact);
      if (w < 0) continue;
      if (w > 0) break;
      if (have == cap && e[0] <= out[cap - 1].score) continue;
      Place x;
      x.score = e[0]; x.kind = e[1]; x.region = u16(e + 2); x.lat = deg(e + 4, 90); x.lon = deg(e + 7, 180); x.exact = exact;
      copy(x.latin, sizeof(x.latin), latin); copy(x.local, sizeof(x.local), local);
      int same = 0;
      while (same < have && !samePlace(out[same], x)) same++;
      if (same < have) {
        if (same < first || out[same].score >= x.score) continue;
        for (int j = same; j + 1 < have; j++) out[j] = out[j + 1];
        have--;
      }
      int to = have < cap ? have++ : cap - 1;
      for (; to > first && out[to - 1].score < x.score; to--) out[to] = out[to - 1];
      out[to] = x;
    }
  }
  return have;
}

int PlaceIndex::find(const char *typed, Place *out, int cap, uint8_t *buf) {
  char key[KEY + 1];
  reads_ = 0;
  const size_t n = normalise(typed, key);
  if (!src_ || !n || cap < 1) return 0;
  const int whole = collect(key, n, true, out, 0, cap > 2 ? cap / 2 + 1 : cap, buf);
  return whole < cap ? collect(key, n, false, out, whole, cap, buf) : whole;
}

bool PlaceIndex::region(uint16_t i, bool local, char *out, size_t cap) {
  out[0] = 0;
  uint8_t b[130];
  if (!src_ || i >= regions_ || src_->read((uint64_t)regionsAt_ + i * 4u, b, 4) != 4) return false;
  const size_t got = src_->read((uint64_t)regionsAt_ + u32(b), b, sizeof(b));
  size_t at = 0;
  for (int k = 0; k < (local ? 2 : 1); k++) {
    if (at >= got || at + 1 + b[at] > got) return false;
    const Text t = {b + at + 1, b[at]};
    if (t.n || !k) copy(out, cap, t);        // no local name: the Latin one stays
    at += 1 + t.n;
  }
  return out[0] != 0;
}
