// Finds places by the start of their name in /places.idx, which tools/make-places.py
// writes. **No Arduino dependency.**
//
// Millions of names, and a few kilobytes to search them with. The file is a tree of
// blocks sorted by name, where each branch also carries the highest score below it. So
// "the six most important places that start with to" reads a few blocks along the
// promising branches, not the hundred thousand names that match.
//
// All little endian:
//   Header   32 B  "TPI1", u32 blocks, u32 root, u32 names, u32 regions at, u16 regions, 10 B zero
//   blocks         BLOCK bytes each: u8 level (0: names), u8 entries, then the entries
//     branch       u8 highest score, u32 block, text first key
//     name         u8 score, u8 kind, u16 region, i24 lat, i24 lon, text key, text Latin name, text local name
//   regions        u32 offset of each from `regions at`, then text Latin, text local ("Illinois, US")
//   text           u8 length, then the bytes
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "byte_source.h"

struct Place {
  char latin[48], local[48];                 // local: "" when it is the same
  double lat, lon;
  uint16_t region;
  uint8_t score, kind;
  bool exact;                                // the whole name was typed
};

class PlaceIndex {
 public:
  static const int BLOCK = 2048, KEY = 24;
  enum Kind : uint8_t { Country, State, City, Town, Village, Suburb, Quarter, Hamlet, Island, Station, Peak, Airport, Other, KINDS };

  bool open(ByteSource &src);                // false: not an index
  uint32_t names() const { return names_; }
  // The best matches, most important first, whole names before beginnings. `buf`: BLOCK bytes
  int find(const char *typed, Place *out, int cap, uint8_t *buf);
  bool region(uint16_t i, bool local, char *out, size_t cap);
  int reads() const { return reads_; }       // blocks read by the last find()

  // What is compared: lower case letters and digits only, at most KEY of them
  static size_t normalise(const char *typed, char *key);
  static const char *kindName(uint8_t kind, bool ja = false);
  static int zoomFor(uint8_t kind);          // at which a place of that kind fits the screen

 private:
  struct Branch { uint32_t block; uint8_t score; };
  static const int FRONTIER = 96;
  int collect(const char *key, size_t n, bool exact, Place *out, int have, int cap, uint8_t *buf);
  ByteSource *src_ = nullptr;
  uint32_t blocks_ = 0, root_ = 0, names_ = 0, regionsAt_ = 0;
  uint16_t regions_ = 0;
  int reads_ = 0;
};
