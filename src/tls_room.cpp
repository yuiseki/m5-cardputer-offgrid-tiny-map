#include "tls_room.h"

#include <Arduino.h>
#include <mbedtls/platform.h>

#include "arena.h"

static Arena gArena;
// Wi-Fi's own task uses mbedTLS too (WPA), at any moment. **Only the task that
// opened the room is served from it**, so the arena needs no lock.
static TaskHandle_t gOwner = nullptr;

static void *roomCalloc(size_t n, size_t size) {
  if (gOwner && xTaskGetCurrentTaskHandle() == gOwner) {
    void *p = gArena.calloc(n, size);
    if (p) return p;
  }
  return heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);   // as mbedTLS does by default
}
static void roomFree(void *p) {
  if (gArena.owns(p)) gArena.free(p);
  else heap_caps_free(p);
}

TlsRoom::TlsRoom(void *mem, size_t bytes) {
  if (!mem || gOwner) return;
  gArena.begin(mem, bytes);
  gOwner = xTaskGetCurrentTaskHandle();
  mbedtls_platform_set_calloc_free(roomCalloc, roomFree);
  on_ = true;
}

TlsRoom::~TlsRoom() {
  if (!on_) return;
  gOwner = nullptr;
  // Nothing may outlive the session: the block goes back to its real use now
  if (gArena.live()) Serial.printf("[tls] BUG: %d blocks outlived the session\n", gArena.live());
}
