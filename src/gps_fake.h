// The simulated position behind `:gps fake`, for demos, screenshots, and trying
// the map indoors. Pure parsing, so it is tested without a board.
//
//   gps fake                      the centre of the map
//   gps fake tokyo-tower          a named place
//   gps fake 48.8584 2.2945       any coordinates (a comma works too)
//   gps fake 6                    the centre, with NMEA fix quality 6
#pragma once

struct GpsFake {
  bool hasPos;       // false: use the centre of the map
  double lat, lon;
  int quality;       // NMEA fix quality, 1 to 8
};

// `arg` is what follows `gps fake`. false: not understood, *out is untouched
bool gpsFakeParse(const char *arg, GpsFake *out);
