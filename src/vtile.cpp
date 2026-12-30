#if defined(ESP_PLATFORM)
#pragma GCC optimize("O3")
#endif

#include "vtile.h"

#include <string.h>

namespace vtile {

enum CacheKind : uint8_t {
  CK_FALLBACK = 0,   // not cached (too long, overflowed pool, or multi-field value) -> read via valPos
  CK_EMPTY    = 1,   // value message had neither string nor integer
  CK_STR      = 2,   // string stored in strPool: cacheMeta = (offset << 8) | len
  CK_NUM      = 3,   // integer stored in cacheNum
};

// Where a length-delimited field ends, **never past its container**. Lengths come
// from the file: a tile cut short on the card points beyond its own end, and a
// corrupt one can wrap the addition and send the reader back to where it was.
// Either way the loops below would never finish.
static inline uint64_t endOf(uint64_t beg, uint64_t len, uint64_t limit) {
  return (beg >= limit || len > limit - beg) ? limit : beg + len;
}

// Buffered small reader for the cold fallback path (when a layer has >128 values or >63B strings).
struct SmallReader {
  ByteSource &src;
  uint64_t size;
  uint64_t bufOff = 0;
  size_t bufLen = 0;
  uint8_t buf[64];

  explicit SmallReader(ByteSource &s) : src(s), size(s.size()) {}

  bool getByte(size_t off, uint8_t *out) {
    if (off >= size) return false;
    if (off < bufOff || off >= bufOff + bufLen) {
      bufOff = off;
      const size_t want = (size - off < sizeof(buf)) ? (size_t)(size - off) : sizeof(buf);
      bufLen = src.read(off, buf, want);
      if (bufLen == 0) return false;
    }
    *out = buf[off - (size_t)bufOff];
    return true;
  }

