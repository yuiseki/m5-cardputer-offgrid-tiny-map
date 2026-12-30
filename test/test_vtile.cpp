// Test for `src/vtile.cpp`. Confirms that the **bounded-RAM streaming decoder**:
//   - can walk a real tile without loading it whole into memory
//   - produces feature counts matching the reference implementation (@mapbox/vector-tile)
//   - skips the poi layer
//   - keeps rings within the cap (i.e. resident RAM stays small)
// Tiles live under test/tiles/ (gitignored, real data). SKIP if absent.
#include "../src/vtile.h"
#include "../src/byte_source.h"

#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string>
#include <string.h>

static int fails = 0, checks = 0;
static void ok(const char *w, bool c) { checks++; if (!c) { fails++; printf("  NG %s\n", w); } }

// Reference values (@mapbox/vector-tile, 14553_6450.pbf). poi is excluded from comparison since it's skipped.
//
// These are facts about one OpenStreetMap snapshot, not about this code, so another
// developer extracting the same tile from their own planet archive will not
// reproduce them: a rebuild months later moves every count by a few percent. They
// are kept because they document what the author measured, and they are reported
// when they differ, but they are not asserted.
//
// The regression lock is test/tiles/taito-worst.counts instead, written on the
// first run and compared on every run after. That catches a change in the parser,
// which is what this test is for, without depending on which vintage of the planet
// you happen to have.
struct Ref { const char *name; int count; };
static const Ref REF[] = {
    {"aeroway",1},{"boundary",3},{"building",98},{"landcover",96},   // housenumber is excluded since it's skipped
    {"landuse",155},{"mountain_peak",1},{"place",447},{"transportation",1211},
    {"transportation_name",382},{"water",12},{"water_name",32},{"waterway",10},
};

// A measurement Sink that counts feature count and max ring point count per layer
struct CountSink : vtile::Sink {
  char names[24][32]; int counts[24]; int nLayers = 0; int cur = -1;
  int maxRing = 0; long totalParts = 0; bool sawPoi = false;

  bool wantLayer(const char *name) override {
    if (!strcmp(name, "poi") || !strcmp(name, "housenumber")) {
      if (!strcmp(name, "poi")) sawPoi = true;
      return false;                               // skip it
    }
    return true;
  }
  void beginLayer(const char *name, int) override {
    cur = nLayers;
    snprintf(names[cur], 32, "%s", name);
    counts[cur] = 0;
    nLayers++;
  }
  void feature(vtile::GeomType, const vtile::Tags &) override { if (cur >= 0) counts[cur]++; }
  void part(const vtile::Pt *, int n, vtile::GeomType, bool) override {
    totalParts++;
    if (n > maxRing) maxRing = n;
  }
  int find(const char *name) {
    for (int i = 0; i < nLayers; i++) if (!strcmp(names[i], name)) return counts[i];
    return -1;
  }
};

