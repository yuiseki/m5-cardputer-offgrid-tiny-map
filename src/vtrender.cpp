#if defined(ESP_PLATFORM)
#pragma GCC optimize("O3")
#endif

#include "vtrender.h"

#include <string.h>

#include "style_table.h"
#include "vtile.h"

VtRender::VtRender(uint16_t *fb, int w, int h, int extent)
    : fb_(fb), w_(w), h_(h) {
  const int fit = (w < h) ? w : h;
  scale_ = (float)fit / (float)extent;
  offx_ = (w - fit) / 2;
  offy_ = (h - fit) / 2;
}

void VtRender::setView(int ox, int oy, int pxPerTile, int extent) {
  scale_ = (float)pxPerTile / (float)extent;
  offx_ = ox;
  offy_ = oy;
}

void VtRender::clear(uint16_t color) {
  if (!fb_) return;                                // plane-only rendering
  const int total = w_ * h_;
  int i = 0;
  if (((uintptr_t)fb_ & 3u) == 2u && total > 0) {
    fb_[0] = color;
    i = 1;
  }
  const uint32_t c32 = ((uint32_t)color << 16) | (uint32_t)color;
  uint32_t *p32 = (uint32_t *)(fb_ + i);
  const int pairs = (total - i) >> 1;
  for (int k = 0; k < pairs; ++k) p32[k] = c32;
  i += pairs << 1;
  if (i < total) fb_[i] = color;
}

// The plane is optional. With it, a pixel is only overwritten by something of equal
// or higher priority, so the order features arrive in stops mattering; without it
// the write is unconditional, which is the original behaviour.
// fb may be null when only the plane is wanted: a caller that classifies pixels by
// layer rather than by colour saves two bytes per pixel, which on this device is
// the difference between two strips and four.
static inline void putpx(uint16_t *fb, int w, int h, int x, int y, uint16_t c,
                         uint8_t *prio, uint8_t p) {
  if ((unsigned)x >= (unsigned)w || (unsigned)y >= (unsigned)h) return;
  const int i = y * w + x;
  if (prio) {
    if (p < prio[i]) return;
    prio[i] = p;
  }
  if (fb) fb[i] = c;
}

static inline void putpxInside(uint16_t *fb, int w, int x, int y, uint16_t c,
                               uint8_t *prio, uint8_t p) {
  const int i = y * w + x;
  if (prio) {
    if (p < prio[i]) return;
    prio[i] = p;
  }
  if (fb) fb[i] = c;
}

// Fast horizontal span writer for pre-clamped 0 <= y < h and 0 <= x0 <= x1 < w.
static inline void fillSpan(uint16_t *fb, int w, int y, int x0, int x1, uint16_t c,
                            uint8_t *prio, uint8_t pr) {
  if (x0 > x1) return;
  const int base = y * w;
  if (!prio) {
    if (!fb) return;
    uint16_t *fp = fb + base;
    for (int x = x0; x <= x1; ++x) fp[x] = c;
  } else if (fb) {
    uint16_t *fp = fb + base;
    uint8_t *pp = prio + base;
    for (int x = x0; x <= x1; ++x) {
      if (pr >= pp[x]) {
        pp[x] = pr;
        fp[x] = c;
      }
    }
  } else {
    uint8_t *pp = prio + base;
    for (int x = x0; x <= x1; ++x) {
      if (pr >= pp[x]) pp[x] = pr;
    }
  }
}

static void drawLine(uint16_t *fb, int w, int h, uint8_t *prio, uint8_t pr, int x0, int y0, int x1, int y1,
                     uint16_t c, int r) {
  // Trivial 2D bounding-box reject: completely outside the current strip / viewport.
  if ((x0 < -r && x1 < -r) || (x0 >= w + r && x1 >= w + r) ||
      (y0 < -r && y1 < -r) || (y0 >= h + r && y1 >= h + r)) {
    return;
  }
  int dx = x1 - x0, dy = y1 - y0;
  dx = dx < 0 ? -dx : dx;
  dy = dy < 0 ? -dy : dy;
  const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
  int err = dx - dy;

  // Fast interior path when both endpoints (plus radius r) lie strictly inside the buffer.
  const bool inside = (x0 >= r && x0 < w - r && x1 >= r && x1 < w - r &&
                       y0 >= r && y0 < h - r && y1 >= r && y1 < h - r);
  if (inside) {
    if (r == 0) {
      for (;;) {
        putpxInside(fb, w, x0, y0, c, prio, pr);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx)  { err += dx; y0 += sy; }
      }
    } else {
      for (;;) {
        for (int yy = -r; yy <= r; yy++)
          fillSpan(fb, w, y0 + yy, x0 - r, x0 + r, c, prio, pr);
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx)  { err += dx; y0 += sy; }
      }
    }
    return;
  }

  for (;;) {
    for (int yy = -r; yy <= r; yy++)
      for (int xx = -r; xx <= r; xx++) putpx(fb, w, h, x0 + xx, y0 + yy, c, prio, pr);
    if (x0 == x1 && y0 == y1) break;
    const int e2 = 2 * err;
    if (e2 > -dy) { err -= dy; x0 += sx; }
    if (e2 < dx)  { err += dx; y0 += sy; }
  }
}

