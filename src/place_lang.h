// The language of the place names, and the clock's offset. **No Arduino dependency.**
#pragma once

#include <stddef.h>

namespace vtile { struct Tags; }

// "en", "ja", "de"...: two or three lower case letters
bool langOk(const char *s);

// The name of a place in `lang`. Falls back to whatever is likeliest to be readable:
// for Japanese the local name, for the others a name in Latin letters
bool placeName(const vtile::Tags &tags, const char *lang, char *out, size_t cap);

// Replaces accented Latin letters by plain ones, in place ("São Paulo" -> "Sao Paulo").
// The font on the device is Japanese and has no glyphs for them. Other scripts are kept
void foldLatin(char *utf8);

// "+9", "-3:30", "0" or "+5:45" -> minutes east of UTC. false: not an offset
bool tzParse(const char *s, int *minutes);
// The TZ variable for that offset (POSIX counts the other way round: UTC-9:00 is +9)
void tzPosix(int minutes, char *out, size_t cap);
