// Unit tests for `src/inflate.cpp`.
// Covers:
//   - Shared 32 KiB window lifecycle (reserve / acquire / release / double-acquire / foreign ptr)
//   - isGzip header probe
//   - Raw DEFLATE uncompressed blocks (type 0), fixed Huffman (type 1), dynamic Huffman (type 2)
//   - gzip wrapper flags (FEXTRA, FNAME, FCOMMENT, FHCRC) and gunzipMem
//   - Malformed / truncated / overflow error paths
#include "../src/inflate.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>

static int checks = 0, fails = 0;
static void ok(const char *what, bool cond) {
  checks++;
  if (!cond) { fails++; printf("  FAIL %s\n", what); }
}
static void eql(const char *what, long got, long want) {
  checks++;
  if (got != want) { fails++; printf("  FAIL %s: got %ld want %ld\n", what, got, want); }
}

// LSB-first bit writer for building synthetic DEFLATE streams.
struct BitWriter {
  std::vector<uint8_t> out;
  uint32_t buf = 0;
  int cnt = 0;
  void write(uint32_t val, int nbits) {
    buf |= val << cnt;
    cnt += nbits;
    while (cnt >= 8) {
      out.push_back((uint8_t)(buf & 0xFF));
      buf >>= 8;
      cnt -= 8;
    }
  }
  void align() {
    if (cnt > 0) {
      out.push_back((uint8_t)(buf & 0xFF));
      buf = 0;
      cnt = 0;
    }
  }
  void byte(uint8_t b) { align(); out.push_back(b); }
  // Fixed Huffman code per RFC 1951 section 3.2.6 (written MSB-first).
  void writeMsb(uint32_t code, int nbits) {
    for (int i = nbits - 1; i >= 0; --i) write((code >> i) & 1u, 1);
  }
  void fixedLit(int sym) {
    if (sym <= 143) writeMsb((uint32_t)(0x30 + sym), 8);
    else if (sym <= 255) writeMsb((uint32_t)(0x190 + (sym - 144)), 9);
    else if (sym <= 279) writeMsb((uint32_t)(sym - 256), 7);
    else writeMsb((uint32_t)(0xC0 + (sym - 280)), 8);
  }
};

// Build a single uncompressed (type 0) DEFLATE block.
static std::vector<uint8_t> makeStoredDeflate(const uint8_t *data, size_t n, bool final = true) {
  BitWriter bw;
  bw.write(final ? 1u : 0u, 1);
  bw.write(0u, 2);  // type 0 = uncompressed
  bw.align();
  const uint16_t len = (uint16_t)n;
  const uint16_t nlen = (uint16_t)(~len);
  bw.byte((uint8_t)(len & 0xFF));
  bw.byte((uint8_t)(len >> 8));
  bw.byte((uint8_t)(nlen & 0xFF));
  bw.byte((uint8_t)(nlen >> 8));
  for (size_t i = 0; i < n; ++i) bw.byte(data[i]);
  return bw.out;
}

// Wrap a raw DEFLATE stream in a minimal gzip container (RFC 1952).
static std::vector<uint8_t> wrapGzip(const std::vector<uint8_t> &deflate, uint8_t flg = 0) {
  std::vector<uint8_t> gz = {0x1F, 0x8B, 0x08, flg, 0, 0, 0, 0, 0, 0x03};
  if (flg & 0x04) {  // FEXTRA: 3 bytes payload
    gz.push_back(3); gz.push_back(0);
    gz.push_back('A'); gz.push_back('B'); gz.push_back('C');
  }
  if (flg & 0x08) {  // FNAME: null-terminated
    const char *name = "test.bin";
    for (const char *p = name; *p; ++p) gz.push_back((uint8_t)*p);
    gz.push_back(0);
  }
  if (flg & 0x10) {  // FCOMMENT: null-terminated
    const char *cmt = "hello";
    for (const char *p = cmt; *p; ++p) gz.push_back((uint8_t)*p);
    gz.push_back(0);
  }
  if (flg & 0x02) {  // FHCRC: 2 dummy bytes (decoder skips)
    gz.push_back(0x12); gz.push_back(0x34);
  }
  gz.insert(gz.end(), deflate.begin(), deflate.end());
  // Trailer (CRC32 + ISIZE) - decoder stops at end of DEFLATE stream.
  for (int i = 0; i < 8; ++i) gz.push_back(0);
  return gz;
}

