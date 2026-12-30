#if defined(ESP_PLATFORM)
#pragma GCC optimize("O3")
#endif

#include "inflate.h"

#include <stdlib.h>
#include <string.h>

// Streaming DEFLATE decoder with a 9-bit primary Huffman lookup table.
// The two tables (3.3 KB) live on the stack; codes longer than 9 bits are decoded
// bit by bit.
namespace inf {

static uint8_t *g_window = nullptr;
static bool g_busy = false;

bool reserveWindow() {
  if (!g_window) g_window = (uint8_t *)malloc(32768);
  return g_window != nullptr;
}

uint8_t *acquireWindow() {
  if (!g_window || g_busy) return nullptr;
  g_busy = true;
  return g_window;
}

void releaseWindow(uint8_t *w) {
  if (w && w == g_window) g_busy = false;
}

namespace {

constexpr int kBad = -1, kFull = -2, kTrunc = -3;
constexpr int kFastBits = 9;
constexpr int kFastMask = (1 << kFastBits) - 1;

struct Huffman {
  int16_t counts[16];
  int16_t symbols[288];
  // Entry: (len << 12) | sym for code lengths 1..kFastBits; 0 means slow path / invalid.
  uint16_t fast[1 << kFastBits];
};

struct BitReader {
  Input &in;
  uint32_t bitbuf = 0;
  int bitcnt = 0;
  bool trunc = false;
  bool eof = false;

  explicit BitReader(Input &i) : in(i) {}

  // Top up bitbuf with up to 24..31 bits without treating EOF as a truncation error
  // (the remaining bits in bitbuf may still contain a complete short symbol like EOB).
  inline void fill() {
    while (!eof && bitcnt <= 24) {
      const int c = in.get();
      if (c < 0) { eof = true; break; }
      bitbuf |= (uint32_t)c << bitcnt;
      bitcnt += 8;
    }
  }

  inline int bits(int need) {
    if (bitcnt < need) {
      fill();
      if (bitcnt < need) { trunc = true; return -1; }
    }
    const int v = (int)(bitbuf & ((1u << need) - 1));
    bitbuf >>= need;
    bitcnt -= need;
    return v;
  }

  // Drop partial byte padding while keeping any whole prefetched bytes intact.
  inline void align() {
    const int drop = bitcnt & 7;
    bitbuf >>= drop;
    bitcnt -= drop;
  }

