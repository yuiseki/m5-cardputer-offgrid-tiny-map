#pragma once
#include "FS.h"
#include "SPI.h"

class SDFS : public fs::FS {
 public:
  bool begin(int, SPIClass &, uint32_t) { return fake::card.mounted = fake::card.inserted; }
  void end() { fake::card.mounted = false; }
  uint8_t cardType() { return fake::card.mounted ? 3 : 0; }
  uint64_t cardSize() { return 128ull << 30; }
};
inline SDFS SD;