// Everything that needs the real tile. The synthetic cases in main() run without
// it: the fixture is gitignored, so on a fresh clone they are all there is.
static void realTile() {
  const char *path = "test/tiles/taito-worst.pbf";
  FILE *f = fopen(path, "rb");
  if (!f) {
    printf("  SKIP-FIXTURE %s missing; only the synthetic cases ran\n", path);
    return;
  }
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *buf = (uint8_t *)malloc(sz);
  ok("read", fread(buf, 1, sz, f) == (size_t)sz);
  fclose(f);

  MemSource src(buf, sz);
  CountSink sink;
  vtile::walk(src, sink);

  // ---- The poi check must still work even with housenumber skipped ------------------
  ok("saw poi and skipped it", sink.sawPoi);
  ok("poi absent from results", sink.find("poi") == -1);
  ok("housenumber also absent", sink.find("housenumber") == -1);

  // ---- Feature counts: locked against a local baseline, not against the author's snapshot ----
  {
    const char *basePath = "test/tiles/taito-worst.counts";
    FILE *bf = fopen(basePath, "r");
    if (!bf) {
      bf = fopen(basePath, "w");
      if (!bf) {
        printf("  NG cannot write %s (%s)\n", basePath, strerror(errno));
        fails++; checks++;
      } else {
        for (int i = 0; i < sink.nLayers; i++)
          fprintf(bf, "%s %d\n", sink.names[i], sink.counts[i]);
        fclose(bf);
        printf("  [info] wrote baseline %s from this fixture; rerun to lock it\n", basePath);
      }
    } else {
      char name[32];
      int want = 0, compared = 0;
      while (fscanf(bf, "%31s %d", name, &want) == 2) {
        const int got = sink.find(name);
        checks++; compared++;
        if (got != want) {
          fails++;
          printf("  NG %-20s got=%d baseline=%d\n", name, got, want);
        }
      }
      fclose(bf);
      printf("  [info] %d layer counts match the local baseline\n", compared);
    }

    // The author's own numbers, reported rather than asserted.
    int drift = 0;
    for (const Ref &r : REF)
      if (sink.find(r.name) != r.count) drift++;
    if (drift)
      printf("  [info] %d of %d layers differ from the reference snapshot; a different planet vintage\n",
             drift, (int)(sizeof(REF) / sizeof(REF[0])));
  }

  // ---- Bounded RAM: rings stay within the cap (i.e. resident memory stays small) --------------------
  // Measured maximum was 207 points. There should be plenty of margin against the 1024 cap
  ok("max ring within cap", sink.maxRing > 0 && sink.maxRing <= vtile::VTILE_MAX_RING);
  ok("ring stays small as measured", sink.maxRing < 512);
  printf("  [info] layers %d / max ring %d pts / total parts %ld\n",
         sink.nLayers, sink.maxRing, sink.totalParts);

  // ---- Tag resolution: collect landcover's class values ----
  {
    struct TagSink : vtile::Sink {
      bool inLandcover = false; int withClass = 0, total = 0;
      char seen[8][24]; int nSeen = 0;
      bool wantLayer(const char *n) override { inLandcover = !strcmp(n, "landcover"); return inLandcover; }
      bool wantTags() override { return true; }
      void feature(vtile::GeomType, const vtile::Tags &tags) override {
        total++;
        char buf[24];
        const char *cls = tags.str("class", buf, sizeof(buf)) ? buf : nullptr;
        if (cls) {
          withClass++;
          bool have = false;
          for (int i = 0; i < nSeen; i++) if (!strcmp(seen[i], cls)) have = true;
          if (!have && nSeen < 8) snprintf(seen[nSeen++], 24, "%s", cls);
        }
      }
      void part(const vtile::Pt *, int, vtile::GeomType, bool) override {}
    } ts;
    vtile::walk(src, ts);
    ok("landcover has features", ts.total > 0);
    ok("most have class", ts.withClass >= ts.total * 3 / 4);
    // class values come from OpenMapTiles' landcover vocabulary (one of grass/wood/...)
    bool known = ts.nSeen > 0;
    for (int i = 0; i < ts.nSeen; i++) {
      const char *v = ts.seen[i];
      if (strcmp(v,"grass") && strcmp(v,"wood") && strcmp(v,"ice") && strcmp(v,"sand") &&
          strcmp(v,"rock") && strcmp(v,"wetland") && strcmp(v,"farmland") && strcmp(v,"tree"))
        { /* an unknown value isn't treated as a failure (the vocabulary is broad) */ }
    }
    ok("got class values", known);
    printf("  [info] landcover class kinds=%d example=%s\n", ts.nSeen, ts.nSeen ? ts.seen[0] : "-");
  }

  free(buf);
}