static void fillRing(uint16_t *fb, int w, int h, uint8_t *prio, uint8_t pr, const int16_t *sx, const int16_t *sy, int n,
                     uint16_t c) {
  if (n < 3) return;
  int ymin = sy[0], ymax = sy[0], xmin = sx[0], xmax = sx[0];
  for (int i = 1; i < n; i++) {
    if (sy[i] < ymin) ymin = sy[i]; else if (sy[i] > ymax) ymax = sy[i];
    if (sx[i] < xmin) xmin = sx[i]; else if (sx[i] > xmax) xmax = sx[i];
  }
  if (ymax < 0 || ymin >= h || xmax < 0 || xmin >= w) return;
  if (ymin < 0) ymin = 0;
  if (ymax >= h) ymax = h - 1;
  // **At most 256 intersections per scanline.** z0's ocean (a 1422-point ring) has a lot of
  // intersections worth of the world's coastline. 64 wasn't enough and broke the ocean rendering
  int xs[256];
  for (int y = ymin; y <= ymax; y++) {
    int m = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
      const int yi = sy[i], yj = sy[j];
      if ((yi <= y && yj > y) || (yj <= y && yi > y)) {
        const int x = sx[i] + (int)((long)(y - yi) * (sx[j] - sx[i]) / (yj - yi));
        if (m < 256) xs[m++] = x;
      }
    }
    for (int a = 1; a < m; a++) { int v = xs[a], b = a - 1; while (b >= 0 && xs[b] > v) { xs[b+1] = xs[b]; b--; } xs[b+1] = v; }
    for (int a = 0; a + 1 < m; a += 2) {
      int x0 = xs[a], x1 = xs[a + 1];
      if (x1 < 0 || x0 >= w) continue;
      if (x0 < 0) x0 = 0;
      if (x1 >= w) x1 = w - 1;
      fillSpan(fb, w, y, x0, x1, c, prio, pr);
    }
  }
}

static const int POLY_MAXPTS = 6144;             // observed: at z2, ocean features top out at 4202 points
static const int POLY_MAXRINGS = 128;            // observed: z0's ocean has 86 rings

