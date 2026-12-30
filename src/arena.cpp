#include "arena.h"

#include <string.h>

void Arena::begin(void *mem, size_t bytes) {
  const size_t skip = (8 - (uintptr_t)mem % 8) % 8;
  base_ = (uint8_t *)mem + skip;
  size_ = (bytes - skip) & ~(size_t)7;
  live_ = 0;
  Head *h = (Head *)base_;
  h->size = (uint32_t)(size_ - sizeof(Head));
  h->used = 0;
}

void *Arena::calloc(size_t n, size_t size) {
  if (!base_ || !n || !size || n > size_ / size) return nullptr;
  const uint32_t want = (uint32_t)((n * size + 7) & ~(size_t)7);
  const uint8_t *end = base_ + size_;
  for (Head *h = (Head *)base_; (uint8_t *)h < end; h = next(h)) {
    if (h->used) continue;
    while ((uint8_t *)next(h) < end && !next(h)->used) h->size += (uint32_t)sizeof(Head) + next(h)->size;
    if (h->size < want) continue;
    if (h->size >= want + sizeof(Head) + 8) {          // enough left over to be a block of its own
      const uint32_t rest = h->size - want - (uint32_t)sizeof(Head);
      h->size = want;
      next(h)->size = rest;
      next(h)->used = 0;
    }
    h->used = 1;
    live_++;
    memset(h + 1, 0, h->size);
    return h + 1;
  }
  return nullptr;
}

void Arena::free(void *p) {
  Head *h = (Head *)p - 1;
  if (!h->used) return;
  h->used = 0;
  live_--;
}