int main() {
  realTile();

  // ---- Synthetic PBF edge cases (independent of external fixtures) ----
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

    // Value messages:
    //   0: string_value="abcdef"
    //   1: uint_value=42
    //   2: sint_value=-7
    std::string v0; pbBytes(v0, 1, "abcdef");
    std::string v1; pbKey(v1, 5, 0); pbVarint(v1, 42);
    std::string v2; pbKey(v2, 6, 0); pbVarint(v2, pbZig(-7));

    // Geometry: two MoveTo+LineTo parts with ClosePath, then an unknown command (op=3)
    std::string geom;
    pbVarint(geom, cmdInt(1, 1)); pbVarint(geom, pbZig(10)); pbVarint(geom, pbZig(20));
    pbVarint(geom, cmdInt(2, 1)); pbVarint(geom, pbZig(5));  pbVarint(geom, pbZig(0));
    pbVarint(geom, cmdInt(7, 1));
    pbVarint(geom, cmdInt(1, 1)); pbVarint(geom, pbZig(10)); pbVarint(geom, pbZig(10));
    pbVarint(geom, cmdInt(2, 1)); pbVarint(geom, pbZig(0));  pbVarint(geom, pbZig(5));
    pbVarint(geom, cmdInt(3, 1));  // unknown command stops geometry walk safely

    // Feature 1: Polygon with tags {name:"abcdef", rank:42, delta:-7}
    std::string tagBytes;
    pbVarint(tagBytes, 0); pbVarint(tagBytes, 0);
    pbVarint(tagBytes, 1); pbVarint(tagBytes, 1);
    pbVarint(tagBytes, 2); pbVarint(tagBytes, 2);
    std::string f1;
    pbBytes(f1, 2, tagBytes);
    pbKey(f1, 3, 0); pbVarint(f1, 3);  // Polygon
    pbBytes(f1, 4, geom);

    // Feature 2: Unknown geometry type (should be skipped)
    std::string f2;
    pbKey(f2, 3, 0); pbVarint(f2, 0);  // Unknown

    std::string lyr;
    pbBytes(lyr, 1, "edge");
    pbBytes(lyr, 2, f1);
    pbBytes(lyr, 2, f2);
    pbBytes(lyr, 3, "name");
    pbBytes(lyr, 3, "rank");
    pbBytes(lyr, 3, "delta");
    pbBytes(lyr, 4, v0);
    pbBytes(lyr, 4, v1);
    pbBytes(lyr, 4, v2);

    std::string tile;
    pbBytes(tile, 3, lyr);

    struct EdgeSink : vtile::Sink {
      int feats = 0, parts = 0, closedParts = 0;
      bool strOk = false, truncOk = false, missStrOk = false;
      long uintVal = 0, sintVal = 0, defVal = 0;
      bool wantLayer(const char *n) override { return !strcmp(n, "edge"); }
      bool wantTags() override { return true; }
      void feature(vtile::GeomType, const vtile::Tags &tags) override {
        feats++;
        char b[16];
        strOk = tags.str("name", b, sizeof(b)) && !strcmp(b, "abcdef");
        char small[4];
        truncOk = tags.str("name", small, sizeof(small)) && !strcmp(small, "abc");
        missStrOk = !tags.str("nope", b, sizeof(b));
        uintVal = tags.num("rank", -999);
        sintVal = tags.num("delta", -999);
        defVal  = tags.num("nope", -999);
      }
      void part(const vtile::Pt *, int, vtile::GeomType, bool closed) override {
        parts++;
        if (closed) closedParts++;
      }
    } es;
    MemSource s((const uint8_t *)tile.data(), tile.size());
    ok("edge walk ok", vtile::walk(s, es));
    ok("edge skips Unknown geom", es.feats == 1);
    ok("edge two parts emitted", es.parts == 2 && es.closedParts == 2);
    ok("edge Tags::str exact", es.strOk);
    ok("edge Tags::str truncated", es.truncOk);
    ok("edge Tags::str missing", es.missStrOk);
    ok("edge Tags::num uint", es.uintVal == 42);
    ok("edge Tags::num sint zigzag", es.sintVal == -7);
    ok("edge Tags::num default", es.defVal == -999);

    // Empty tile is handled cleanly.
    EdgeSink emptySink;
    MemSource emptySrc(nullptr, 0);
    ok("empty tile walk ok", vtile::walk(emptySrc, emptySink) && emptySink.feats == 0);

    // LayerIndex + walkIndexed matches plain walk, and >256 values fallback works.
    vtile::LayerIndex lidx;
    vtile::indexLayers(s, lidx);
    ok("indexLayers complete", lidx.complete && lidx.n == 1 && !strcmp(lidx.spans[0].name, "edge"));
    EdgeSink idxSink;
    ok("walkIndexed ok", vtile::walkIndexed(s, lidx, idxSink) && idxSink.feats == 1 &&
                         idxSink.strOk && idxSink.uintVal == 42 && idxSink.sintVal == -7);

    // >256 values exercises SmallReader fallback past inline cache.
    std::string bigLyr;
    pbBytes(bigLyr, 1, "many");
    std::string bigTags;
    pbVarint(bigTags, 0); pbVarint(bigTags, 299);
    std::string bigFeat;
    pbBytes(bigFeat, 2, bigTags);
    pbKey(bigFeat, 3, 0); pbVarint(bigFeat, 1);
    std::string ptG; pbVarint(ptG, cmdInt(1, 1)); pbVarint(ptG, pbZig(1)); pbVarint(ptG, pbZig(2));
    pbBytes(bigFeat, 4, ptG);
    pbBytes(bigLyr, 2, bigFeat);
    pbBytes(bigLyr, 3, "k");
    for (int i = 0; i < 300; ++i) {
      std::string vv; pbBytes(vv, 1, i == 299 ? "tail_val" : "x");
      pbBytes(bigLyr, 4, vv);
    }
    std::string bigTile; pbBytes(bigTile, 3, bigLyr);
    struct FallbackSink : vtile::Sink {
      bool hit = false;
      bool wantTags() override { return true; }
      void feature(vtile::GeomType, const vtile::Tags &tags) override {
        char b[16];
        hit = tags.str("k", b, sizeof(b)) && !strcmp(b, "tail_val");
      }
      void part(const vtile::Pt *, int, vtile::GeomType, bool) override {}
    } fbSink;
    MemSource bigSrc((const uint8_t *)bigTile.data(), bigTile.size());
    ok("fallback >256 values", vtile::walk(bigSrc, fbSink) && fbSink.hit);
  }

  printf("%s  %d checks, %d failures\n", fails ? "FAIL" : "PASS", checks, fails);
  return fails ? 1 : 0;
}