// **Fills all of a feature's rings together with even-odd (so holes come out correctly).**
// Filling rings individually makes "a continent (a hole) inside the ocean" get swallowed by the ocean color (z0's Americas disappeared).
// Even-odd fills only the odd-count interior regardless of winding direction, so it naturally handles holes/nesting.
static void fillRings(uint16_t *fb, int w, int h, uint8_t *prio, uint8_t pr, const int16_t *xs, const int16_t *ys,
                      const int *ringStart, int nRings, uint16_t c) {
  if (nRings < 1) return;
  const int total = ringStart[nRings];
  if (total < 3) return;

  int16_t rYmin[POLY_MAXRINGS], rYmax[POLY_MAXRINGS];
  int ymin = ys[0], ymax = ys[0], xmin = xs[0], xmax = xs[0];
  for (int rg = 0; rg < nRings; rg++) {
    const int s = ringStart[rg], n = ringStart[rg + 1] - s;
    if (n <= 0) { rYmin[rg] = 1; rYmax[rg] = 0; continue; }
    int16_t rmin = ys[s], rmax = ys[s];
    for (int i = 0; i < n; i++) {
      const int16_t px = xs[s + i], py = ys[s + i];
      if (py < rmin) rmin = py; else if (py > rmax) rmax = py;
      if (px < xmin) xmin = px; else if (px > xmax) xmax = px;
    }
    rYmin[rg] = rmin;
    rYmax[rg] = rmax;
    if (rmin < ymin) ymin = rmin;
    if (rmax > ymax) ymax = rmax;
  }
  if (ymax < 0 || ymin >= h || xmax < 0 || xmin >= w) return;
  if (ymin < 0) ymin = 0;
  if (ymax >= h) ymax = h - 1;

  int cross[512];
  for (int y = ymin; y <= ymax; y++) {
    int m = 0;
    for (int rg = 0; rg < nRings; rg++) {
      // Half-open edge rule (yi <= y < yj or yj <= y < yi) can only hit when rYmin <= y < rYmax.
      if (y < rYmin[rg] || y >= rYmax[rg]) continue;
      const int s = ringStart[rg], n = ringStart[rg + 1] - s;
      for (int i = 0, j = n - 1; i < n; j = i++) {
        const int yi = ys[s + i], yj = ys[s + j];
        if ((yi <= y && yj > y) || (yj <= y && yi > y)) {
          const int x = xs[s + i] + (int)((long)(y - yi) * (xs[s + j] - xs[s + i]) / (yj - yi));
          if (m < 512) cross[m++] = x;
        }
      }
    }
    for (int a = 1; a < m; a++) { int v = cross[a], b = a - 1; while (b >= 0 && cross[b] > v) { cross[b+1] = cross[b]; b--; } cross[b+1] = v; }
    for (int a = 0; a + 1 < m; a += 2) {
      int x0 = cross[a], x1 = cross[a + 1];
      if (x1 < 0 || x0 >= w) continue;
      if (x0 < 0) x0 = 0;
      if (x1 >= w) x1 = w - 1;
      fillSpan(fb, w, y, x0, x1, c, prio, pr);
    }
  }
}

// ---- Color palette (matches cj-maplibre-embedded's Style, logical RGB565) ----------------
struct FeatStyle { uint16_t color; bool line; int radius; };   // radius < 0: not drawn

static inline bool eq(const char *a, const char *b) { return a && a[0] == b[0] && !strcmp(a, b); }

static FeatStyle styleFor(const char *layer, const char *cls, int over, int zoom) {
  const int roadW = over > 0 ? 1 : 0;
  if (eq(layer, "water"))    return {vtRgb(0x9C, 0xC2, 0xE5), false, 0};
  if (eq(layer, "waterway")) return {vtRgb(0x9C, 0xC2, 0xE5), true, 0};
  if (eq(layer, "building")) return {vtRgb(0xC8, 0xC0, 0xB8), false, 0};
  if (eq(layer, "landcover")) {
    if (eq(cls, "wood") || eq(cls, "tree") || eq(cls, "forest")) return {vtRgb(0xA8, 0xCB, 0x9A), false, 0};
    if (eq(cls, "ice"))     return {vtRgb(0xFF, 0xFF, 0xFF), false, 0};
    if (eq(cls, "sand"))    return {vtRgb(0xF2, 0xE5, 0xC4), false, 0};
    if (eq(cls, "rock"))    return {vtRgb(0xDC, 0xD8, 0xD2), false, 0};
    if (eq(cls, "wetland")) return {vtRgb(0xD1, 0xE5, 0xD0), false, 0};
    return {vtRgb(0xCB, 0xE5, 0xAE), false, 0};                    // grass-ish
  }
  if (eq(layer, "landuse")) {
    if (eq(cls, "industrial")) return {vtRgb(0xE4, 0xDC, 0xE0), false, 0};
    if (eq(cls, "commercial")) return {vtRgb(0xF0, 0xE4, 0xDC), false, 0};
    if (eq(cls, "cemetery") || eq(cls, "school") || eq(cls, "hospital") ||
        eq(cls, "university")) return {vtRgb(0xEC, 0xE6, 0xD8), false, 0};
    if (eq(cls, "pitch") || eq(cls, "playground")) return {vtRgb(0xB8, 0xDC, 0xA8), false, 0};
    return {vtRgb(0xE8, 0xE4, 0xDE), false, 0};                    // residential-ish
  }
  if (eq(layer, "park"))     return {vtRgb(0xC8, 0xE0, 0xB2), false, 0};
  if (eq(layer, "transportation") && eq(cls, "ferry"))
    return {vtRgb(0xC4, 0xDC, 0xF0), true, zoom < 10 ? -1 : 0};
  if (eq(layer, "transportation") && zoom < 12) {
    if (eq(cls, "motorway")) return {vtRgb(0xF5, 0xC8, 0x6B), true, zoom < 5 ? -1 : zoom < 10 ? 0 : 1};
    if (eq(cls, "trunk"))   return {vtRgb(0xF8, 0xD8, 0x8A), true, zoom < 8 ? -1 : 0};
    if (eq(cls, "primary")) return {vtRgb(0xF8, 0xD8, 0x8A), true, zoom < 9 ? -1 : 0};
    if (eq(cls, "rail") || eq(cls, "transit")) return {vtRgb(0xB0, 0xB0, 0xB8), true, zoom < 10 ? -1 : 0};
    return {vtRgb(0xFF, 0xFF, 0xFF), true, zoom < 10 ? -1 : 0};
  }
  if (eq(layer, "transportation")) {
    if (eq(cls, "motorway") || eq(cls, "trunk") || eq(cls, "primary"))
      return {vtRgb(0xF5, 0xC8, 0x6B), true, roadW + 1};          // major roads = yellow, thicker
    if (eq(cls, "secondary") || eq(cls, "tertiary"))
      return {vtRgb(0xF8, 0xD8, 0x8A), true, roadW};
    if (eq(cls, "rail") || eq(cls, "transit")) return {vtRgb(0xB0, 0xB0, 0xB8), true, 0};
    if (eq(cls, "path") || eq(cls, "track") || eq(cls, "footway"))
      return {vtRgb(0xD6, 0xB8, 0x9A), true, 0};
    return {vtRgb(0xFF, 0xFF, 0xFF), true, roadW};                // minor = white
  }
  if (eq(layer, "boundary")) return {vtRgb(0x9E, 0x9C, 0xAB), true, 0};
  return {vtRgb(0xCC, 0xCC, 0xCC), false, 0};                     // unknown
}

