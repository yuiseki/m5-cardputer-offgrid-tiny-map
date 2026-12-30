// `src/gps_fake.cpp`: what `gps fake` accepts.
#include "support/check.h"
#include "../src/gps_fake.h"

#include <math.h>

static bool at(const char *arg, double lat, double lon) {
  GpsFake f = {};
  return gpsFakeParse(arg, &f) && f.hasPos && f.quality == 1 &&
         fabs(f.lat - lat) < 1e-6 && fabs(f.lon - lon) < 1e-6;
}
static int centre(const char *arg) {       // the quality, or 0 when it is not "the centre"
  GpsFake f = {};
  return gpsFakeParse(arg, &f) && !f.hasPos ? f.quality : 0;
}

int main() {
  chk::watchdog(30);
  SECTION("the centre of the map");
  EQ(centre(""), 1); EQ(centre("   "), 1); EQ(centre("6"), 6); EQ(centre(" 6 "), 6);
  SECTION("places");
  OK(at("tokyo-station", 35.68124, 139.76713));
  OK(at("tokyo-tower", 35.65858, 139.74543));
  OK(at(" haneda ", 35.54940, 139.77980));
  SECTION("coordinates");
  OK(at("48.8584 2.2945", 48.8584, 2.2945)); OK(at("48.8584,2.2945", 48.8584, 2.2945));
  OK(at("-33.8568, 151.2153", -33.8568, 151.2153)); OK(at("0 0", 0, 0));
  OK(at("85 -180", 85, -180));
  SECTION("refused, and nothing is changed");
  for (const char *bad : {"tokyo", "tokyo-tower2", "9", "0", "-1", "6.5", "86 0", "0 181", "nan 0", "0 inf",
                          "35.6 139.7 1", "35.6,", "35.6 x", ",", "1e999 0"}) {
    GpsFake f = {true, 1, 2, 3};
    OK(!gpsFakeParse(bad, &f)); OK(f.hasPos && f.lat == 1 && f.lon == 2 && f.quality == 3);
  }
  return chk::done();
}
