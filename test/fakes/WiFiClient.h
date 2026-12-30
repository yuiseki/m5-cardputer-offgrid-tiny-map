#pragma once
#include "Arduino.h"

class WiFiClient {
 public:
  virtual ~WiFiClient() {}
  virtual bool secure() const { return false; }
  virtual bool handshake() { return true; }
  std::string body;
  size_t pos = 0;
  int available() const { return (int)(body.size() - pos); }
  int read(uint8_t *b, size_t n) {
    n = std::min(n, body.size() - pos);
    memcpy(b, body.data() + pos, n);
    pos += n;
    return (int)n;
  }
};
