// A map style, already worked out for one zoom by tools/make-style.sh. **No Arduino dependency.**
//
// A MapLibre style is tens of kilobytes of JSON, and its expressions need an interpreter and
// a heap. Neither fits here. So the PC turns it into small decision trees over the tags of a
// feature ("is class one of these?"), and the device only compares 16-bit codes.
//
// One zoom, all little endian and 2-byte aligned:
//   u16 x 8     counts: sources, props, strings, roots, nodes, paints, lists, text
//   u16         offset in text of every source, prop and string
//   Root  6 B   a layer of the style that draws at this zoom, in paint order
//   Node  8 B   a test on one prop, and where to go. Always further down, so no loops
//   Paint 12 B  what to draw
//   u16         lists of codes, each after its length
//   text        names, each with its NUL
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace vtile { struct Tags; enum class GeomType : uint8_t; }

struct StylePaint {
  uint16_t color, edge;                      // logical RGB565. edge: the outline of a fill
  uint8_t kind, width;                       // width: px of a line
  uint8_t on, off;                           // dashes, px. off 0: a plain line
  uint8_t prio, hasEdge; uint16_t reserved;
};

class StyleTable {
 public:
  enum Kind : uint8_t { Fill = 1, Line = 2 };
  enum Op : uint8_t { Has = 1, Is, In, Less, LessEq };
  static const uint16_t NUMBER = 0x8000, ZERO = 0xC000, NONE = 0x7FFF, OTHER = 0x7FFE;     // codes. Below OTHER: a string
  static const uint16_t LEAF = 0x8000, NOTHING = 0xFFFF;                                    // where a test leads
  static const int MAX_PROPS = 24, MAX_HITS = 12;

  // Keeps `data` (2-byte aligned). false: damaged, and nothing can be drawn with it
  bool load(const uint8_t *data, size_t n);
  int sources() const { return n_[SRC]; }
  const char *source(int i) const { return text_ + off_[i]; }
  bool needsTags(int source) const;
  // What to draw for a feature of that source layer, bottom to top. Returns how many
  int match(int source, const vtile::Tags &tags, vtile::GeomType type, StylePaint *out) const;

  static uint16_t number(long v) { return v < -16000 || v > 16000 ? OTHER : (uint16_t)(ZERO + v); }

  struct Root { uint8_t source, prio; uint16_t at, kind; };
  struct Node { uint8_t prop, op; uint16_t val, yes, no; };

 private:
  enum { SRC, PROP, STR, ROOT, NODE, PAINT, LIST, TEXT, COUNTS };
  uint16_t codeOf(int prop, const vtile::Tags &tags, vtile::GeomType type) const;
  uint16_t stringCode(const char *s) const;
  uint16_t n_[COUNTS] = {0};
  const uint16_t *off_ = nullptr, *list_ = nullptr;
  const Root *root_ = nullptr; const Node *node_ = nullptr; const StylePaint *paint_ = nullptr;
  const char *text_ = nullptr;
};

// The file: this, then the zooms. `id` changes with the contents, so that tiles drawn
// with an older version of a style are not taken for those of the new one
struct StyleFile {
  static const int ZOOMS = 15;
  char magic[4];                             // "TMS1"
  uint32_t id;
  struct Zoom { uint32_t at; uint16_t len, background, label, halo; } zoom[ZOOMS];
  bool ok() const { return magic[0] == 'T' && magic[1] == 'M' && magic[2] == 'S' && magic[3] == '1'; }
};
static_assert(sizeof(StyleFile) == 188, "the layout of the file");
static_assert(sizeof(StylePaint) == 12 && sizeof(StyleTable::Root) == 6 && sizeof(StyleTable::Node) == 8, "the layout of a zoom");

// A name that can be a file name: letters, digits, - and _, at most 23
bool styleNameOk(const char *s);
