// A small allocator inside one fixed block. **No Arduino dependency.**
//
// First fit, with neighbours merged. It serves the few dozen blocks of one TLS
// session, so nothing cleverer is needed.
#pragma once

#include <stddef.h>
#include <stdint.h>

class Arena {
 public:
  void begin(void *mem, size_t bytes);    // any alignment, at least 64 bytes
  void *calloc(size_t n, size_t size);    // zeroed, 8-byte aligned; nullptr when it does not fit
  void free(void *p);                     // p must satisfy owns()
  bool owns(const void *p) const { return p > base_ && p < base_ + size_; }
  int live() const { return live_; }      // blocks not yet freed

 private:
  struct Head { uint32_t size, used; };   // size: of the payload that follows
  Head *next(Head *h) const { return (Head *)((uint8_t *)(h + 1) + h->size); }
  uint8_t *base_ = nullptr;
  size_t size_ = 0;
  int live_ = 0;
};