// Polygon fill **accumulates all of a feature's rings** and then fills with even-odd (to handle holes).
// The buffer is static (would overflow ESP32's stack). If it overflows, falls back to filling standalone (never crashes).
static int16_t gPx[POLY_MAXPTS], gPy[POLY_MAXPTS];
static int gRingStart[POLY_MAXRINGS + 1];
static int gPolyN = 0, gPolyR = 0;
static int16_t gTmpX[vtile::VTILE_MAX_RING], gTmpY[vtile::VTILE_MAX_RING];

// Tile coordinate -> buffer pixel. **Bounded**, because a corrupt tile can hold any
// 32-bit coordinate: unbounded, the conversion overflows and a line that long is
// walked pixel by pixel for minutes. Real tiles stay within a few thousand px, and
// at this bound the edge arithmetic in fillRings still fits a 32-bit long.
static inline int toPx(int32_t v, float scale, int off) {
  const float LIM = 16000.0f;
  float f = v * scale + 0.5f;
  if (f > LIM) f = LIM; else if (f < -LIM) f = -LIM;
  const int p = off + (int)f;
  return p > 16383 ? 16383 : p < -16383 ? -16383 : p;
}

// A line `w` px wide, drawn with a round pen. on, off: dashes; `phase` runs on from segment to segment
static void drawPen(uint16_t *fb, int w, int h, uint8_t *prio, uint8_t pr, int x0, int y0, int x1, int y1,
                    uint16_t c, int width, int on, int off, int *phase) {
  const int lo = (width - 1) / 2, hi = width / 2;
  if ((x0 < -hi && x1 < -hi) || (x0 >= w + lo && x1 >= w + lo) || (y0 < -hi && y1 < -hi) || (y0 >= h + lo && y1 >= h + lo)) return;
  int8_t cut[32];                            // how much shorter the pen is at each of its rows
  for (int i = 0; i < width; i++) {
    const int d = 2 * i + 1 - width;         // twice the distance of the row from the middle
    int k = 0;
    while (k < width / 2 && (width - 1 - 2 * k) * (width - 1 - 2 * k) + d * d > width * width) k++;
    cut[i] = (int8_t)k;
  }
  int dx = x1 - x0, dy = y1 - y0;
  dx = dx < 0 ? -dx : dx; dy = dy < 0 ? -dy : dy;
  const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
  int err = dx - dy;
  for (;;) {
    bool ink = true;
    if (off) { ink = *phase < on; if (++*phase >= on + off) *phase = 0; }
    if (ink && x0 >= -hi && x0 < w + lo) for (int i = 0; i < width; i++) {
      const int y = y0 - lo + i;
      if (y < 0 || y >= h) continue;
      int a = x0 - lo + cut[i], b = x0 + hi - cut[i];
      if (a < 0) a = 0;
      if (b >= w) b = w - 1;
      fillSpan(fb, w, y, a, b, c, prio, pr);
    }
    if (x0 == x1 && y0 == y1) break;
    const int e2 = 2 * err;
    if (e2 > -dy) { err -= dy; x0 += sx; }
    if (e2 < dx)  { err += dx; y0 += sy; }
  }
}

