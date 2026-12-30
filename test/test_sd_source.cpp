// `src/sd_source.h`: the split archive as one byte stream, and inflating to SD.
//
// The planet is 39 files of 2 GiB. The fake card backs them with a function, so
// the real chunk size and real offsets are exercised without the bytes.
#include "../src/sd_source.h"
#include "support/build.h"
#include "support/check.h"

static const uint64_t C = chunkmap::CHUNK_BYTES;
static uint8_t at(uint64_t o) { return (uint8_t)((o * 0x9E3779B97F4A7C15ull) >> 56); }
static std::string chunkName(int i) { char p[40]; snprintf(p, sizeof(p), "/map.pmtiles.%03d", i); return p; }
static void split(int chunks, uint64_t last) {
  fake::card.reset(); fake::card.mounted = true;
  for (int i = 0; i < chunks; i++)
    fake::card.putVirtual(chunkName(i), i + 1 < chunks ? C : last, [i](uint64_t o) { return at((uint64_t)i * C + o); });
}
static bool same(ChunkedReader &r, uint64_t off, uint32_t n) {
  std::vector<uint8_t> b(n);
  if (r.read64(off, b.data(), n) != n) return false;
  for (uint32_t i = 0; i < n; i++) if (b[i] != at(off + i)) return false;
  return true;
}

int main() {
  chk::watchdog(30);
  const uint64_t total = 38 * C + 1380493092;
  SECTION("a 77 GiB split archive");
  split(39, 1380493092);
  ChunkedReader r;
  OK(r.open("/map.pmtiles")); EQ(r.nChunks, 39); EQ(r.size(), total); OK(!r.single);
  for (uint64_t o : std::vector<uint64_t>{0, C - 1, C, C + 1, 4 * C / 2 - 3, 24ull << 30, 57177183429ull, total - 100}) OK(same(r, o, 100));
  Rng g(1);
  for (int i = 0; i < 300; i++) {
    const uint64_t near = (1 + g.below(38)) * C, o = near - g.below(700);     // mostly across a boundary
    OK(same(r, o, 1 + g.below(1400)));
  }
  uint8_t b[64];
  EQ(r.read64(total - 10, b, 64), 10); EQ(r.read64(total, b, 64), 0); EQ(r.read64(~0ull, b, 64), 0);

  SECTION("sequential reads do not seek");
  // Each seek in a 2 GiB FAT file walks the cluster chain; one per read was fatal.
  r.close(); r.open("/map.pmtiles"); same(r, 5 * C + 1000, 512);
  const long s0 = fake::card.seeks;
  for (int i = 1; i < 200; i++) same(r, 5 * C + 1000 + 512ull * (unsigned)i, 512);
  EQ(fake::card.seeks, s0);

  SECTION("a missing middle chunk ends the archive there");
  fake::card.nodes.erase(chunkName(7));
  OK(r.open("/map.pmtiles")); EQ(r.nChunks, 7); EQ(r.size(), 7 * C);

  SECTION("a chunk that vanishes after open is a short read, not a hang");
  split(3, 1000); r.open("/map.pmtiles"); fake::card.nodes.erase(chunkName(1));
  EQ(r.read64(C - 10, b, 64), 10);
  SdRangeInput in(r, C - 3, 64); int n = 0; while (in.get() >= 0) n++;
  EQ(n, 3);

  SECTION("a single file is used as it is");
  fake::card.reset(); fake::card.mounted = true; fake::card.put("/a", "hello");
  SdSource one; OK(one.open("/a")); EQ(one.size(), 5); EQ(one.read(1, b, 64), 4); OK(!memcmp(b, "ello", 4));
  OK(!one.open("/nope"));

  SECTION("inflate to the card");
  std::string raw; for (int i = 0; i < 100000; i++) raw.push_back((char)at((uint64_t)i));
  const std::string gz = mk::gzipStored(raw);
  auto run = [&](long long space) {
    fake::card.reset(); fake::card.mounted = true; fake::card.spaceLeft = space;
    fs::File f = SD.open("/o", FILE_WRITE);
    SdRingOutput out(f); inf::MemInput mi((const uint8_t *)gz.data(), gz.size());
    const long k = inf::gunzip(mi, out);
    const bool flushed = out.flush();
    return flushed ? k : -99;
  };
  EQ(run(-1), 100000); OK(fake::card.get("/o") == raw);
  for (long long space : {0ll, 1ll, 1024ll, 99999ll}) OK(run(space) < 0);   // a full card is an error, not a short tile
  EQ(run(100000), 100000);

  SECTION("the shared window is borrowed and given back");
  inf::reserveWindow();
  { fs::File f = SD.open("/o", FILE_WRITE); SdRingOutput o1(f); OK(o1.ok && !o1.owned); SdRingOutput o2(f); OK(o2.ok && o2.owned); }
  uint8_t *w = inf::acquireWindow(); OK(w != nullptr); inf::releaseWindow(w);
  return chk::done();
}
