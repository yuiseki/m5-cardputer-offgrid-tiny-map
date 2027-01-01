#include "ex_cmd.h"

#include <string.h>

ExCmd parseExCmd(const char *raw, const char **trimmedOut) {
  const char *s = raw ? raw : "";
  while (*s == ' ') s++;
  if (trimmedOut) *trimmedOut = s;

  if (!*s) return ExCmd::Empty;
  if (!strcmp(s, "maps"))       return ExCmd::Maps;
  if (!strcmp(s, "maps-reset")) return ExCmd::MapsReset;
  if (!strcmp(s, "wifi"))       return ExCmd::Wifi;
  if (!strcmp(s, "wigle"))      return ExCmd::Wigle;
  if (!strcmp(s, "gpx"))        return ExCmd::Gpx;
  if (!strcmp(s, "log"))        return ExCmd::Log;
  if (!strcmp(s, "ss"))         return ExCmd::Ss;
  if (!strcmp(s, "vmap"))       return ExCmd::Vmap;
  if (!strcmp(s, "intro"))      return ExCmd::Intro;
  if (!strcmp(s, "vtclear"))    return ExCmd::VtClear;
  if (!strcmp(s, "gps") || !strncmp(s, "gps ", 4)) return ExCmd::Gps;
  if (!strcmp(s, "lang") || !strncmp(s, "lang ", 5)) return ExCmd::Lang;
  if (!strcmp(s, "tz") || !strncmp(s, "tz ", 3)) return ExCmd::Tz;
  if (!strcmp(s, "style") || !strncmp(s, "style ", 6)) return ExCmd::Style;
  return ExCmd::Unknown;
}