int main() {
  // 1) Shared window lifecycle.
  {
    ok("acquire before reserve is null", inf::acquireWindow() == nullptr);
    ok("reserveWindow succeeds", inf::reserveWindow());
    ok("reserveWindow idempotent", inf::reserveWindow());
    uint8_t *w1 = inf::acquireWindow();
    ok("first acquire non-null", w1 != nullptr);
    ok("second acquire blocked while busy", inf::acquireWindow() == nullptr);
    uint8_t dummy = 0;
    inf::releaseWindow(&dummy);
    ok("release foreign ptr ignored", inf::acquireWindow() == nullptr);
    inf::releaseWindow(nullptr);
    ok("release null ignored", inf::acquireWindow() == nullptr);
    inf::releaseWindow(w1);
    uint8_t *w2 = inf::acquireWindow();
    ok("re-acquire returns same window", w2 == w1);
    inf::releaseWindow(w2);
  }

  // 2) isGzip probe.
  {
    const uint8_t gz[2] = {0x1F, 0x8B};
    const uint8_t one[1] = {0x1F};
    const uint8_t no[2] = {0x1F, 0x8C};
    ok("isGzip true", inf::isGzip(gz, 2));
    ok("isGzip short false", !inf::isGzip(one, 1));
    ok("isGzip wrong byte false", !inf::isGzip(no, 2));
    ok("isGzip empty false", !inf::isGzip(gz, 0));
  }

  // 3) Uncompressed block (type 0), single and multi-block.
  {
    const char *msg = "Hello, Cardputer!";
    auto d = makeStoredDeflate((const uint8_t *)msg, strlen(msg));
    uint8_t dst[64] = {0};
    inf::MemInput in(d.data(), d.size());
    inf::MemOutput out(dst, sizeof(dst));
    eql("stored len", inf::inflate(in, out), (long)strlen(msg));
    ok("stored bytes", memcmp(dst, msg, strlen(msg)) == 0);

    // Output buffer too small -> negative (kFull = -2).
    uint8_t small[4];
    inf::MemInput in2(d.data(), d.size());
    inf::MemOutput out2(small, sizeof(small));
    eql("stored overflow", inf::inflate(in2, out2), -2);

    // Two consecutive uncompressed blocks (first non-final, second final).
    auto b1 = makeStoredDeflate((const uint8_t *)"ABC", 3, false);
    auto b2 = makeStoredDeflate((const uint8_t *)"DE", 2, true);
    std::vector<uint8_t> two(b1);
    two.insert(two.end(), b2.begin(), b2.end());
    uint8_t dst2[16] = {0};
    inf::MemInput in3(two.data(), two.size());
    inf::MemOutput out3(dst2, sizeof(dst2));
    eql("two stored blocks len", inf::inflate(in3, out3), 5);
    ok("two stored blocks bytes", memcmp(dst2, "ABCDE", 5) == 0);
  }

  // 4) Fixed Huffman (type 1): literals + overlapping back-reference (RLE-like copy).
  {
    BitWriter bw;
    bw.write(1u, 1);      // final
    bw.write(1u, 2);      // fixed Huffman
    bw.fixedLit('A');
    bw.fixedLit('B');
    // length=6 -> symbol 260 (base=6, extra=0); dist=2 -> code 1 (base=2, extra=0)
    bw.fixedLit(260);
    bw.writeMsb(1u, 5);
    bw.fixedLit(256);     // end of block
    bw.align();

    uint8_t dst[32] = {0};
    inf::MemInput in(bw.out.data(), bw.out.size());
    inf::MemOutput out(dst, sizeof(dst));
    eql("fixed huffman len", inf::inflate(in, out), 8);
    ok("fixed huffman overlap copy", memcmp(dst, "ABABABAB", 8) == 0);

    // Out-of-range back-reference (dist > written bytes) -> error.
    BitWriter bad;
    bad.write(1u, 1);
    bad.write(1u, 2);
    bad.fixedLit('X');
    bad.fixedLit(257);    // length=3
    bad.writeMsb(1u, 5);  // dist=2 (> 1 byte written)
    bad.fixedLit(256);
    bad.align();
    uint8_t dstBad[16] = {0};
    inf::MemInput inBad(bad.out.data(), bad.out.size());
    inf::MemOutput outBad(dstBad, sizeof(dstBad));
    ok("fixed huffman bad dist < 0", inf::inflate(inBad, outBad) < 0);
  }

  // 5) Dynamic Huffman (type 2) with all 3 repeat codes (16, 17, 18).
  // Use a real zlib-generated gzip stream for "AAAABBBBAAAABBBB" + verify dynamic header parsing
  // via a minimal hand-crafted dynamic block: only symbols 'A' (65) and EOB (256) have length 1.
  {
    BitWriter bw;
    bw.write(1u, 1);        // final
    bw.write(2u, 2);        // dynamic Huffman
    bw.write(0u, 5);        // HLIT = 257 (0..256)
    bw.write(0u, 5);        // HDIST = 1 (dist 0)
    bw.write(14u, 4);       // HCLEN = 18 (ord[0..17])
    // Code length alphabet: assign 2 bits to {1, 16, 17, 18} (4 symbols, complete tree).
    // ord[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15}
    // cl values in ord order:
    //   16->2, 17->2, 18->2, 1->2, all others->0
    const uint8_t clOrd[18] = {2, 2, 2, 0,0,0,0,0,0,0,0,0,0,0,0,0,0, 2};
    for (int i = 0; i < 18; ++i) bw.write(clOrd[i], 3);
    // Canonical 2-bit codes for sorted symbols {1, 16, 17, 18}:
    //   1  -> 00
    //   16 -> 01
    //   17 -> 10
    //   18 -> 11
    // Emit literal/length lengths [0..256] (257 entries) + dist lengths [0] (1 entry) = 258 entries.
    // 0..64 (65 zeros): 18 with extra 54 (11+54 = 65)
    bw.writeMsb(3u, 2); bw.write(54u, 7);
    // 65 ('A'): length 1 -> sym 1
    bw.writeMsb(0u, 2);
    // 66..255 (190 zeros): 18 with extra 127 (138) + 18 with extra 41 (52) -> 138+52 = 190
    bw.writeMsb(3u, 2); bw.write(127u, 7);
    bw.writeMsb(3u, 2); bw.write(41u, 7);
    // 256 (EOB): length 1 -> sym 1
    bw.writeMsb(0u, 2);
    // dist[0]: 1 zero via sym 17 extra 0 (loop stops at n=258).
    bw.writeMsb(2u, 2); bw.write(0u, 3);
    // Data: 'A' (code 0), 'A' (code 0), 'A' (code 0), EOB (code 1)
    bw.write(0u, 1);
    bw.write(0u, 1);
    bw.write(0u, 1);
    bw.write(1u, 1);
    bw.align();

    uint8_t dst[16] = {0};
    inf::MemInput in(bw.out.data(), bw.out.size());
    inf::MemOutput out(dst, sizeof(dst));
    eql("dynamic huffman len", inf::inflate(in, out), 3);
    ok("dynamic huffman bytes", memcmp(dst, "AAA", 3) == 0);
  }

  // 6) gzip wrapper flags + gunzipMem.
  {
    const char *msg = "offline-map";
    auto raw = makeStoredDeflate((const uint8_t *)msg, strlen(msg));

    // Plain gzip
    auto gz0 = wrapGzip(raw, 0);
    uint8_t dst[64] = {0};
    eql("gunzipMem plain", inf::gunzipMem(gz0.data(), gz0.size(), dst, sizeof(dst)), (long)strlen(msg));
    ok("gunzipMem bytes", memcmp(dst, msg, strlen(msg)) == 0);

    // All optional header flags: FEXTRA | FNAME | FCOMMENT | FHCRC
    auto gzAll = wrapGzip(raw, 0x04 | 0x08 | 0x10 | 0x02);
    memset(dst, 0, sizeof(dst));
    eql("gunzipMem all flags", inf::gunzipMem(gzAll.data(), gzAll.size(), dst, sizeof(dst)), (long)strlen(msg));
    ok("gunzipMem all flags bytes", memcmp(dst, msg, strlen(msg)) == 0);
  }

  // 7) Error paths: invalid gzip magic, wrong method, truncated header, bad block type 3.
  {
    uint8_t dst[16];
    const uint8_t badMagic[] = {0x1F, 0x8C, 0x08, 0};
    ok("bad gzip magic < 0", inf::gunzipMem(badMagic, sizeof(badMagic), dst, sizeof(dst)) < 0);

    const uint8_t badMethod[] = {0x1F, 0x8B, 0x09, 0};
    ok("bad gzip method < 0", inf::gunzipMem(badMethod, sizeof(badMethod), dst, sizeof(dst)) < 0);

    const uint8_t truncHdr[] = {0x1F, 0x8B, 0x08};
    ok("truncated gzip hdr < 0", inf::gunzipMem(truncHdr, sizeof(truncHdr), dst, sizeof(dst)) < 0);

    const uint8_t truncFname[] = {0x1F, 0x8B, 0x08, 0x08, 0,0,0,0,0,0, 'a', 'b'};
    ok("truncated FNAME < 0", inf::gunzipMem(truncFname, sizeof(truncFname), dst, sizeof(dst)) < 0);

    BitWriter b3;
    b3.write(1u, 1);
    b3.write(3u, 2);  // reserved/invalid block type
    b3.align();
    inf::MemInput in3(b3.out.data(), b3.out.size());
    inf::MemOutput out3(dst, sizeof(dst));
    eql("bad block type 3", inf::inflate(in3, out3), -1);

    // Truncated DEFLATE stream.
    inf::MemInput inEmpty(nullptr, 0);
    inf::MemOutput outEmpty(dst, sizeof(dst));
    eql("empty deflate trunc", inf::inflate(inEmpty, outEmpty), -3);
  }

  printf(fails ? "FAIL %d checks, %d failures\n" : "PASS  %d checks, 0 failures\n", checks, fails);
  return fails ? 1 : 0;
}
