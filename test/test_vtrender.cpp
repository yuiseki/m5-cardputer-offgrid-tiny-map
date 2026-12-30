// An end-to-end render of `src/vtrender.cpp`. Paints a real tile into a 240x135 RGB565 buffer,
// dumps it to a PNG, and locks down regressions via visual inspection + CRC. Tiles live under test/tiles/ (SKIP if absent).
#include "../src/vtrender.h"
#include "../src/vtile.h"
#include "../src/byte_source.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string>
#include <string.h>

// A minimal writer that produces PNG(RGB) without zlib (uncompressed deflate)
static uint32_t crc_table[256];
static void crc_init() {
  for (uint32_t n = 0; n < 256; n++) {
    uint32_t c = n;
    for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    crc_table[n] = c;
  }
}
static uint32_t crc32b(uint32_t crc, const uint8_t *b, size_t n) {
  crc ^= 0xFFFFFFFFu;
  for (size_t i = 0; i < n; i++) crc = crc_table[(crc ^ b[i]) & 0xFF] ^ (crc >> 8);
  return crc ^ 0xFFFFFFFFu;
}
static void be32(uint8_t *p, uint32_t v) { p[0]=v>>24; p[1]=v>>16; p[2]=v>>8; p[3]=v; }
static uint32_t adler(const uint8_t *d, size_t n) {
  uint32_t a = 1, b = 0;
  for (size_t i = 0; i < n; i++) { a = (a + d[i]) % 65521; b = (b + a) % 65521; }
  return (b << 16) | a;
}
static void writePng(const char *path, const uint16_t *fb, int w, int h) {
  crc_init();
  // Raw RGB data (a filter byte of 0 on each row)
  size_t raw_n = (size_t)h * (1 + w * 3);
  uint8_t *raw = (uint8_t *)malloc(raw_n);
  size_t o = 0;
  for (int y = 0; y < h; y++) {
    raw[o++] = 0;
    for (int x = 0; x < w; x++) {
      const uint16_t p = fb[y * w + x];
      raw[o++] = ((p >> 11) & 0x1F) * 255 / 31;
      raw[o++] = ((p >> 5) & 0x3F) * 255 / 63;
      raw[o++] = (p & 0x1F) * 255 / 31;
    }
  }
  // Uncompressed zlib
  size_t zn = 2 + raw_n + (raw_n / 65535 + 1) * 5 + 4;
  uint8_t *z = (uint8_t *)malloc(zn);
  size_t zo = 0;
  z[zo++] = 0x78; z[zo++] = 0x01;
  size_t left = raw_n, ro = 0;
  while (left > 0) {
    size_t blk = left > 65535 ? 65535 : left;
    z[zo++] = (blk == left) ? 1 : 0;
    z[zo++] = blk & 0xFF; z[zo++] = (blk >> 8) & 0xFF;
    z[zo++] = ~blk & 0xFF; z[zo++] = (~blk >> 8) & 0xFF;
    memcpy(z + zo, raw + ro, blk); zo += blk; ro += blk; left -= blk;
  }
  be32(z + zo, adler(raw, raw_n)); zo += 4;

  FILE *f = fopen(path, "wb");
  if (!f) {
    // Was unchecked, and the next fwrite dereferenced null: with the fixture in
    // place but shots/ absent, the whole test segfaulted before asserting
    // anything. A missing output directory should cost the picture, not the run.
    printf("WARN  cannot write %s (%s); skipping the dump\n", path, strerror(errno));
    return;
  }
  const uint8_t sig[8] = {137,80,78,71,13,10,26,10};
  fwrite(sig, 1, 8, f);
  auto chunk = [&](const char *type, const uint8_t *data, size_t n) {
    uint8_t len[4]; be32(len, n); fwrite(len, 1, 4, f);
    fwrite(type, 1, 4, f);
    if (n) fwrite(data, 1, n, f);
    uint8_t cr[4]; uint32_t c = crc32b(0, (const uint8_t *)type, 4);
    c = crc32b(c ^ 0xFFFFFFFFu, data, n) ^ 0; // recompute properly below
    // Correct approach: CRC over the concatenation of type+data
    uint8_t *tmp = (uint8_t *)malloc(4 + n);
    memcpy(tmp, type, 4); if (n) memcpy(tmp + 4, data, n);
    be32(cr, crc32b(0, tmp, 4 + n)); free(tmp);
    fwrite(cr, 1, 4, f);
  };
  uint8_t ihdr[13];
  be32(ihdr, w); be32(ihdr + 4, h); ihdr[8]=8; ihdr[9]=2; ihdr[10]=0; ihdr[11]=0; ihdr[12]=0;
  chunk("IHDR", ihdr, 13);
  chunk("IDAT", z, zo);
  chunk("IEND", nullptr, 0);
  fclose(f);
  free(raw); free(z);
}

