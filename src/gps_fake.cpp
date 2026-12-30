#include "gps_fake.h"

#include <stdlib.h>
#include <string.h>

static const struct { const char *name; double lat, lon; } PLACES[] = {
  {"tokyo-station", 35.68124, 139.76713},
  {"tokyo-tower",   35.65858, 139.74543},
  {"haneda",        35.54940, 139.77980},
};

static const char *skipSpaces(const char *s) { while (*s == ' ') s++; return s; }

bool gpsFakeParse(const char *arg, GpsFake *out) {
  const char *s = skipSpaces(arg);
  if (!*s) { *out = {false, 0, 0, 1}; return true; }

  for (const auto &p : PLACES) {
    const size_t n = strlen(p.name);
    if (!strncmp(s, p.name, n) && !*skipSpaces(s + n)) { *out = {true, p.lat, p.lon, 1}; return true; }
  }

  // One digit is a fix quality
  if (*s >= '1' && *s <= '8' && !*skipSpaces(s + 1)) { *out = {false, 0, 0, *s - '0'}; return true; }

  char *end;
  const double lat = strtod(s, &end);
  if (end == s || (*end != ' ' && *end != ',')) return false;
  s = skipSpaces(end);
  if (*s == ',') s++;
  const double lon = strtod(s, &end);
  if (end == s || *skipSpaces(end)) return false;
  // Written so that NaN fails as well. The map itself ends at 85.05
  if (!(lat >= -85 && lat <= 85 && lon >= -180 && lon <= 180)) return false;
  *out = {true, lat, lon, 1};
  return true;
}
