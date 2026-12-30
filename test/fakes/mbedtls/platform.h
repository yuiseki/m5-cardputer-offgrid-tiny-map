#pragma once
#include "../Arduino.h"

namespace fake {
inline void *heapCalloc(size_t n, size_t size) { return heap_caps_calloc(n, size, 0); }
inline void *(*tlsCalloc)(size_t, size_t) = heapCalloc;
inline void (*tlsFree)(void *) = heap_caps_free;
}  // namespace fake
inline int mbedtls_platform_set_calloc_free(void *(*c)(size_t, size_t), void (*f)(void *)) {
  fake::tlsCalloc = c; fake::tlsFree = f; return 0;
}
