#pragma once
#include "Arduino.h"
enum { FSPI = 0, HSPI = 1 };
class SPIClass {
 public:
  explicit SPIClass(int) {}
  void begin(int, int, int, int) {}
};
