// `src/arena.cpp` against a model: blocks never overlap, are zeroed and aligned,
// and everything freed can be used again.
#include "../src/arena.h"

#include <memory>
#include <vector>

#include "support/check.h"

int main() {
  chk::watchdog(30);
  std::unique_ptr<uint64_t[]> mem(new uint64_t[4096]); Arena a;
  SECTION("before begin"); OK(a.calloc(1, 8) == nullptr);
  a.begin(mem.get(), 32768);
  SECTION("limits");
  OK(!a.calloc(0, 8)); OK(!a.calloc(8, 0)); OK(!a.calloc(SIZE_MAX, 2)); OK(!a.calloc(SIZE_MAX / 2, 3)); OK(!a.calloc(1, 32768)); EQ(a.live(), 0);
  void *all = a.calloc(1, 32760); OK(all != nullptr); OK(!a.calloc(1, 1)); a.free(all); EQ(a.live(), 0);
  a.free(all); EQ(a.live(), 0);                                // twice does no harm
  SECTION("one TLS buffer fits beside the handshake, the second does not");
  { void *cfg = a.calloc(1, 400), *in = a.calloc(1, 16717); OK(cfg && in); OK(!a.calloc(1, 16717)); OK(a.calloc(1, 12000) != nullptr); }
  SECTION("any alignment");
  for (size_t o = 0; o < 8; o++) {
    a.begin((uint8_t *)mem.get() + o, 1000); uint8_t *p = (uint8_t *)a.calloc(1, 900);
    OK(p && (uintptr_t)p % 8 == 0 && p + 900 <= (uint8_t *)mem.get() + o + 1000);
  }
  SECTION("random use");
  a.begin(mem.get(), 32768); Rng r(3);
  struct B { uint8_t *p; size_t n; uint8_t tag; }; std::vector<B> v; long failed = 0;
  for (int i = 0; i < 40000; i++) {
    if (r.below(100) < 52) {
      const size_t n = 1 + (r.below(10) ? r.below(300) : r.below(9000));
      uint8_t *p = (uint8_t *)a.calloc(1, n);
      if (!p) { failed++; continue; }
      bool zero = true; for (size_t k = 0; k < n; k++) zero &= !p[k];
      if (!zero || (uintptr_t)p % 8 || !a.owns(p) || p + n > (uint8_t *)(mem.get() + 4096)) { OK(!"bad block"); break; }
      const uint8_t tag = (uint8_t)(1 + r.below(255)); memset(p, tag, n); v.push_back({p, n, tag});
    } else if (v.size()) {
      const size_t k = r.below((uint32_t)v.size()); const B b = v[k]; v[k] = v.back(); v.pop_back();
      bool same = true; for (size_t j = 0; j < b.n; j++) same &= b.p[j] == b.tag;
      if (!same) { OK(!"block overwritten"); break; }
      a.free(b.p);
    }
    if (a.live() != (int)v.size()) { OK(!"live count"); break; }
  }
  OK(failed > 0);
  for (auto &b : v) a.free(b.p);
  EQ(a.live(), 0); OK(a.calloc(1, 32760) != nullptr);          // no fragmentation is left behind
  int out; OK(!a.owns(&out)); OK(!a.owns(nullptr));
  return chk::done();
}