static int singlePassBad = 0;

// Everything that needs the real tile. Returns false on failure; a missing
// fixture is not one, because it is gitignored and the synthetic cases remain.
static bool realTile() {
  const char *path = "test/tiles/taito-worst.pbf";
  FILE *f = fopen(path, "rb");
  if (!f) { printf("  SKIP-FIXTURE %s missing; only the synthetic cases ran\n", path); return true; }
  fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t *buf = (uint8_t *)malloc(sz);
  if (fread(buf, 1, sz, f) != (size_t)sz) { printf("FAIL read\n"); return false; }
  fclose(f);

  const int W = 240, H = 135;
  static uint16_t fb[W * H];
  VtRender r(fb, W, H);

  MemSource src(buf, sz);
  // Paint order (bottom to top). Colors are a naive OSM-like style
  r.clear(VtRender::background());                           // background
  r.renderLayer(src, "landcover");   // green (split by class)
  r.renderLayer(src, "landuse");
  r.renderLayer(src, "park");
  r.renderLayer(src, "water");       // water
  r.renderLayer(src, "waterway");
  r.renderLayer(src, "building");    // buildings
  r.renderLayer(src, "transportation"); // roads (major/minor by class)

  writePng("shots/vt-host.png", fb, W, H);

  // Confirm something actually got drawn (not just a single background color)
  uint32_t crc = crc32b(0, (const uint8_t *)fb, sizeof(fb));
  int water = 0, building = 0;
  for (int i = 0; i < W * H; i++) {
    if (fb[i] == vtRgb(0x9C, 0xC2, 0xE5)) water++;
    if (fb[i] == vtRgb(0xC8, 0xC0, 0xB8)) building++;
  }

  // ---- renderLayers must agree with renderLayer, pixel for pixel ----------------
  //
  // This is the whole contract of the single-pass path: it exists to read the tile
  // once instead of once per layer, and it is only worth having if the result is
  // identical. A vector tile stores its layers alphabetically, so arrival order is
  // not paint order, and the priority plane is what reconciles them. If the plane
  // is ever wrong the two images diverge, and this is what notices.
  {
    static const char *const kLayers[] = {"landcover", "landuse",  "park",           "water",
                                          "waterway",  "building", "transportation"};
    const int nLayers = (int)(sizeof(kLayers) / sizeof(kLayers[0]));

    static uint16_t fbA[W * H];
    static uint16_t fbB[W * H];
    static uint8_t plane[W * H];
    memset(plane, 0, sizeof(plane));

    // Reference: one walk per layer, in paint order, as callers do today.
    VtRender ra(fbA, W, H);
    ra.clear(VtRender::background());
    MemSource srcA(buf, sz);
    for (int i = 0; i < nLayers; i++) ra.renderLayer(srcA, kLayers[i]);

    // Under test: one walk for all of them, overlap resolved by the plane.
    VtRender rb(fbB, W, H);
    rb.setPriorityPlane(plane);
    rb.clear(VtRender::background());
    MemSource srcB(buf, sz);
    rb.renderLayers(srcB, kLayers, nLayers);

    long diff = 0;
    for (long i = 0; i < (long)W * H; i++)
      if (fbA[i] != fbB[i]) diff++;

    long painted = 0;
    for (long i = 0; i < (long)W * H; i++)
      if (fbB[i] != VtRender::background()) painted++;

    if (diff) {
      printf("  NG renderLayers differs in %ld of %ld pixels\n", diff, (long)W * H);
      singlePassBad = 1;
    }
    // "identical" is vacuous if neither drew anything.
    if (painted < (long)W * H / 100) {
      printf("  NG single pass painted almost nothing (%ld px)\n", painted);
      singlePassBad = 1;
    }
    if (!singlePassBad)
      printf("  [info] single pass matches per-layer output, %ld of %ld px painted\n", painted, (long)W * H);
  }


  // ---- plane-only rendering must produce the same plane as a full render --------
  //
  // The colour buffer is optional when a plane is set. That is only safe if
  // dropping it changes nothing about which layer wins each pixel, so render both
  // ways and compare the planes rather than trusting the reasoning.
  {
    static const char *const kLayers[] = {"landcover", "landuse",  "park",           "water",
                                          "waterway",  "building", "transportation"};
    const int nLayers = (int)(sizeof(kLayers) / sizeof(kLayers[0]));
    static uint16_t fbC[W * H];
    static uint8_t planeWith[W * H];
    static uint8_t planeWithout[W * H];
    memset(planeWith, 0, sizeof(planeWith));
    memset(planeWithout, 0, sizeof(planeWithout));

    VtRender rc(fbC, W, H);
    rc.setPriorityPlane(planeWith);
    rc.clear(VtRender::background());
    MemSource s1(buf, sz);
    rc.renderLayers(s1, kLayers, nLayers);

    VtRender rp(nullptr, W, H);
    rp.setPriorityPlane(planeWithout);
    rp.clear(VtRender::background());          // must be a no-op, not a crash
    MemSource s2(buf, sz);
    rp.renderLayers(s2, kLayers, nLayers);

    long diff = 0;
    for (long i = 0; i < (long)W * H; i++)
      if (planeWith[i] != planeWithout[i]) diff++;
    if (diff) {
      printf("  NG plane-only differs in %ld of %ld pixels\n", diff, (long)W * H);
      singlePassBad = 1;
    } else {
      printf("  [info] plane-only rendering matches\n");
    }
  }

  printf("  [info] crc=0x%08X water=%d building=%d px  -> shots/vt-host.png\n", crc, water, building);
  free(buf);
  return water > 0 && building > 0;
}

