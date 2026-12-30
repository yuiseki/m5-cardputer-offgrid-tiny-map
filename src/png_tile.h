// PNG decoder for map tiles. **No Arduino dependency, and allocates nothing.**
//
// M5GFX's decoder asks the heap for one block of over 43 KB (a 32 KB window plus
// its state). With Wi-Fi up the largest block on the board is about 31 KB, so
// tiles were downloaded, failed to decode, were thrown away as corrupt and were
// downloaded again. This one runs in the window the vector map already reserves.
//
// Covers what tile servers send: up to 256 px wide, every colour type, bit depth
// up to 8, not interlaced. Anything else returns Unsupported.
#pragma once

#include <stdint.h>

#include "inflate.h"

namespace png {

static const int MAX_W = 256;

enum class Result { Ok, Unsupported, Corrupt };

// One finished row, top to bottom, as w * 4 bytes of RGBA
typedef void (*RowFn)(int y, const uint8_t *rgba, int w, void *ctx);

// `window` is 32768 bytes. Rows drawn before an error stay drawn. Uses about
// 6 KB of stack; static buffers would take the memory from Wi-Fi for good.
Result decode(inf::Input &in, uint8_t *window, RowFn row, void *ctx);

}  // namespace png