  inline int nextAlignedByte() {
    if (bitcnt >= 8) {
      const int v = (int)(bitbuf & 0xFFu);
      bitbuf >>= 8;
      bitcnt -= 8;
      return v;
    }
    if (eof) return -1;
    const int c = in.get();
    if (c < 0) eof = true;
    return c;
  }
};

static inline uint32_t reverseBits(uint32_t code, int len) {
  uint32_t r = 0;
  for (int i = 0; i < len; ++i) {
    r = (r << 1) | (code & 1u);
    code >>= 1;
  }
  return r;
}

void build(Huffman &h, const uint8_t *lengths, int n) {
  memset(h.counts, 0, sizeof(h.counts));
  memset(h.fast, 0, sizeof(h.fast));
  for (int i = 0; i < n; i++) ++h.counts[lengths[i]];
  h.counts[0] = 0;

  // Reject over-subscribed trees early, and compute canonical first codes per length.
  int16_t off[16];
  int firstCode[16];
  off[0] = 0;
  firstCode[0] = 0;
  int code = 0;
  for (int len = 1; len < 16; len++) {
    off[len] = (int16_t)(off[len - 1] + h.counts[len - 1]);
    code = (code + h.counts[len - 1]) << 1;
    firstCode[len] = code;
  }

  int nextCode[16];
  memcpy(nextCode, firstCode, sizeof(nextCode));
  for (int i = 0; i < n; i++) {
    const int len = lengths[i];
    if (!len) continue;
    h.symbols[off[len]++] = (int16_t)i;
    const int c = nextCode[len]++;
    if (len <= kFastBits && c < (1 << len)) {
      const uint32_t rev = reverseBits((uint32_t)c, len);
      const uint16_t entry = (uint16_t)((len << 12) | i);
      const uint32_t step = 1u << len;
      for (uint32_t idx = rev; idx < (1u << kFastBits); idx += step) {
        h.fast[idx] = entry;
      }
    }
  }
}

inline int decode(BitReader &br, const Huffman &h) {
  if (br.bitcnt < 15) br.fill();
  if (br.bitcnt >= kFastBits) {
    const uint16_t e = h.fast[br.bitbuf & kFastMask];
    if (e) {
      const int len = e >> 12;
      br.bitbuf >>= len;
      br.bitcnt -= len;
      return e & 0x0FFF;
    }
  } else if (br.bitcnt > 0) {
    // At stream tail with < 9 bits left: fast table still works if entry's length <= available bits!
    const uint16_t e = h.fast[br.bitbuf & kFastMask];
    if (e) {
      const int len = e >> 12;
      if (len <= br.bitcnt) {
        br.bitbuf >>= len;
        br.bitcnt -= len;
        return e & 0x0FFF;
      }
    }
  }
  // Slow path for code lengths 10..15 or truncated streams.
  int code = 0, first = 0, index = 0;
  for (int len = 1; len < 16; len++) {
    if (br.bitcnt == 0) {
      br.fill();
      if (br.bitcnt == 0) { br.trunc = true; return kTrunc; }
    }
    const int b = (int)(br.bitbuf & 1u);
    br.bitbuf >>= 1;
    br.bitcnt -= 1;
    code |= b;
    const int cnt = h.counts[len];
    if (code - first < cnt) return h.symbols[index + (code - first)];
    index += cnt;
    first = (first + cnt) << 1;
    code <<= 1;
  }
  return kBad;
}

static void buildFixedLit(Huffman &h) {
  uint8_t ll[288];
  for (int i = 0; i < 144; i++) ll[i] = 8;
  for (int i = 144; i < 256; i++) ll[i] = 9;
  for (int i = 256; i < 280; i++) ll[i] = 7;
  for (int i = 280; i < 288; i++) ll[i] = 8;
  build(h, ll, 288);
}

static void buildFixedDist(Huffman &h) {
  uint8_t dl[30];
  for (int i = 0; i < 30; i++) dl[i] = 5;
  build(h, dl, 30);
}

const int16_t kLenBase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
const int8_t  kLenExtra[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
const int16_t kDistBase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
const int8_t  kDistExtra[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};

long blocks(BitReader &br, Output &out) {
  Huffman dynLit, dynDist;
  uint8_t litBuf[256];
  size_t litN = 0;
  auto flushLits = [&]() -> bool {
    if (!litN) return true;
    const bool ok = out.write(litBuf, litN);
    litN = 0;
    return ok;
  };

  for (;;) {
    const int final = br.bits(1);
    if (final < 0) return kTrunc;
    const int type = br.bits(2);
    if (type < 0) return kTrunc;
    if (type == 0) {                                   // uncompressed block
      br.align();
      const int l0 = br.nextAlignedByte(), l1 = br.nextAlignedByte();
      const int n0 = br.nextAlignedByte(), n1 = br.nextAlignedByte();
      (void)n0;
      if (l0 < 0 || l1 < 0 || n1 < 0) return kTrunc;
      unsigned len = (unsigned)l0 | ((unsigned)l1 << 8);
      // Drain any prefetched bytes in bitbuf first
      while (len > 0 && br.bitcnt >= 8) {
        const uint8_t b = (uint8_t)(br.bitbuf & 0xFFu);
        br.bitbuf >>= 8;
        br.bitcnt -= 8;
        if (!out.put(b)) return kFull;
        len--;
      }
      // Bulk transfer remaining bytes straight from Input to Output
      uint8_t chunk[256];
      while (len > 0) {
        const size_t want = len < sizeof(chunk) ? len : sizeof(chunk);
        const size_t got = br.in.readBuf(chunk, want);
        if (got == 0) return kTrunc;
        if (!out.write(chunk, got)) return kFull;
        len -= (unsigned)got;
        if (got < want) {
          // Verify whether stream actually ended
          const int c = br.in.get();
          if (c < 0) return kTrunc;
          if (!out.put((uint8_t)c)) return kFull;
          len--;
        }
      }
    } else if (type == 1 || type == 2) {
      const Huffman *litP = nullptr;
      const Huffman *distP = nullptr;
      if (type == 1) {                                 // fixed Huffman (built on stack, 0 BSS)
        buildFixedLit(dynLit);
        buildFixedDist(dynDist);
        litP = &dynLit;
        distP = &dynDist;
      } else {                                         // dynamic Huffman
        const int hlit = br.bits(5) + 257;
        const int hdist = br.bits(5) + 1;
        const int hclen = br.bits(4) + 4;
        if (br.trunc) return kTrunc;
        static const int ord[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
        uint8_t cl[19] = {0};
        for (int i = 0; i < hclen; i++) {
          const int b = br.bits(3);
          if (b < 0) return kTrunc;
          cl[ord[i]] = (uint8_t)b;
        }
        // The code-length table is done with before the distance table is built, so
        // it borrows that space: a third table is 1.6 KB of a 16 KB stack that the
        // SD card's own calls still have to fit under.
        Huffman &clh = dynDist;
        build(clh, cl, 19);
        uint8_t lengths[288 + 32] = {0};
        int n = 0;
        while (n < hlit + hdist) {
          const int sym = decode(br, clh);
          if (sym < 0) return sym;
          if (sym < 16) lengths[n++] = (uint8_t)sym;
          else if (sym == 16) {
            const int r = br.bits(2) + 3;
            if (br.trunc) return kTrunc;
            if (n == 0) return kBad;
            const uint8_t v = lengths[n - 1];
            for (int i = 0; i < r && n < hlit + hdist; i++) lengths[n++] = v;
          } else if (sym == 17) {
            const int r = br.bits(3) + 3;
            if (br.trunc) return kTrunc;
            for (int i = 0; i < r && n < hlit + hdist; i++) lengths[n++] = 0;
          } else {
            const int r = br.bits(7) + 11;
            if (br.trunc) return kTrunc;
            for (int i = 0; i < r && n < hlit + hdist; i++) lengths[n++] = 0;
          }
        }
        build(dynLit, lengths, hlit);
        build(dynDist, lengths + hlit, hdist);
        litP = &dynLit;
        distP = &dynDist;
      }

      for (;;) {                                       // decode the symbol sequence
        const int sym = decode(br, *litP);
        if (sym < 0) { flushLits(); return sym; }
        if (sym < 256) {
          litBuf[litN++] = (uint8_t)sym;
          if (litN == sizeof(litBuf) && !flushLits()) return kFull;
          continue;
        }
        if (!flushLits()) return kFull;
        if (sym == 256) break;                         // end of block
        const int li = sym - 257;
        if (li >= 29) return kBad;
        const int lext = kLenExtra[li];
        const int length = kLenBase[li] + (lext ? br.bits(lext) : 0);
        const int dsym = decode(br, *distP);
        if (dsym < 0) return dsym;
        if (dsym >= 30) return kBad;
        const int dext = kDistExtra[dsym];
        const unsigned distance = (unsigned)(kDistBase[dsym] + (dext ? br.bits(dext) : 0));
        if (br.trunc) return kTrunc;
        if (!out.copy(distance, (unsigned)length)) return kBad;
      }
    } else {
      return kBad;
    }
    if (final) break;
  }
  return out.total();
}

}  // namespace

long inflate(Input &in, Output &out) {
  BitReader br(in);
  return blocks(br, out);
}

long gunzip(Input &in, Output &out) {
  // Strips the gzip header (RFC1952): 0x1F 0x8B 0x08 flags ...
  if (in.get() != 0x1F || in.get() != 0x8B || in.get() != 0x08) return kBad;
  const int flg = in.get();
  if (flg < 0) return kTrunc;
  for (int i = 0; i < 6; i++) if (in.get() < 0) return kTrunc;   // MTIME(4) XFL OS
  if (flg & 0x04) {
    const int x0 = in.get(), x1 = in.get();
    if (x0 < 0 || x1 < 0) return kTrunc;
    const int xl = x0 | (x1 << 8);
    for (int i = 0; i < xl; i++) if (in.get() < 0) return kTrunc;
  }
  if (flg & 0x08) { int c; do { c = in.get(); } while (c > 0); if (c < 0) return kTrunc; }  // FNAME
  if (flg & 0x10) { int c; do { c = in.get(); } while (c > 0); if (c < 0) return kTrunc; }  // FCOMMENT
  if (flg & 0x02) { if (in.get() < 0 || in.get() < 0) return kTrunc; }                      // FHCRC
  return inflate(in, out);
}

long gunzipMem(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap) {
  MemInput in(src, src_len);
  MemOutput out(dst, dst_cap);
  return gunzip(in, out);
}

}  // namespace inf