int main() {
  const bool real = realTile();

  // ---- Synthetic edge cases: even-odd hole, RGB565 swap, clipping, priority ----
  {
    auto pbVarint = [](std::string &out, uint64_t v) {
      do { uint8_t b = (uint8_t)(v & 0x7F); v >>= 7; if (v) b |= 0x80; out.push_back((char)b); } while (v);
    };
    auto pbKey = [&](std::string &out, uint32_t fn, uint32_t wt) { pbVarint(out, ((uint64_t)fn << 3) | wt); };
    auto pbBytes = [&](std::string &out, uint32_t fn, const std::string &val) {
      pbKey(out, fn, 2); pbVarint(out, val.size()); out.append(val);
    };
    auto pbZig = [](int32_t v) -> uint32_t { return ((uint32_t)v << 1) ^ (uint32_t)(v >> 31); };
    auto cmdInt = [](uint32_t op, uint32_t count) -> uint32_t { return (op & 7u) | (count << 3); };
    auto addRect = [&](std::string &g, int32_t &px, int32_t &py, int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
      pbVarint(g, cmdInt(1, 1)); pbVarint(g, pbZig(x0 - px)); pbVarint(g, pbZig(y0 - py)); px = x0; py = y0;
      pbVarint(g, cmdInt(2, 3));
      pbVarint(g, pbZig(x1 - px)); pbVarint(g, pbZig(0));       px = x1;
      pbVarint(g, pbZig(0));       pbVarint(g, pbZig(y1 - py)); py = y1;
      pbVarint(g, pbZig(x0 - px)); pbVarint(g, pbZig(0));       px = x0;
      pbVarint(g, cmdInt(7, 1));
    };

    // water: outer square [10,10]-[50,50] with inner hole [20,20]-[40,40] (in 64px extent)
    std::string gHole;
    int32_t px = 0, py = 0;
    addRect(gHole, px, py, 10, 10, 50, 50);
    addRect(gHole, px, py, 20, 20, 40, 40);
    std::string fWater; pbKey(fWater, 3, 0); pbVarint(fWater, 3); pbBytes(fWater, 4, gHole);
    std::string lWater; pbBytes(lWater, 1, "water"); pbBytes(lWater, 2, fWater);

    // building: covers full frame [-10,-10]-[80,80] (tests off-screen clipping + priority)
    std::string gBig; px = 0; py = 0;
    addRect(gBig, px, py, -10, -10, 80, 80);
    std::string fBldg; pbKey(fBldg, 3, 0); pbVarint(fBldg, 3); pbBytes(fBldg, 4, gBig);
    std::string lBldg; pbBytes(lBldg, 1, "building"); pbBytes(lBldg, 2, fBldg);

    // Layers stored in reverse paint order: building first, water second.
    std::string syn;
    pbBytes(syn, 3, lBldg);
    pbBytes(syn, 3, lWater);

    const int SW = 64, SH = 64;
    const uint16_t bg = 0x0000;
    const uint16_t waterCol = vtRgb(0x9C, 0xC2, 0xE5);
    const uint16_t bldgCol = vtRgb(0xC8, 0xC0, 0xB8);

    // 1) Even-odd hole check (water only)
    uint16_t fb1[SW * SH];
    VtRender r1(fb1, SW, SH, 64);
    r1.clear(bg);
    MemSource ms1((const uint8_t *)syn.data(), syn.size());
    r1.renderLayer(ms1, "water");
    if (fb1[15 * SW + 15] != waterCol || fb1[30 * SW + 30] != bg) {
      printf("  NG even-odd hole failed (ring=0x%04X hole=0x%04X)\n", fb1[15 * SW + 15], fb1[30 * SW + 30]);
      singlePassBad = 1;
    }

    // 2) Byte-swap check
    uint16_t fbSwap[SW * SH];
    VtRender rs(fbSwap, SW, SH, 64);
    rs.setSwap(true);
    rs.clear(bg);
    MemSource ms2((const uint8_t *)syn.data(), syn.size());
    rs.renderLayer(ms2, "water");
    const uint16_t wantSwap = (uint16_t)((waterCol << 8) | (waterCol >> 8));
    if (fbSwap[15 * SW + 15] != wantSwap) {
      printf("  NG setSwap failed (got=0x%04X want=0x%04X)\n", fbSwap[15 * SW + 15], wantSwap);
      singlePassBad = 1;
    }

    // 3) Priority plane + clipping: paint order {"water", "building"} -> building wins everywhere
    uint16_t fbP[SW * SH];
    uint8_t prio[SW * SH];
    memset(prio, 0, sizeof(prio));
    VtRender rp(fbP, SW, SH, 64);
    rp.setPriorityPlane(prio);
    rp.clear(bg);
    const char *order[] = {"water", "building"};
    MemSource ms3((const uint8_t *)syn.data(), syn.size());
    rp.renderLayers(ms3, order, 2);
    if (fbP[15 * SW + 15] != bldgCol || fbP[0] != bldgCol || prio[15 * SW + 15] != 2) {
      printf("  NG priority/clip failed (px=0x%04X corner=0x%04X prio=%u)\n",
             fbP[15 * SW + 15], fbP[0], prio[15 * SW + 15]);
      singlePassBad = 1;
    }

    // 4) Indexed renderLayers produces bit-exact output
    uint16_t fbIdx[SW * SH];
    uint8_t prioIdx[SW * SH];
    memset(prioIdx, 0, sizeof(prioIdx));
    VtRender rIdx(fbIdx, SW, SH, 64);
    rIdx.setPriorityPlane(prioIdx);
    rIdx.clear(bg);
    MemSource ms4((const uint8_t *)syn.data(), syn.size());
    vtile::LayerIndex lidx;
    vtile::indexLayers(ms4, lidx);
    rIdx.renderLayers(ms4, order, 2, &lidx);
    if (memcmp(fbP, fbIdx, sizeof(fbP)) != 0 || memcmp(prio, prioIdx, sizeof(prio)) != 0) {
      printf("  NG indexed renderLayers differs from non-indexed\n");
      singlePassBad = 1;
    }
    if (!singlePassBad)
      printf("  [info] synthetic edge cases (hole, swap, clip, priority, indexed) passed\n");
  }

  const bool good = real && !singlePassBad;
  printf("%s  vtrender\n", good ? "PASS" : "FAIL");
  return good ? 0 : 1;
}
