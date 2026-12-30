// Memory for a TLS session on a board that does not have it.
//
// mbedTLS takes some 45 KB: two record buffers of 16.7 KB, its state, and the
// handshake. The heap has about 25 KB left. Measured 2026-12-30: with one of the
// two buffers on the heap 1 KB was left, Wi-Fi could no longer receive, and every
// download died after its first 16 KB record.
//
// So the caller names a block that is idle for the length of the session, and
// everything mbedTLS allocates comes out of that. For map tiles it is the frame
// being drawn (64 KB): tiles are downloaded first and drawn afterwards.
//
// **Declare it before the client**, so the session is freed first.
#pragma once

#include <stddef.h>

struct TlsRoom {
  TlsRoom(void *mem, size_t bytes);        // mem == nullptr: use the heap as usual
  ~TlsRoom();
  TlsRoom(const TlsRoom &) = delete;
  TlsRoom &operator=(const TlsRoom &) = delete;

 private:
  bool on_ = false;
};
