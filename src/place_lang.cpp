#include "place_lang.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "utf8.h"
#include "vtile.h"

bool langOk(const char *s) {
  const size_t n = strlen(s);
  if (n < 2 || n > 3) return false;
  for (size_t i = 0; i < n; i++) if (s[i] < 'a' || s[i] > 'z') return false;
  return true;
}

bool placeName(const vtile::Tags &tags, const char *lang, char *out, size_t cap) {
  char key[12];
  snprintf(key, sizeof(key), "name:%.3s", lang);
  const bool ja = !strcmp(lang, "ja");
  const bool got = tags.str(key, out, cap) || (ja && tags.str("name", out, cap)) || tags.str("name:latin", out, cap) ||
                   tags.str("name:en", out, cap) || tags.str("name", out, cap);
  if (!got) return false;
  utf8TrimTail(out);
  foldLatin(out);
  return out[0] != 0;
}

// The plain letter for U+00C0..U+017F, and for U+1E00..U+1EFF (Vietnamese, among others)
static const char LATIN[] =
    "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlL"
    "lLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
static const char LATIN_MORE[] =
    "AaBbBbBbCcDdDdDdDdDdEeEeEeEeEeFfGgHhHhHhHhHhIiIiKkKkKkLlLlLlLlMm"
    "MmMmNnNnNnNnOoOoOoOoPpPpRrRrRrRrSsSsSsSsSsTtTtTtTtUuUuUuUuUuVvVv"
    "WwWwWwWwWwXxXxYyZzZzZzhtwyas--S-AaAaAaAaAaAaAaAaAaAaAaAaEeEeEeEe"
    "EeEeEeEeIiIiOoOoOoOoOoOoOoOoOoOoOoOoUuUuUuUuUuUuUuYyYyYyYy------";

void foldLatin(char *utf8) {
  const uint8_t *s = (const uint8_t *)utf8;
  char *d = utf8;
  while (*s) {
    if (s[0] >= 0xC3 && s[0] <= 0xCD && (s[1] & 0xC0) == 0x80) {
      const unsigned cp = (s[0] & 0x1Fu) << 6 | (s[1] & 0x3Fu);
      if (cp < 0x180) { *d++ = LATIN[cp - 0xC0]; s += 2; continue; }
      if (cp >= 0x300 && cp < 0x370) { s += 2; continue; }               // an accent on its own
      if (cp >= 0x2B9 && cp <= 0x2BF) { *d++ = '\''; s += 2; continue; }  // Hawai\u02BBi
      if (cp >= 0x218 && cp <= 0x21B) { *d++ = "SsTt"[cp - 0x218]; s += 2; continue; }   // Romanian
      if (cp == 0x1A0 || cp == 0x1A1) { *d++ = cp & 1 ? 'o' : 'O'; s += 2; continue; }
      if (cp == 0x1AF || cp == 0x1B0) { *d++ = cp & 1 ? 'U' : 'u'; s += 2; continue; }
    }
    if (s[0] == 0xE1 && s[1] >= 0xB8 && s[1] <= 0xBB && (s[2] & 0xC0) == 0x80) {
      *d++ = LATIN_MORE[(s[1] - 0xB8u) << 6 | (s[2] & 0x3Fu)]; s += 3; continue;
    }
    *d++ = (char)*s++;
  }
  *d = 0;
}

bool tzParse(const char *s, int *minutes) {
  while (*s == ' ') s++;
  int sign = 1;
  if (*s == '+' || *s == '-') sign = *s++ == '-' ? -1 : 1;
  if (*s < '0' || *s > '9') return false;
  int h = 0, m = 0, n = 0;
  for (; *s >= '0' && *s <= '9' && n < 3; s++, n++) h = h * 10 + (*s - '0');
  if (*s == ':') {
    if (s[1] < '0' || s[1] > '5' || s[2] < '0' || s[2] > '9') return false;
    m = (s[1] - '0') * 10 + (s[2] - '0'); s += 3;
  }
  while (*s == ' ') s++;
  const int total = sign * (h * 60 + m);
  if (*s || total < -12 * 60 || total > 14 * 60) return false;
  *minutes = total;
  return true;
}

void tzPosix(int minutes, char *out, size_t cap) {
  const int a = abs(minutes);
  snprintf(out, cap, "UTC%c%d:%02d", minutes > 0 ? '-' : '+', a / 60, a % 60);
}
