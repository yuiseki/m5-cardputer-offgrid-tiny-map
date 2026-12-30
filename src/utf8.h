// Cutting UTF-8 text to fit a buffer. **No Arduino dependency.**
#pragma once

#include <stddef.h>
#include <string.h>

// Drops an incomplete character from the end of `s`. Text is cut at a byte count
// to fit a buffer or a record, and a Japanese character is three bytes, so the
// cut usually lands inside one and leaves a broken glyph on the screen.
inline void utf8TrimTail(char *s) {
  const size_t n = strlen(s);
  size_t i = n;
  while (i > 0 && n - i < 3 && ((unsigned char)s[i - 1] & 0xC0) == 0x80) i--;   // back over continuation bytes
  if (i == 0) return;                                     // only continuation bytes: not UTF-8, leave it
  const unsigned char lead = (unsigned char)s[i - 1];
  const size_t want = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
  if (want > 1 && n - (i - 1) < want) s[i - 1] = 0;
}