  uint64_t varintAt(size_t &off) {
    uint64_t r = 0;
    int shift = 0;
    uint8_t b = 0;
    do {
      if (!getByte(off, &b)) break;
      off++;
      if (shift < 64) r |= (uint64_t)(b & 0x7F) << shift;
      shift += 7;
    } while (b & 0x80);
    return r;
  }
};

int Tags::keyIndex(const char *key) const {
  if (!key || !keyNames) return -1;
  const char k0 = key[0];
  for (int i = 0; i < nKeys; i++) {
    const char *kn = keyNames + keyOff[i];
    if (kn[0] == k0 && !strcmp(kn, key)) return i;
  }
  return -1;
}

int Tags::valIndexOf(const char *key) const {
  const int ki = keyIndex(key);
  if (ki < 0) return -1;
  for (int i = 0; i < nPairs; i++) if (pairs[i * 2] == ki) return pairs[i * 2 + 1];
  return -1;
}

bool Tags::value(const char *key, size_t *beg, size_t *end) const {
  const int vi = valIndexOf(key);
  if (vi < 0 || vi >= nVals || !src) return false;
  SmallReader sr(*src);
  size_t p = valPos[vi >> valShift];
  int left = vi & ((1 << valShift) - 1);
  const uint64_t size = sr.size;
  while (p < size) {
    const size_t at = p;
    const uint64_t k = sr.varintAt(p);
    if (p == at) break;
    const uint32_t fn = (uint32_t)(k >> 3), fw = (uint32_t)(k & 7);
    if (fw == 2) {
      const uint64_t len = sr.varintAt(p);
      const size_t e = (size_t)endOf(p, len, size);
      if (fn == 4 && left-- == 0) { *beg = p; *end = e; return true; }
      p = e;
    } else if (fw == 0) {
      sr.varintAt(p);
    } else if (fw == 5) {
      p += 4;
    } else if (fw == 1) {
      p += 8;
    } else {
      break;
    }
  }
  return false;
}

bool Tags::str(const char *key, char *out, size_t cap) const {
  if (cap == 0) return false;
  const int vi = valIndexOf(key);
  if (vi < 0 || vi >= nVals) return false;
  if (cacheKind && vi < nCached) {
    const uint8_t ck = cacheKind[vi];
    if (ck == CK_STR) {
      const uint32_t meta = (uint32_t)cacheVal[vi];
      const size_t off = (size_t)(meta >> 8);
      const size_t slen = (size_t)(meta & 0xFFu);
      const size_t n = (slen < cap - 1) ? slen : (cap - 1);
      if (n > 0) memcpy(out, strPool + off, n);
      out[n] = 0;
      return n > 0;
    }
    if (ck == CK_NUM || ck == CK_EMPTY) return false;
  }
  if (!src) return false;
  size_t p, end;
  if (!value(key, &p, &end)) return false;
  SmallReader sr(*src);
  while (p < end) {
    const size_t at = p;
    const uint64_t k = sr.varintAt(p);
    if (p == at) break;
    const uint32_t fn = (uint32_t)(k >> 3), fw = (uint32_t)(k & 7);
    if (fn == 1 && fw == 2) {
      const uint64_t slen = sr.varintAt(p);
      const size_t n = (slen < cap - 1) ? (size_t)slen : cap - 1;
      const size_t got = src->read(p, (uint8_t *)out, n);
      out[got] = 0;
      return got > 0;
    }
    if (fw == 2) { const uint64_t l = sr.varintAt(p); p = (size_t)endOf(p, l, end); }
    else if (fw == 0) { sr.varintAt(p); }
    else if (fw == 5) p += 4; else if (fw == 1) p += 8; else break;
  }
  return false;
}

long Tags::num(const char *key, long def) const {
  const int vi = valIndexOf(key);
  if (vi < 0 || vi >= nVals) return def;
  if (cacheKind && vi < nCached) {
    const uint8_t ck = cacheKind[vi];
    if (ck == CK_NUM) return cacheVal[vi];
    if (ck == CK_STR || ck == CK_EMPTY) return def;
  }
  if (!src) return def;
  size_t p, end;
  if (!value(key, &p, &end)) return def;
  SmallReader sr(*src);
  while (p < end) {
    const size_t at = p;
    const uint64_t k = sr.varintAt(p);
    if (p == at) break;
    const uint32_t fn = (uint32_t)(k >> 3), fw = (uint32_t)(k & 7);
    if ((fn == 4 || fn == 5 || fn == 7) && fw == 0) return (long)sr.varintAt(p);
    if (fn == 6 && fw == 0) { const uint64_t z = sr.varintAt(p); return (long)((z >> 1) ^ (~(z & 1) + 1)); }
    if (fw == 2) { const uint64_t l = sr.varintAt(p); p = (size_t)endOf(p, l, end); }
    else if (fw == 0) { sr.varintAt(p); }
    else if (fw == 5) p += 4; else if (fw == 1) p += 8; else break;
  }
  return def;
}

// Extracts (field number, wire type) from a protobuf field key
static inline void field(Cursor &c, uint32_t *num, uint32_t *wire) {
  const uint64_t key = c.varint();
  *num = (uint32_t)(key >> 3);
  *wire = (uint32_t)(key & 7);
}

// Skips ahead by the wire type's size within `limit`
static inline void skipTo(Cursor &c, uint32_t wire, uint64_t limit) {
  switch (wire) {
    case 0: c.varint(); break;                       // varint
    case 1: c.seek(endOf(c.tell(), 8, limit)); break; // 64bit
    case 2: { const uint64_t n = c.varint(); c.seek(endOf(c.tell(), n, limit)); } break;
    case 5: c.seek(endOf(c.tell(), 4, limit)); break; // 32bit
    default: c.seek(limit); break;                   // invalid wire type: stop scanning this message
  }
}

// Zigzag decode
static inline int32_t zz(uint32_t v) { return (int32_t)((v >> 1) ^ (~(v & 1) + 1)); }

// Walks one feature's geometry (field 4) and hands each part to the sink.
static void geometry(Cursor &c, size_t gbeg, size_t gend, GeomType type, Sink &sink) {
  // **Don't put this on the stack.** 1024*8=8KB would eat up half of the loop task's.
  // Only one walk runs at a time, so a function-static is fine (non-reentrant)
  static Pt ring[VTILE_MAX_RING];
  int n = 0;
  uint32_t x = 0, y = 0;                             // unsigned: corrupt deltas wrap instead of overflowing
  const int64_t res = type == GeomType::Polygon ? sink.resolution() : 0;
  c.seek(gbeg);
  while (c.tell() < gend) {
    const uint32_t cmdInt = (uint32_t)c.varint();
    const uint32_t op = cmdInt & 7;
    const uint32_t count = cmdInt >> 3;
    if (op == 1) {                                   // MoveTo
      for (uint32_t k = 0; k < count && c.tell() < gend; k++) {   // count is up to 2^29 in a corrupt tile
        if (n > 0) {                                 // start of a new part. Flush the previous part
          sink.part(ring, n, type, type == GeomType::Polygon);
          n = 0;
        }
        x += (uint32_t)zz((uint32_t)c.varint());
        y += (uint32_t)zz((uint32_t)c.varint());
        if (n < VTILE_MAX_RING) ring[n++] = {(int32_t)x, (int32_t)y};
      }
    } else if (op == 2) {                            // LineTo
      if (res <= 0) {
        for (uint32_t k = 0; k < count && c.tell() < gend; k++) {
          x += (uint32_t)zz((uint32_t)c.varint());
          y += (uint32_t)zz((uint32_t)c.varint());
          if (n < VTILE_MAX_RING) ring[n++] = {(int32_t)x, (int32_t)y};
        }
      } else {
        for (uint32_t k = 0; k < count && c.tell() < gend; k++) {
          x += (uint32_t)zz((uint32_t)c.varint());
          y += (uint32_t)zz((uint32_t)c.varint());
          if (n > 0) {
            const int64_t dx = (int64_t)(int32_t)x - ring[n - 1].x;
            const int64_t dy = (int64_t)(int32_t)y - ring[n - 1].y;
            if (dx < res && dx > -res && dy < res && dy > -res) continue;
          }
          if (n < VTILE_MAX_RING) ring[n++] = {(int32_t)x, (int32_t)y};
        }
      }
    } else if (op == 7) {                            // ClosePath
      if (n > 0) {
        sink.part(ring, n, type, true);
        n = 0;
      }
    } else {
      break;                                         // unknown command
    }
  }
  if (n > 0) sink.part(ring, n, type, type == GeomType::Polygon);
}

// Walks one layer sharing the single `Cursor &c` (zero 2 KiB buffer copies!).
// Collects keys + values in a single forward pass and caches up to 128 short/numeric values
// in BSS so feature decoding performs zero backward SD seeks.
static bool scanLayerName(Cursor &c, size_t lbeg, size_t lend, char *name, size_t nameCap,
                          bool *sawBodyBeforeName) {
  name[0] = 0;
  *sawBodyBeforeName = false;
  c.seek(lbeg);
  while (c.tell() < lend) {
    uint32_t num, wire;
    field(c, &num, &wire);
    if (num == 1 && wire == 2) {
      const uint64_t nlen = c.varint();
      const uint64_t nend = endOf(c.tell(), nlen, lend);
      const size_t avail = (size_t)(nend - c.tell());
      const size_t k = (avail < nameCap - 1) ? avail : nameCap - 1;
      c.take((uint8_t *)name, k);
      name[k] = 0;
      c.seek(nend);
      return true;
    }
    if (num == 2 || num == 3 || num == 4) *sawBodyBeforeName = true;
    if (wire == 0 || wire == 1 || wire == 2 || wire == 5) skipTo(c, wire, lend);
  }
  return false;
}

static void layerBody(ByteSource &src, Cursor &c, const char *name, size_t lend,
                      size_t scanStart, Sink &sink) {
  const int extent = 4096;
  if (!sink.wantLayer(name)) return;
  sink.beginLayer(name, extent);

  const bool doTags = sink.wantTags();

  // Observed over a planet: 88 keys in 744 bytes (one per language), 83 tags on one place
  static const int MAX_KEYS = 128, MAX_PAIRS = 128, VAL_SLOTS = 768, CACHE_VALS = 128;
  static char keyNames[1280];
  static int keyOff[MAX_KEYS];
  int nKeys = 0, keyBufPos = 0;

  static uint32_t valPos[VAL_SLOTS];
  int nVals = 0, valShift = 0;

  static uint8_t cacheKind[CACHE_VALS];
  static long cacheVal[CACHE_VALS];
  static char strPool[1024];
  int nCached = 0;
  size_t poolPos = 0;

  size_t featBeg = scanStart, featEnd = lend;
  bool hasFeats = !doTags;

  if (doTags) {
    hasFeats = false;
    c.seek(scanStart);
    while (c.tell() < lend) {
      const size_t fieldAt = (size_t)c.tell();
      uint32_t num, wire;
      field(c, &num, &wire);
      if (num == 2 && wire == 2) {                   // features(field 2): note range & skip
        const uint64_t flen = c.varint();
        const size_t fend = (size_t)endOf(c.tell(), flen, lend);
        if (!hasFeats) { featBeg = fieldAt; hasFeats = true; }
        featEnd = fend;
        c.seek(fend);
      } else if (num == 3 && wire == 2) {            // keys(field 3)
        const uint64_t klen = c.varint();
        const size_t kend = (size_t)endOf(c.tell(), klen, lend);
        const size_t avail = kend - (size_t)c.tell();
        const size_t k = (avail < 40) ? avail : 40;
        if (nKeys < MAX_KEYS && keyBufPos + (int)k + 1 < (int)sizeof(keyNames)) {
          keyOff[nKeys++] = keyBufPos;
          const size_t got = c.take((uint8_t *)(keyNames + keyBufPos), k);
          keyBufPos += (int)got;
          keyNames[keyBufPos++] = 0;
        }
        c.seek(kend);
      } else if (num == 4 && wire == 2) {            // values(field 4): index + inline cache
        const uint32_t at = (uint32_t)fieldAt;
        if (!(nVals & ((1 << valShift) - 1))) {
          if ((nVals >> valShift) == VAL_SLOTS) {
            for (int i = 0; i < VAL_SLOTS / 2; i++) valPos[i] = valPos[i * 2];
            valShift++;
          }
          valPos[nVals >> valShift] = at;
        }
        const uint64_t vlen = c.varint();
        const size_t vend = (size_t)endOf(c.tell(), vlen, lend);
        if (nVals < CACHE_VALS) {
          uint8_t ck = CK_EMPTY;
          long cv = 0;
          bool multi = false;
          while (c.tell() < vend) {
            const size_t vat = (size_t)c.tell();
            uint32_t vfn, vfw;
            field(c, &vfn, &vfw);
            if (c.tell() == vat) break;
            if (vfn == 1 && vfw == 2) {
              const uint64_t slen = c.varint();
              const size_t send = (size_t)endOf(c.tell(), slen, vend);
              const size_t actual = send - (size_t)c.tell();
              if (ck != CK_EMPTY) { multi = true; c.seek(vend); break; }
              if (actual == slen && actual <= 63 && poolPos + actual <= sizeof(strPool)) {
                const size_t got = c.take((uint8_t *)(strPool + poolPos), actual);
                if (got == actual) {
                  ck = CK_STR;
                  cv = (long)((poolPos << 8) | actual);
                  poolPos += actual;
                } else {
                  multi = true;
                }
              } else {
                multi = true;
              }
              c.seek(send);
            } else if ((vfn == 4 || vfn == 5 || vfn == 7) && vfw == 0) {
              const uint64_t nv = c.varint();
              if (ck != CK_EMPTY) { multi = true; c.seek(vend); break; }
              ck = CK_NUM;
              cv = (long)nv;
            } else if (vfn == 6 && vfw == 0) {
              const uint64_t zv = c.varint();
              if (ck != CK_EMPTY) { multi = true; c.seek(vend); break; }
              ck = CK_NUM;
              cv = (long)((zv >> 1) ^ (~(zv & 1) + 1));
            } else if (vfw == 0 || vfw == 1 || vfw == 2 || vfw == 5) {
              skipTo(c, vfw, vend);
            } else {
              multi = true;
              break;
            }
          }
          cacheKind[nVals] = multi ? (uint8_t)CK_FALLBACK : ck;
          cacheVal[nVals] = cv;
          nCached = nVals + 1;
        }
        nVals++;
        c.seek(vend);
      } else if (wire == 0 || wire == 1 || wire == 2 || wire == 5) {
        skipTo(c, wire, lend);
      } else {
        // Legacy skip() ignored unknown wire types and continued reading next byte
      }
    }
  }

  if (hasFeats) {
    c.seek(featBeg);
    while (c.tell() < featEnd) {
      uint32_t num, wire;
      field(c, &num, &wire);
      if (num == 2 && wire == 2) {
        const uint64_t flen = c.varint();
        const size_t fbeg = (size_t)c.tell(), fend = (size_t)endOf(fbeg, flen, featEnd);
        GeomType gt = GeomType::Unknown;
        size_t gbeg = 0, gend = 0, tbeg = 0, tend = 0;
        while (c.tell() < fend) {
          uint32_t fn, fw;
          field(c, &fn, &fw);
          if (fn == 3 && fw == 0) {
            const uint64_t t = c.varint();
            gt = t <= 3 ? (GeomType)t : GeomType::Unknown;
          } else if (fn == 4 && fw == 2) {
            const uint64_t glen = c.varint();
            gbeg = (size_t)c.tell();
            gend = (size_t)endOf(gbeg, glen, fend);
            c.seek(gend);
          } else if (fn == 2 && fw == 2) {
            const uint64_t tlen = c.varint();
            tbeg = (size_t)c.tell();
            tend = (size_t)endOf(tbeg, tlen, fend);
            c.seek(tend);
          } else if (fw == 0 || fw == 1 || fw == 2 || fw == 5) {
            skipTo(c, fw, fend);
          }
        }
        if (gt != GeomType::Unknown) {
          Tags tags;
          static int pairs[MAX_PAIRS * 2];
          int nPairs = 0;
          if (doTags && tbeg) {
            c.seek(tbeg);
            while (c.tell() < tend && nPairs < MAX_PAIRS) {
              const int ki = (int)c.varint();
              if (c.tell() >= tend) break;
              const int vi = (int)c.varint();
              pairs[nPairs * 2] = ki;
              pairs[nPairs * 2 + 1] = vi;
              nPairs++;
            }
            tags.src = &src;
            tags.keyNames = keyNames;
            tags.keyOff = keyOff;
            tags.nKeys = nKeys;
            tags.valPos = valPos;
            tags.valShift = valShift;
            tags.nVals = nVals;
            tags.pairs = pairs;
            tags.nPairs = nPairs;
            tags.cacheKind = cacheKind;
            tags.cacheVal = cacheVal;
            tags.strPool = strPool;
            tags.nCached = nCached;
          }
          sink.feature(gt, tags);
          if (gbeg) geometry(c, gbeg, gend, gt, sink);
        }
        c.seek(fend);
      } else if (wire == 0 || wire == 1 || wire == 2 || wire == 5) {
        skipTo(c, wire, featEnd);
      }
    }
  }
  sink.endLayer();
}

static void layer(ByteSource &src, Cursor &c, size_t lbeg, size_t lend, Sink &sink) {
  char name[32] = "";
  bool sawBody = false;
  scanLayerName(c, lbeg, lend, name, sizeof(name), &sawBody);
  const size_t scanStart = sawBody ? lbeg : (size_t)c.tell();
  layerBody(src, c, name, lend, scanStart, sink);
}

void indexLayers(ByteSource &src, LayerIndex &out) {
  out.n = 0;
  out.complete = true;
  const uint64_t total = src.size();
  Cursor c(src, 0, total);
  while (c.tell() < total) {
    uint32_t num, wire;
    field(c, &num, &wire);
    if (num == 3 && wire == 2) {
      const uint64_t llen = c.varint();
      const size_t lbeg = (size_t)c.tell(), lend = (size_t)endOf(lbeg, llen, total);
      if (out.n < LayerIndex::MAX_LAYERS) {
        LayerSpan &sp = out.spans[out.n++];
        sp.lbeg = lbeg;
        sp.lend = lend;
        scanLayerName(c, lbeg, lend, sp.name, sizeof(sp.name), &sp.sawBodyBeforeName);
        sp.afterName = sp.sawBodyBeforeName ? lbeg : (size_t)c.tell();
      } else {
        out.complete = false;
      }
      c.seek(lend);
    } else if (c.eof()) {
      break;
    } else if (wire == 0 || wire == 1 || wire == 2 || wire == 5) {
      skipTo(c, wire, total);
    }
  }
}

bool walkIndexed(ByteSource &src, const LayerIndex &idx, Sink &sink) {
  if (!idx.complete) return walk(src, sink);
  Cursor c(src, 0, src.size());
  for (int i = 0; i < idx.n; ++i) {
    const LayerSpan &sp = idx.spans[i];
    if (!sink.wantLayer(sp.name)) continue;
    layerBody(src, c, sp.name, sp.lend, sp.afterName, sink);
  }
  return true;
}

bool walk(ByteSource &src, Sink &sink) {
  Cursor c(src, 0, src.size());
  const uint64_t total = src.size();
  while (c.tell() < total) {
    uint32_t num, wire;
    field(c, &num, &wire);
    if (num == 3 && wire == 2) {                     // Tile.layers
      const uint64_t llen = c.varint();
      const size_t lbeg = (size_t)c.tell(), lend = (size_t)endOf(lbeg, llen, total);
      layer(src, c, lbeg, lend, sink);
      c.seek(lend);
    } else if (c.eof()) {
      break;
    } else if (wire == 0 || wire == 1 || wire == 2 || wire == 5) {
      skipTo(c, wire, total);
    }
  }
  return true;
}

}  // namespace vtile
