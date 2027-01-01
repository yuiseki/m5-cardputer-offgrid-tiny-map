// Asks an index made by tools/make-places.py what the Cardputer would answer.
//   g++ -std=c++17 -o ask test/support/ask_places.cpp src/place_index.cpp && ./ask places.idx umeda "new york"
#include <stdio.h>

#include "../../src/place_index.h"

struct FileSource : ByteSource {
  FILE *f = nullptr;
  uint64_t size() const override { fseeko(f, 0, SEEK_END); return (uint64_t)ftello(f); }
  size_t read(uint64_t off, uint8_t *dst, size_t len) override { return fseeko(f, (off_t)off, SEEK_SET) ? 0 : fread(dst, 1, len, f); }
};

int main(int argc, char **argv) {
  FileSource src; PlaceIndex index;
  if (argc < 2 || !(src.f = fopen(argv[1], "rb")) || !index.open(src)) { fprintf(stderr, "not an index\n"); return 1; }
  static uint8_t block[PlaceIndex::BLOCK];
  for (int a = 2; a < argc; a++) {
    Place p[6]; const int n = index.find(argv[a], p, 6, block);
    printf("/%s  (%d blocks)\n", argv[a], index.reads());
    for (int i = 0; i < n; i++) {
      char en[64], ja[64];
      index.region(p[i].region, false, en, sizeof(en)); index.region(p[i].region, true, ja, sizeof(ja));
      printf("  %s|%s|%s|%s|%s|%.4f|%.4f|%d\n", p[i].latin, p[i].local, PlaceIndex::kindName(p[i].kind), en, ja, p[i].lat, p[i].lon, p[i].score);
    }
  }
}