struct VtSink : vtile::Sink {
  VtRender *r;
  const char *layer;               // the layer currently being drawn
  FeatStyle cur;
  bool isBoundaryLowZ = false;

  const char *const *names = nullptr;
  int nNames = 0;

  const StyleTable *style = nullptr;         // instead of names and styleFor()
  int source = -1, hits = 0;
  StylePaint hit[StyleTable::MAX_HITS];
  uint16_t ink(uint16_t c) const { return r->swap_ ? (uint16_t)((c << 8) | (c >> 8)) : c; }

  int indexOf(const char *name) const {
    const char c0 = name[0];
    for (int i = 0; i < nNames; i++)
      if (names[i][0] == c0 && !strcmp(name, names[i])) return i;
    return -1;
  }

  bool wantLayer(const char *name) override {
    if (style) { for (source = style->sources() - 1; source >= 0 && strcmp(name, style->source(source)); ) source--; return source >= 0; }
    if (!names) return !strcmp(name, layer);
    return indexOf(name) >= 0;
  }

  void beginLayer(const char *name, int) override {
    if (style) { wantLayer(name); hits = 0; return; }
    if (names) {
      layer = name;
      const int i = indexOf(name);
      r->curPrio_ = (uint8_t)(i + 1);
    }
    isBoundaryLowZ = (r->zoom_ < 10 && eq(layer, "boundary"));
  }
  bool wantTags() override {
    if (style) return source >= 0 && style->needsTags(source);
    // Layers whose style does not depend on any tag need zero tag parsing!
    if (eq(layer, "water") || eq(layer, "waterway") || eq(layer, "building") || eq(layer, "park"))
      return false;
    if (!isBoundaryLowZ && eq(layer, "boundary"))
      return false;
    return true;
  }

  void flushFill() {
    if (gPolyR > 0) {
      gRingStart[gPolyR] = gPolyN;
      if (style) { for (int i = 0; i < hits; i++) if (hit[i].kind == StyleTable::Fill) fillRings(r->fb_, r->w_, r->h_, r->prio_, hit[i].prio, gPx, gPy, gRingStart, gPolyR, ink(hit[i].color)); }
      else fillRings(r->fb_, r->w_, r->h_, r->prio_, r->curPrio_, gPx, gPy, gRingStart, gPolyR, cur.color);
    }
    gPolyN = 0; gPolyR = 0;
  }

  void feature(vtile::GeomType type, const vtile::Tags &tags) override {
    flushFill();
    if (style) { hits = source < 0 ? 0 : style->match(source, tags, type, hit); return; }
    char cls[24];
    const char *clsPtr = (tags.nPairs > 0 && tags.str("class", cls, sizeof(cls))) ? cls : nullptr;
    cur = styleFor(layer, clsPtr, r->over_, r->zoom_);
    if (isBoundaryLowZ && tags.nPairs > 0 && tags.num("maritime", 0)) cur.radius = -1;
    if (r->swap_) cur.color = (uint16_t)((cur.color << 8) | (cur.color >> 8));
  }
  void endLayer() override { flushFill(); }
  int resolution() override { return (int)(0.5f / r->scale_); }   // half a pixel

  // The lines of a style, and whether the ring has to be kept for its fills
  bool strokes(const vtile::Pt *pts, int n, bool closed) {
    bool fills = false;
    for (int i = 0; i < hits; i++) {
      const StylePaint &p = hit[i];
      const bool fill = p.kind == StyleTable::Fill;
      fills |= fill;
      if (fill && !p.hasEdge) continue;
      const int width = fill ? 1 : p.width < 1 ? 1 : p.width > 32 ? 32 : p.width;
      const uint16_t c = ink(fill ? p.edge : p.color);
      int phase = 0, ax = toPx(pts[0].x, r->scale_, r->offx_), ay = toPx(pts[0].y, r->scale_, r->offy_);
      for (int k = 1; k < n + (closed ? 1 : 0); k++) {
        const vtile::Pt &q = pts[k % n];
        const int bx = toPx(q.x, r->scale_, r->offx_), by = toPx(q.y, r->scale_, r->offy_);
        if (bx == ax && by == ay && k > 1) continue;
        drawPen(r->fb_, r->w_, r->h_, r->prio_, p.prio, ax, ay, bx, by, c, width, fill ? 0 : p.on, fill ? 0 : p.off, &phase);
        ax = bx; ay = by;
      }
    }
    return fills;
  }

