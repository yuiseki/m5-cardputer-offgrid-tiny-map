// Unit tests for `src/ex_cmd.cpp`.
#include "../src/ex_cmd.h"

#include <stdio.h>
#include <string.h>

static int checks = 0, fails = 0;
static void ok(const char *what, bool cond) {
  checks++;
  if (!cond) { fails++; printf("  FAIL %s\n", what); }
}

int main() {
  ok("null -> Empty", parseExCmd(nullptr) == ExCmd::Empty);
  ok("empty -> Empty", parseExCmd("") == ExCmd::Empty);
  ok("spaces -> Empty", parseExCmd("   ") == ExCmd::Empty);

  ok("maps", parseExCmd("maps") == ExCmd::Maps);
  ok("leading spaces maps", parseExCmd("  maps") == ExCmd::Maps);
  ok("maps-reset", parseExCmd("maps-reset") == ExCmd::MapsReset);
  ok("wifi", parseExCmd("wifi") == ExCmd::Wifi);
  ok("wigle", parseExCmd("wigle") == ExCmd::Wigle);
  ok("gpx", parseExCmd("gpx") == ExCmd::Gpx);
  ok("log", parseExCmd("log") == ExCmd::Log);
  ok("ss", parseExCmd("ss") == ExCmd::Ss);
  ok("vmap", parseExCmd("vmap") == ExCmd::Vmap);
  ok("intro", parseExCmd("intro") == ExCmd::Intro);
  ok("vtclear", parseExCmd("vtclear") == ExCmd::VtClear);

  const char *trimmed = nullptr;
  ok("gps", parseExCmd("gps") == ExCmd::Gps);
  ok("gps with arguments", parseExCmd(" gps fake 1 2", &trimmed) == ExCmd::Gps && !strcmp(trimmed, "gps fake 1 2"));
  ok("lang, tz", parseExCmd("lang ja") == ExCmd::Lang && parseExCmd("tz") == ExCmd::Tz && parseExCmd("tzx") == ExCmd::Unknown);
  ok("style", parseExCmd("style dark") == ExCmd::Style && parseExCmd("style") == ExCmd::Style && parseExCmd("styles") == ExCmd::Unknown);
  ok("gpsx is unknown", parseExCmd("gpsx") == ExCmd::Unknown);
  ok("unknown cmd", parseExCmd("  foobar", &trimmed) == ExCmd::Unknown);
  ok("trimmed output", trimmed != nullptr && strcmp(trimmed, "foobar") == 0);
  ok("trailing space is unknown", parseExCmd("maps ") == ExCmd::Unknown);
  ok("prefix is unknown", parseExCmd("map") == ExCmd::Unknown);

  printf(fails ? "FAIL %d checks, %d failures\n" : "PASS  %d checks, 0 failures\n", checks, fails);
  return fails ? 1 : 0;
}