  void part(const vtile::Pt *pts, int n, vtile::GeomType type, bool closed) override {
    if (style) { if (n < 2 || !hits || !strokes(pts, n, closed) || type != vtile::GeomType::Polygon) return; cur.line = false; cur.radius = 0; }
    if (n < 2 || cur.radius < 0) return;
    if (cur.line) {
      const int m = (n < vtile::VTILE_MAX_RING) ? n : vtile::VTILE_MAX_RING;
      for (int i = 0; i < m; i++) {
        gTmpX[i] = (int16_t)toPx(pts[i].x, r->scale_, r->offx_);
        gTmpY[i] = (int16_t)toPx(pts[i].y, r->scale_, r->offy_);
      }
      for (int i = 0; i + 1 < m; i++)
        drawLine(r->fb_, r->w_, r->h_, r->prio_, r->curPrio_, gTmpX[i], gTmpY[i], gTmpX[i + 1], gTmpY[i + 1], cur.color, cur.radius);
      return;
    }
    if (gPolyR < POLY_MAXRINGS && gPolyN + n <= POLY_MAXPTS) {
      gRingStart[gPolyR++] = gPolyN;
      for (int i = 0; i < n; i++) {
        gPx[gPolyN] = (int16_t)toPx(pts[i].x, r->scale_, r->offx_);
        gPy[gPolyN] = (int16_t)toPx(pts[i].y, r->scale_, r->offy_);
        gPolyN++;
      }
    } else {
      const int m = (n < vtile::VTILE_MAX_RING) ? n : vtile::VTILE_MAX_RING;
      for (int i = 0; i < m; i++) {
        gTmpX[i] = (int16_t)toPx(pts[i].x, r->scale_, r->offx_);
        gTmpY[i] = (int16_t)toPx(pts[i].y, r->scale_, r->offy_);
      }
      if (style) { for (int i = 0; i < hits; i++) if (hit[i].kind == StyleTable::Fill) fillRing(r->fb_, r->w_, r->h_, r->prio_, hit[i].prio, gTmpX, gTmpY, m, ink(hit[i].color)); }
      else fillRing(r->fb_, r->w_, r->h_, r->prio_, r->curPrio_, gTmpX, gTmpY, m, cur.color);
    }
  }
};

void VtRender::renderLayers(ByteSource &src, const char *const *layerNames, int n,
                            const vtile::LayerIndex *idx) {
  if (n <= 0) return;
  if (!prio_) {
    // Correct but not faster: without a plane, arrival order would decide overlap
    // and a vector tile stores its layers alphabetically. Falling back keeps the
    // call valid rather than quietly drawing the wrong thing.
    for (int i = 0; i < n; i++) renderLayer(src, layerNames[i]);
    return;
  }
  VtSink sink;
  sink.r = this;
  sink.names = layerNames;
  sink.nNames = n;
  sink.layer = layerNames[0];
  sink.cur = {vtRgb(0xCC, 0xCC, 0xCC), false, 0};
  gPolyN = 0; gPolyR = 0;
  if (idx) vtile::walkIndexed(src, *idx, sink);
  else     vtile::walk(src, sink);
  sink.flushFill();
}

void VtRender::renderLayer(ByteSource &src, const char *layerName) {
  VtSink sink;
  sink.r = this;
  sink.layer = layerName;
  sink.cur = {vtRgb(0xCC, 0xCC, 0xCC), false, 0};
  gPolyN = 0; gPolyR = 0;
  vtile::walk(src, sink);
  sink.flushFill();
}

void VtRender::renderStyle(ByteSource &src, const StyleTable &style, const vtile::LayerIndex *idx) {
  if (!prio_) return;
  VtSink sink;
  sink.r = this;
  sink.style = &style;
  sink.layer = "";
  sink.cur = {0, false, 0};
  gPolyN = 0; gPolyR = 0;
  if (idx) vtile::walkIndexed(src, *idx, sink);
  else     vtile::walk(src, sink);
  sink.flushFill();
}
