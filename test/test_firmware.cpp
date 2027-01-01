// The firmware as its user meets it: boot it, press keys, look at the screen.
//
// Nothing here knows how main.cpp is put together beyond what a scenario needs;
// see support/device.h for how it runs on the host and test/fakes for the board.
#include "support/device.h"
#include "support/places.h"

using namespace dev;

// Empties the tile cache but keeps /tiles itself, which boot creates.
static void wipeTiles() {
  auto &n = fake::card.nodes;
  for (auto it = n.begin(); it != n.end();) it = it->first.compare(0, 7, "/tiles/") ? std::next(it) : n.erase(it);
}

// ---- Boot ------------------------------------------------------------------
static void bootFresh() {
  boot(true, false);
  OK(sdReady); OK(!netReady);
  EQS(fake::card.get("/maps.txt"), MAPS_TXT_TEMPLATE);        // a starting point to edit
  EQ(mapN, MAP_DEFAULT_N);
  // ODbL attribution is on the splash, before anything else can fail.
  OK(contains(M5.Display.printed, "(c) OpenStreetMap contributors"));
  OK(contains(M5.Display.printed, "openstreetmap.org/copyright"));
  EQ(uiMode, UI_WIFI_LIST);                                    // nothing configured: open the setup screen
  tick(3);
  OK(onScreen("(no networks)"));
  type("`");
  EQ(uiMode, UI_MAP);
}
static void bootNoCard() {
  boot(false, false);
  OK(!sdReady); EQ(tileBufSize, 128 * 1024);
  EQ(srcUsable(srcActive), true);                              // never leaves an https source selected without SD
  OK(!mapSrc[srcActive].tls);
  type("`");
  OK(onScreen("No Wi-Fi connection")); OK(onScreen("type  :wifi  to connect"));
  OK(onScreen("!sd"));
}
static void bootCount() {
  fake::nvs["mapadv"]["boots"] = "41";
  boot();
  EQ(gBootCount, 42);
  EQS(fake::nvs["mapadv"]["boots"], "42");
}
static void bootKeepsUserMaps() {
  fake::card.put("/maps.txt", "# mine\nhttp://a.example/{z}/{x}/{y}.png\n# maps-version: 2\n");
  boot();
  EQ(mapN, 1);
  EQS(fake::card.get("/maps.txt"), "# mine\nhttp://a.example/{z}/{x}/{y}.png\n# maps-version: 2\n");
}

// ---- First-run Wi-Fi setup ---------------------------------------------------
static void onboardingFlow() {
  online();
  fake::aps.push_back({"cafe", "", "AA:BB:CC:00:00:02", -70});
  fake::aps.push_back({"home", "secret pass", "AA:BB:CC:00:00:03", -80});   // second AP, same network
  fake::aps.push_back({"", "x", "AA:BB:CC:00:00:04", -60});                 // hidden
  boot(true, false);
  EQ(uiMode, UI_WIFI_LIST);
  EQ(scanN, 2);                                                // duplicates and hidden ones are not listed
  settle();
  enter();
  EQ(uiMode, UI_WIFI_PASS);
  type("wrong"); enter();
  EQ(uiMode, UI_WIFI_PASS); OK(!netReady);                     // stays, so it can be corrected
  for (int i = 0; i < 5; i++) del();
  type("secret pass");
  OK(onScreen("secret pass_"));
  enter();
  OK(netReady);
  EQ(uiMode, UI_ABOUT);                                        // attribution before the first map
  OK(onScreen("(c) OpenStreetMap contributors")); OK(onScreen("ODbL 1.0"));
  type("x");
  EQ(uiMode, UI_MAP);
  EQ(wifiCount(), 1);
  ex("wifi");
  OK(onScreen("*home") || onScreen("~home") || onScreen(">home"));
}
static void wifiNavigation() {
  boot();
  fake::aps.push_back({"second", "p", "AA:BB:CC:00:00:02", -70});
  ex("wifi");
  EQ(scanSel, 0); type("k"); EQ(scanSel, 0);
  type("j"); EQ(scanSel, 1); type("j"); EQ(scanSel, 1); type(";"); EQ(scanSel, 0); type("."); EQ(scanSel, 1);
  enter(); EQ(uiMode, UI_WIFI_PASS);
  del(); EQ(uiMode, UI_WIFI_LIST);                             // del on an empty field goes back
  fake::aps.resize(1); type("r");
  EQ(scanN, 1); EQ(scanSel, 0);                                // the cursor follows a shrinking list
  del(); EQ(uiMode, UI_MAP);
}
static void passwordsStayPrivate() {
  boot();
  OK(!contains(cmd("wifi list"), "secret pass"));
  OK(!contains(cmd("wifi add other\thunter22"), "hunter22"));
  EQ(wifiCount(), 2);
  ex("wifi");
  OK(!contains(cmd("key hunter22"), "hunter22"));
  OK(!contains(cmd("wifi"), "hunter22"));
}

// ---- Drawing raster tiles -----------------------------------------------------
static void rasterCache() {
  boot(); tick(1);
  OK(lastDrawn > 0); EQ(lastFailed, 0); EQ(lastFromNet, lastDrawn);
  EQS(fake::requests[0].userAgent, "CardputerMaps/" APP_VER_STR " (+https://github.com/yuiseki/m5-cardputer-offgrid-tiny-map)");
  OK(fake::requests[0].tls);
  const size_t asked = fake::requests.size();
  type("r");
  EQ(fake::requests.size(), asked);                            // the second look costs no network
  EQ(lastFromSd, lastDrawn); EQ(lastFromNet, 0);
  OK(!fake::card.has("/tiles/.part.png"));
  EQ(gScreen.asleep, false);
  OK(onScreen("z0 ")); OK(onScreen("BAT 80%"));
}
// Every source this firmware ships with must be drawable at every zoom. Tokyo,
// because its tile numbers are long.
static void everyBuiltInSourceDraws() {
  boot();
  EQ(mapN, MAP_DEFAULT_N);
  for (int s = 0; s < mapN; s++) {
    cmd("maps use " + std::to_string(s));
    for (int z = 0; z <= ZMAX; z++) {
      zoom = z;
      cmd("center 35.68123 139.76712");
      if (lastFailed || !lastDrawn) printf("  source %d z%d %s: drawn=%d failed=%d\n", s, z, mapSrc[s].url, lastDrawn, lastFailed);
      OK(lastFailed == 0 && lastDrawn > 0);
      const size_t asked = fake::requests.size();
      type("r");
      EQ(fake::requests.size(), asked);                        // and what was fetched is found again
    }
  }
}
static void tilePlacement() {
  boot();
  zoom = 3; cmd("center 0 0");
  // The four tiles around the centre meet in the middle of the map area. Red marks a corner
  const int cx = 120, cy = mapTop() + mapH() / 2;
  EQ(frame.at(cx, cy), 0xF800);
  for (auto at : {std::make_pair(cx - 1, cy), std::make_pair(cx, cy - 1), std::make_pair(cx + 1, cy), std::make_pair(cx, cy + 1)})
    EQ(frame.at(at.first, at.second), 0x07E0);
}
static void datelineWraps() {
  boot();
  zoom = 4; cmd("center 10 179.99");
  EQ(lastFailed, 0); OK(lastDrawn >= 2);
  bool west = false, east = false;
  for (auto &r : fake::requests) { west |= contains(r.url, "/4/0/"); east |= contains(r.url, "/4/15/"); }
  OK(west); OK(east);
  for (auto &r : fake::requests) OK(!contains(r.url, "/16/") && !contains(r.url, "/-"));
}
static void badRepliesAreNotCached() {
  static int kind;
  for (kind = 0; kind < 5; kind++) {
    scenario("  bad reply", [] {
      boot();
      wipeTiles();
      fake::web = [](const std::string &) -> fake::Reply {
        switch (kind) {
          case 0: return {404, "no"};
          case 1: return {200, "<html>captive portal</html>" + std::string(200, ' ')};
          case 2: return {200, PNG.substr(0, 150), (int)PNG.size()};          // cut off midway
          case 3: return {200, ""};
          default: return {200, PNG.substr(0, 60)};                            // too small to be a tile
        }
      };
      dirty = true; settle();
      OK(lastFailed > 0); EQ(lastDrawn, 0);
      EQ(pngFiles(), 0);
      OK(onScreen("Cannot fetch tiles"));
      online(); type("r");                                     // and it recovers by itself
      EQ(lastFailed, 0); OK(lastDrawn > 0);
    });
  }
  OK(true);
}
static void cardFullWhileFetching() {
  boot();
  wipeTiles(); fake::card.spaceLeft = 100;
  dirty = true; settle();
  OK(lastFailed > 0);
  EQ(pngFiles(), 0);
  fake::card.spaceLeft = -1; type("r");
  EQ(lastFailed, 0);
}
static void renameUnavailable() {
  boot();
  wipeTiles(); fake::card.renameFails = true;
  dirty = true; settle();
  EQ(lastFailed, 0); OK(lastDrawn > 0);                        // falls back to copying
  OK(!fake::card.has("/tiles/.part.png"));
}
static void corruptCacheHeals() {
  boot(); settle();
  for (auto &n : fake::card.nodes) if (contains(n.first, ".png")) n.second->data.resize(5000);
  fake::web = nullptr; type("r");
  OK(lastFailed > 0); EQ(pngFiles(), 0);                       // what will not decode is thrown away
  online(); type("r");
  EQ(lastFailed, 0);
}
// A size only M5GFX can draw, on a board without the memory for it. The file is
// good, so it stays: throwing it away meant a download on every redraw.
static void undecodableTileIsKept() {
  boot(); wipeTiles(); fake::pngDecodes = false;
  fake::web = [](const std::string &) { return fake::Reply{200, mk::png(512, 512)}; };
  dirty = true; settle(); OK(lastFailed > 0); OK(pngFiles() > 0);
  const size_t asked = fake::requests.size();
  type("r"); EQ(fake::requests.size(), asked);
  fake::pngDecodes = true; type("r"); EQ(lastFailed, 0);       // M5GFX draws it when it can
}
static void noCardViaRam() {
  boot(false); tick(1);
  OK(lastDrawn > 0); EQ(lastFromNet, lastDrawn);
  fake::web = [](const std::string &) { return fake::Reply{200, PNG + std::string(200000, 'x')}; };
  type("r");
  EQ(lastDrawn, 0);
  OK(onScreen("Tile too large for RAM"));
}

// ---- Keys --------------------------------------------------------------------
static void panAndZoom() {
  boot(); zoom = 5; cmd("center 35 139");
  const int32_t x = wx18, y = wy18, d = 48 << (18 - 5);
  type("l"); EQ(wx18, x + d); type("h"); EQ(wx18, x);
  type("l"); type(","); EQ(wx18, x);
  type("j"); EQ(wy18, y + d); type("k"); EQ(wy18, y);
  type("."); EQ(wy18, y + d); type(";"); EQ(wy18, y);
  for (char c : std::string("wasd")) type(std::string(1, c));  // deliberately unbound
  EQ(wx18, x); EQ(wy18, y); EQ(zoom, 5);
  type("="); EQ(zoom, 6); type("-"); EQ(zoom, 5); type("zo"); EQ(zoom, 6); type("zc"); EQ(zoom, 5);
  EQ(wx18, x); EQ(wy18, y);                                    // zooming never moves the centre
  for (int i = 0; i < 30; i++) type("=");
  EQ(zoom, 18);
  for (int i = 0; i < 30; i++) type("-");
  EQ(zoom, 0);
}
static void prefixKeys() {
  boot(); zoom = 5; cmd("center 35 139");
  const int32_t x = wx18;
  type("zl"); EQ(wx18, x);                                     // unknown pair is dropped, not reinterpreted
  type("z"); fake::nowMs += 2500; type("l"); OK(wx18 != x);    // a stale prefix expires
  type("zi"); OK(!showInfo); EQ(mapH(), 135); OK(!onScreen("z5"));
  type("zi"); OK(showInfo); OK(onScreen("z5"));
}
static void gotoPosition() {
  boot(); zoom = 10; cmd("center 0 0");
  const int32_t x = wx18;
  type("zz"); EQ(wx18, x);                                     // nowhere to go: stays put
  wgValid = true; wgLat = 34; wgLon = 135; type("gg");
  double la, lo; geoWorldToLatLon(wx18, wy18, 18, &la, &lo);
  OK(fabs(la - 34) < 1e-4 && fabs(lo - 135) < 1e-4);
  gpsValid = true; gpsLat = 43; gpsLon = 141; type("zz");      // GPS outranks WiGLE
  geoWorldToLatLon(wx18, wy18, 18, &la, &lo);
  OK(fabs(la - 43) < 1e-4 && fabs(lo - 141) < 1e-4);
}
static void screenBlanking() {
  boot(); settle();
  const int bright = fake::brightness;
  type("`"); OK(gScreen.asleep); EQ(fake::brightness, 0);
  const int32_t x = wx18; const int pushes = fake::pushes;
  cmd("center 10 10");
  EQ(fake::pushes, pushes);                                    // nothing is drawn into a dark panel
  const int32_t x2 = wx18; OK(x2 != x);
  type("l"); OK(!gScreen.asleep); EQ(fake::brightness, bright);
  EQ(wx18, x2);                                                // the waking key does nothing else
  OK(fake::pushes > pushes);
  type("l"); OK(wx18 != x2);
  fake::nowMs += SCREEN_SLEEP_MS + 1; tick(2); OK(gScreen.asleep);
  // The same policy over serial.
  cmd("key l"); OK(!gScreen.asleep);
  cmd("key `"); OK(gScreen.asleep);
}
static void escInsideScreensGoesBack() {
  boot(); ex("maps"); EQ(uiMode, UI_MAPS);
  type("`"); EQ(uiMode, UI_MAP); OK(!gScreen.asleep);
}
static void commandLine() {
  boot(); settle();
  type(":"); OK(cmdMode); type("abc"); OK(onScreen(":abc_"));
  del(); OK(onScreen(":ab_"));
  del(); del(); OK(cmdMode); del(); OK(!cmdMode);
  ex("nonsense"); OK(onScreen("E492: not a command: nonsense"));
  fake::nowMs += 4100; tick(3); OK(!onScreen("E492"));
  type(":" + std::string(200, 'x')); EQ(strlen(exBuf), sizeof(exBuf) - 1);
  enter(); OK(onScreen("E492"));
  ex("intro"); OK(onScreen("App: Apache-2.0"));
}

// ---- Choosing a source --------------------------------------------------------
static void mapsScreen() {
  boot(); ex("maps");
  OK(onScreen("tile.openstreetmap.org")); OK(onScreen("> (no name)"));
  for (int i = 0; i < 40; i++) type("j");
  EQ(mapsSel, mapN - 1); OK(onScreen("osm-carto"));            // scrolled to the last row
  enter();
  EQ(srcActive, mapN - 1); OK(onScreen("maps: osm-carto"));
  EQS(fake::nvs["maps"]["sel"], mapSrc[mapN - 1].url);
  ex("maps"); for (int i = 0; i < 40; i++) type("k");
  EQ(mapsSel, 0); OK(onScreen("tile.openstreetmap.org"));
}
static void selectionSurvivesReordering() {
  fake::nvs["maps"]["sel"] = "http://b.example/{z}/{x}/{y}.png";
  fake::card.put("/maps.txt", "http://a.example/{z}/{x}/{y}.png\nhttp://b.example/{z}/{x}/{y}.png\n# maps-version: 9\n");
  boot();
  EQ(srcActive, 1);
}
// Editing the card's list down and pressing `r` must not leave the selection
// pointing past the end of it.
static void reloadShorterList() {
  boot(); cmd("maps use 12"); ex("maps"); EQ(mapsSel, 12);
  fake::card.put("/maps.txt", "http://a.example/{z}/{x}/{y}.png\n# maps-version: 9\n");
  type("r");
  EQ(mapN, 1); OK(srcActive < mapN); OK(mapsSel < mapN);
  enter(); OK(srcActive < mapN);
}
static void mapsOverSerial() {
  boot();
  OK(contains(cmd("maps use 99"), "out of range")); OK(contains(cmd("maps use -1"), "out of range"));
  OK(contains(cmd("maps"), "n=13")); OK(contains(cmd("maps reset"), "bak=1"));
  OK(fake::card.has("/maps.bak.txt"));
}

// ---- GPS -----------------------------------------------------------------------
static void feedGps(const std::string &s) { for (char c : s + "\r\n") fake::gpsRx.push_back((uint8_t)c); tick(2); }
static void gpsDetected() {
  fake::gpsBaud = 38400;
  for (char c : gga(35, 139, 0) + "\r\n") fake::gpsRx.push_back((uint8_t)c);
  boot(); EQ(gpsBaud, 38400); settle();
  OK(onScreen("gps --"));
  feedGps(gga(35.6812, 139.7671, 1, 9)); settle();
  OK(gpsValid); OK(onScreen("gps 35.68120,139.76710  @9"));
  feedGps(gga(35.6812, 139.7671, 6, 4)); settle(); OK(onScreen("!4"));   // dead reckoning is marked
  // Noise longer than any sentence is dropped, and the next line is still read.
  feedGps(std::string(500, 'x'));
  feedGps(gga(-33.8688, -70.5, 1, 7)); settle();
  OK(fabs(gpsLat + 33.8688) < 1e-4 && fabs(gpsLon + 70.5) < 1e-4);
  fake::nowMs += 11000; tick(2); EQ(gpsFixQ, 0);               // a fix goes stale after 10 s
}
static void gpsAbsent() { boot(); EQ(gpsBaud, 0); EQ(topBarH(), 0); }
static void clockFromGps() {
  boot(); OK(!timeIsValid()); ex("tz +9"); OK(onScreen("tz UTC+9:00"));
  cmd("gps feed " + nmea("GNRMC,234420.00,A,3539.0,N,13945.0,E,0.1,,010826,,,A"));
  EQ(fake::unixNow(), 1785627860); OK(timeIsValid());
  type("r"); OK(onScreen("08:44"));                            // in the chosen zone
  cmd("gps feed " + nmea("GNRMC,111111.00,A,3539.0,N,13945.0,E,0.1,,010130,,,A"));
  EQ(fake::unixNow(), 1785627860);                             // a clock that is already set is left alone
}
// Off the grid there is no NTP, and the clock must read the same as it does at home.
static void clockFromGpsWithoutWifi() {
  boot(true, false); type("`");
  cmd("gps feed " + nmea("GNRMC,234420.00,A,3539.0,N,13945.0,E,0.1,,010826,,,A"));
  type("r"); OK(onScreen("23:44 UTC"));                        // nobody has said where we are
  ex("tz -3:30"); OK(onScreen("20:14")); OK(!onScreen("20:14 UTC"));
  ex("tz soon"); OK(onScreen("tz: hours from UTC")); type("r"); OK(onScreen("20:14"));
  gTzMin = 0; localeLoad(); EQ(gTzMin, -210);                  // kept over a restart
}
static void fakeGpsIgnoresRealOne() {
  boot(); cmd("center 10 20"); cmd("gps fake 6"); EQ(gpsFixQ, 6);
  cmd("gps feed " + gga(35, 139)); OK(fabs(gpsLat - 10) < 1e-3);
  cmd("gps real"); OK(!gpsValid);
}
// Typed on the device, with no receiver attached.
static void fakeGpsFromTheKeyboard() {
  boot(); settle(); EQ(topBarH(), 0);
  ex("gps fake tokyo-tower"); OK(gpsValid); OK(topBarH() > 0);
  OK(onScreen("sim 35.65858,139.74543"));                      // never shown as a real fix
  OK(!onScreen("gps 35.65858"));
  type("gg"); double lat, lon; worldToLatLon(wx18, wy18, ZREF, &lat, &lon);
  OK(fabs(lat - 35.65858) < 1e-4 && fabs(lon - 139.74543) < 1e-4);
  ex("gps fake 48.8584 2.2945"); OK(fabs(gpsLat - 48.8584) < 1e-9 && fabs(gpsLon - 2.2945) < 1e-9);
  ex("gps fake nowhere"); OK(onScreen("gps fake: place or lat lon")); OK(fabs(gpsLat - 48.8584) < 1e-9);
  ex("gps real"); OK(!gpsValid); EQ(topBarH(), 0);             // as if it had never been used
  ex("gps"); OK(onScreen("gps fake"));
}
// A track is a record of where the device went.
static void fakeGpsIsNotLogged() {
  boot(); fake::setUnix(1785627860); ex("log"); ex("gps fake haneda"); tick(5);
  cmd("gps feed " + gga(35.0, 139.0)); EQ(trackCount, 0);
}

// ---- Track log -------------------------------------------------------------------
static void trackToGpxFile() {
  boot(); fake::setUnix(1785627860); ex("log");
  OK(trackLogging); OK(onScreen("log -> /tracks/1785627860.csv"));
  cmd("gps feed " + gga(35.0, 139.0)); cmd("gps feed " + gga(35.0, 139.0));   // standing still
  cmd("gps feed " + gga(35.001, 139.0)); cmd("gps feed " + gga(35.002, 139.0));
  EQ(trackCount, 3);
  // Whatever is recorded is on the card already, not only after a clean stop.
  const std::string csv = fake::card.get("/tracks/1785627860.csv");
  EQ(std::count(csv.begin(), csv.end(), '\n'), 4);
  fake::nowMs += 5000; settle(); OK(onScreen("REC3"));
  ex("gpx"); OK(onScreen("gpx: 3 pts written")); OK(!trackLogging);
  const std::string gpx = fake::card.get("/tracks/1785627860.gpx");
  OK(contains(gpx, "<trkpt lat=\"35.000000\" lon=\"139.000000\">"));
  OK(contains(gpx, "<ele>35.4</ele>")); OK(contains(gpx, "<time>2026-08-01T23:44:20Z</time>"));
  OK(contains(gpx, "</gpx>"));
}
static void trackNeedsCardAndClock() {
  boot(false); ex("log"); OK(!trackLogging); OK(onScreen("log: needs SD"));
  ex("gpx"); OK(onScreen("gpx: no track yet"));
}
static void gpxSkipsTornLine() {
  // Power went out mid-line: everything before it still converts.
  fake::card.put("/tracks/t.csv", "# h\n1785627860,35.0,139.0,,1,9\n1785627870,35.1,139.0,12.5,1,9\n17856");
  boot(); OK(contains(cmd("gpx /tracks/t.csv"), "2 pts"));
}

// ---- WiGLE -----------------------------------------------------------------------
static void wigleSetup() {
  fake::card.put("/wigle.txt", "AIDname:t0ken\n");
  boot();
  fake::aps.push_back({"n1", "", "AA:BB:CC:00:00:02", -60});
  fake::web = [](const std::string &u) -> fake::Reply {
    if (!contains(u, "api.wigle.net")) return {200, PNG};
    if (contains(u, "00:01")) return {200, "{\"totalResults\":1,\"results\":[{\"trilat\":35.5,\"trilong\":139.5}]}"};
    return {200, "{\"totalResults\":0,\"results\":[]}"};
  };
}
static void wigleLocates() {
  wigleSetup();
  OK(!fake::card.has("/wigle.txt"));                           // the plaintext key does not stay on the card
  OK(!contains(cmd("wigle"), "t0ken"));
  fake::requests.clear(); ex("wigle");
  OK(wgValid); OK(fabs(wgLat - 35.5) < 1e-9); OK(onScreen("wigle: 1/2 hit (zz to go)"));
  int api = 0;
  for (auto &r : fake::requests) if (contains(r.url, "wigle.net")) { api++; EQS(r.user, "AIDname"); EQS(r.password, "t0ken"); }
  EQ(api, 2);
  fake::requests.clear(); ex("wigle");                         // misses are remembered as well as hits
  for (auto &r : fake::requests) OK(!contains(r.url, "wigle.net"));
  OK(netReady);                                                // the scan dropped Wi-Fi; it came back
}
static void wigleErrorsAreNotCached() {
  wigleSetup();
  fake::web = [](const std::string &) { return fake::Reply{429, "slow down"}; };
  ex("wigle"); OK(!wgValid); OK(onScreen("wigle: no hit (2 aps, 2 err)"));
  EQ(pngFiles("/wigle/"), 0);                                  // an error is not a "not listed"
}
// The memory of a real board: no 48 KB block was ever free, so this used to stop
// before the first lookup, every time.
static void wigleLowMemory() {
  wigleSetup(); fake::largestBlock = 18420; fake::tlsHeap = 0;
  ex("wigle"); OK(wgValid); OK(onScreen("wigle: 1/2 hit (zz to go)"));
  OK(!contains(Serial.out, "outlived"));
}
static void wigleNoKey() { boot(); ex("wigle"); OK(onScreen("wigle: no key")); }

// ---- Screenshots -------------------------------------------------------------------
static int b64v(char c) { const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; const char *p = strchr(t, c); return p && c ? (int)(p - t) : -1; }
static std::string unb64(const std::string &s) {
  std::string o; uint32_t v = 0; int n = 0;
  for (char c : s) { const int d = b64v(c); if (d < 0) continue; v = v << 6 | (uint32_t)d; n += 6; if (n >= 8) { n -= 8; o.push_back((char)(v >> n)); } }
  return o;
}
static uint32_t crc(const std::string &s) {
  uint32_t c = ~0u;
  for (char ch : s) { c ^= (uint8_t)ch; for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1; }
  return ~c;
}
static void paint() { for (int y = 0; y < 135; y++) for (int x = 0; x < 240; x++) frame.fillRect(x, y, 1, 1, (uint16_t)(x * 271 + y * 7919)); }
static void esprecShot() {
  boot(); settle(); paint();
  Serial.out.clear(); handleCommand("esprec shot");
  const std::string o = Serial.out;
  const size_t nl = o.find("\r\n"), end = o.find("ESPREC1_END");
  OK(nl != std::string::npos && end != std::string::npos);
  unsigned w, h, n, c, c2;
  EQ(sscanf(o.c_str(), "ESPREC1 w=%u h=%u fmt=rgb565be pack=spi_be enc=b64 nbytes=%u crc=0x%x", &w, &h, &n, &c), 4);
  EQ(w, 240); EQ(h, 135);
  const std::string raster = unb64(o.substr(nl + 2, end - nl - 2));
  EQ(raster.size(), n); EQ(raster.size(), 240 * 135 * 2);
  OK(memcmp(raster.data(), frame.getBuffer(), raster.size()) == 0);
  EQ(crc("w=240|h=135|fmt=rgb565be|pack=spi_be|nbytes=64800|" + raster), c);
  EQ(sscanf(o.c_str() + end, "ESPREC1_END crc=0x%x", &c2), 1); EQ(c2, c);
}
static void m5shot() {
  boot(); settle(); paint();
  Serial.out.clear(); screenSendShot(&frame, rowbuf, VW, VH);
  const std::string o = Serial.out;
  EQ(o.size(), 18 + 64800 + 4); EQS(o.substr(0, 8), "M5SHOT01"); EQ(o[12], 1);
  OK(memcmp(o.data() + 18, frame.getBuffer(), 64800) == 0);
  uint32_t c; memcpy(&c, o.data() + 18 + 64800, 4); EQ(c, crc(o.substr(18, 64800)));
}
static void bmpShot() {
  boot(); settle(); paint();
  Serial.out.clear(); handleCommand("ss");
  EQS(Serial.out, "ok ss /shots/0001.bmp\n");
  const std::string b = fake::card.get("/shots/0001.bmp");
  EQ(b.size(), 54 + 240 * 135 * 3); EQS(b.substr(0, 2), "BM");
  int bad = 0;
  for (int y = 0; y < 135; y++) for (int x = 0; x < 240; x++) {
    const uint8_t *p = (const uint8_t *)b.data() + 54 + ((134 - y) * 240 + x) * 3;
    if (M5Canvas::color565(p[2], p[1], p[0]) != frame.at(x, y)) bad++;
  }
  EQ(bad, 0);
  // Same second, different picture: the first one is not overwritten.
  fake::setUnix(1785627860); handleCommand("ss"); handleCommand("ss");
  OK(fake::card.has("/shots/1785627860.bmp")); OK(fake::card.has("/shots/1785627860_1.bmp"));
  fake::card.spaceLeft = 1000; Serial.out.clear(); handleCommand("ss");
  OK(contains(Serial.out, "failed"));
}

// ---- Vector map ----------------------------------------------------------------------
static const uint16_t WATER = vtRgb(0x9C, 0xC2, 0xE5);
static std::string worldTile() {
  mk::Layer w("water"), p("place");
  w.rect(0, 0, 2048, 4096);                                    // the western half is sea
  p.add(mk::POINT, {{{3000, 2048}}}, {{"name", mk::Layer::str("Plain")}, {"name:ja", mk::Layer::str("東京")}, {"name:en", mk::Layer::str("Tōkyō")}, {"rank", mk::Layer::integer(1)}});
  p.add(mk::POINT, {{{3010, 2050}}}, {{"name", mk::Layer::str("Hidden")}, {"rank", mk::Layer::integer(9)}});
  return mk::tile({p, w});
}
static std::string world(int maxZoom, const std::string &tile) {
  std::map<uint64_t, std::string> t;
  const std::string gz = mk::gzipStored(tile);
  uint64_t n = 0;
  for (int z = 0; z <= maxZoom; z++) for (uint64_t i = 0; i < 1ull << (2 * z); i++) t[n++] = gz;
  return mk::pmtiles(t, maxZoom, 20);
}
static void vectorDraws() {
  fake::card.put("/vtcache/3/4/4.565", std::string(176 * 176 * 2, 0));
  fake::card.put("/map.pmtiles", world(3, worldTile()));
  boot(true, false);
  OK(vectorMode);                                              // the archive on the card is enough
  EQ(fake::requests.size(), 0);
  zoom = 3; cmd("center 0 0");
  // At z3 the centre is a tile corner: land just left of it, sea just right.
  EQ(frame.at(130, 40), WATER); EQ(frame.at(100, 40), VtRender::background());
  EQ(frame.at(240 - 1, 40), WATER);
  OK(fake::card.has("/vtcache/3/4/4.r2")); EQ(fake::card.nodes["/vtcache/3/4/4.r2"]->size(), 176 * 176 * 2);
  OK(!fake::card.has("/vtcache/3/4/4.565"));                   // what an older firmware baked is replaced
  wx18 += 187 << 15; wy18 += 128 << 15; dirty = true; settle();   // bring a label into view
  OK(onScreen("Tokyo")); OK(!onScreen("東京"));                 // English unless told otherwise
  ex("lang ja"); OK(onScreen("東京")); OK(!onScreen("Tokyo"));
  ex("lang japanese"); OK(onScreen("lang: two letters")); OK(onScreen("東京"));
  ex("lang fr"); OK(onScreen("Tokyo")); ex("lang ja"); snprintf(gLang, sizeof(gLang), "en"); localeLoad(); EQS(gLang, "ja");
  OK(!onScreen("Plain")); OK(!onScreen("Hidden"));    // collides with a more important one
}
// A new device with a map on its card has no use for Wi-Fi: it opens on the map, not on the setup.
static void firstBootWithMapSkipsWifiSetup() {
  fake::card.put("/map.pmtiles", world(2, worldTile()));
  fake::aps = {{"somewhere", "pw", "AA:BB:CC:00:00:01", -50}};
  boot(true, false); settle();
  EQ(uiMode, UI_MAP); OK(vectorMode); OK(onScreen("z0 ")); OK(!onScreen("somewhere"));
  ex("wifi"); EQ(uiMode, UI_WIFI_LIST); OK(onScreen("somewhere"));   // still there when asked for
}
static void firstBootWithoutMapOffersWifi() {
  fake::aps = {{"somewhere", "pw", "AA:BB:CC:00:00:01", -50}};
  boot(true, false); settle();
  EQ(uiMode, UI_WIFI_LIST); OK(onScreen("somewhere"));
}
// An archive may stop short of z14, to fit on a small card. Closer in, its last zoom is enlarged.
static void shallowArchiveIsEnlarged() {
  fake::card.put("/map.pmtiles", world(2, worldTile()));
  boot(true, false);
  zoom = 2; cmd("center 0 0"); OK(!onScreen("map data ends"));
  for (int z : {3, 9, 14, 18}) {                               // the centre stays a corner: land left, sea right
    frame.setTextColor(TFT_BLACK);                             // as drawing a place name leaves it
    zoom = z; dirty = true; settle();
    EQ(frame.at(130, 60), WATER); EQ(frame.at(100, 60), VtRender::background());
    OK(onScreen("map data ends at zoom 2"));
    for (auto &t : fake::shown) if (contains(t.s, "map data ends")) EQ(t.color, TFT_WHITE);   // on black
  }
  int deeper = 0;
  for (auto &kv : fake::card.nodes) for (int z = 3; z <= 18; z++)
    if (contains(kv.first, "/vtcache/" + std::to_string(z) + "/")) deeper++;
  EQ(deeper, 0);
}
// Drawing the map takes a second or more. Typing a command must not wait for it, and
// must not flash "rendering..." either.
static void commandLineDoesNotRedrawTheMap() {
  fake::card.put("/map.pmtiles", world(2, worldTile()));
  boot(true, false); zoom = 2; cmd("center 0 0");
  const uint16_t MARK = 0x1234;                                // gone as soon as the map is drawn again
  auto mark = [&] { frame.fillRect(120, 60, 1, 1, MARK); };
  auto kept = [&] { return frame.at(120, 60) == MARK; };
  mark();
  std::string line = ":";
  for (char c : std::string(":wigle")) {
    if (c != ':') line += c;
    FakeKeyboard::State k; k.word = {c}; fake::keys.push_back(k); tick(2);
    OK(onScreen(line + "_")); OK(!onScreen("rendering"));      // at once, not after a pause
  }
  settle(); OK(kept());
  del(); OK(onScreen(":wigl_")); OK(kept());
  for (int i = 0; i < 5; i++) del();
  OK(!cmdMode); OK(onScreen("z2 ")); OK(kept());               // left again, the status line is back
  ex("nonsense"); OK(onScreen("E492")); OK(kept());            // a message needs no map either
  fake::nowMs += 4100; tick(3); OK(!onScreen("E492")); OK(onScreen("z2 ")); OK(kept());
  type("l"); OK(!kept());                                      // moving does
  type("zi"); mark(); type(":x"); OK(onScreen(":x_")); OK(kept());   // with the bars hidden too
  del(); del(); OK(!onScreen(":")); OK(!kept());               // the map returns where the line was
}
static void vectorCacheIsReused() {
  fake::card.put("/map.pmtiles", world(2, worldTile()));
  boot(true, false); zoom = 2; cmd("center 0 0");
  const std::string first((const char *)frame.getBuffer(), 64800);
  fake::card.nodes.erase("/map.pmtiles");                      // only the cache is left
  type("r");
  OK(first == std::string((const char *)frame.getBuffer(), 64800));
  ex("vtclear"); OK(!fake::card.has("/vtcache"));
}
// :style picks a table from the card. Each keeps its own rasters
static std::string file(const char *p) { std::string s; FILE *f = fopen(p, "rb"); if (!f) return s; char b[4096]; size_t n; while ((n = fread(b, 1, sizeof(b), f)) > 0) s.append(b, n); fclose(f); return s; }
static void stylesFromTheCard() {
  const std::string dark = file("styles/dark.tms"); OK(dark.size() > 1000);
  StyleFile h; memcpy(&h, dark.data(), sizeof(h));
  fake::card.put("/map.pmtiles", world(3, worldTile()));
  fake::card.put("/styles/dark.tms", dark); fake::card.put("/styles/red.tms", file("styles/red.tms"));
  fake::card.put("/styles/notes.txt", "x"); fake::card.put("/styles/broken.tms", "TMS1"); fake::card.put("/styles/cut.tms", dark.substr(0, 300));
  boot(true, false); zoom = 3; cmd("center 0 0");
  EQ(frame.at(130, 40), WATER);
  ex("style"); OK(onScreen("style default | ")); OK(onScreen("dark")); OK(!onScreen("notes"));
  ex("style dark"); OK(onScreen("style dark"));
  EQ(frame.at(100, 40), h.zoom[3].background); EQ(frame.at(130, 40), 0x228F);
  ex("style"); OK(onScreen("style dark | default")); OK(onScreen("red"));
  wx18 += 187 << 15; wy18 += 128 << 15; dirty = true; settle(); OK(onScreen("Tokyo"));
  bool white = false; for (auto &t : fake::shown) white |= t.s == "Tokyo" && t.color == TFT_WHITE; OK(white);      // the text of the style, not the built-in black
  cmd("center 0 0");
  const std::string styledView((const char *)frame.getBuffer(), 64800);
  OK(fake::card.has("/vtcache/3/4/4.r2"));
  fake::web = [](const std::string &) { return fake::Reply{200, "abc"}; };
  cmd("dl http://192.0.2.1/x /new/x.tms"); EQS(fake::card.get("/new/x.tms"), "abc");      // makes the folder
  // Nothing of it works, and nothing changes
  for (const char *s : {"style nope", "style ../map", "style broken", "style dark x"}) { ex(s); OK(onScreen("style: no /styles/")); EQS(gStyle, "dark"); }
  gStyle[0] = 0; styleLoad(); EQS(gStyle, "dark");             // kept over a restart
  ex("style default"); EQ(frame.at(130, 40), WATER);
  fake::card.nodes.erase("/map.pmtiles");                      // both are in the cache by now
  for (auto it = fake::card.nodes.begin(); it != fake::card.nodes.end();) it = contains(it->first, ".pbf") ? fake::card.nodes.erase(it) : std::next(it);
  ex("style dark"); fake::nowMs += 4100; tick(3);
  OK(!memcmp(styledView.data(), frame.getBuffer(), 240 * 100 * 2));
  ex("style default"); EQ(frame.at(130, 40), WATER);
  // The header is there but the zoom is not: said, and the map does not hang
  fake::card.put("/map.pmtiles", world(3, worldTile()));
  ex("style cut"); EQS(gStyle, "cut"); zoom = 2; dirty = true; settle(); OK(onScreen("style file damaged")); OK(!onScreen("low mem"));
  fake::card.nodes.erase("/styles/cut.tms"); styleLoad(); EQS(gStyle, "");      // gone: the built-in colours
}
// `/` finds places by name, without any network
// `dl` goes on after a broken connection, and leaves the old file alone until the new one is whole
static void downloads() {
  boot(true, false);
  std::string body; for (int i = 0; i < 20000; i++) body += (char)(i * 7 >> 3);
  fake::web = [&](const std::string &) { return fake::Reply{200, body}; };
  fake::card.put("/places.idx", "old");
  OK(contains(cmd("dl http://192.0.2.1/p /places.idx"), "ok dl /places.idx 20000 B")); OK(fake::card.get("/places.idx") == body);
  fake::requests.clear(); fake::cutAfter = 7000;
  OK(contains(cmd("dl http://192.0.2.1/p /a.idx"), "20000 B")); OK(fake::card.get("/a.idx") == body); EQ(fake::requests.size(), 3u); EQ(fake::requests[2].from, 14000u);
  fake::ranges = false;                                                     // starts over, and never gets there
  fake::card.put("/places.idx", "old"); OK(contains(cmd("dl http://192.0.2.1/p /places.idx"), "ok dl: ")); EQS(fake::card.get("/places.idx"), "old"); OK(!fake::card.has("/dl.part"));
  fake::cutAfter = 0; fake::ranges = true;
  const std::string big(2500000, 'x');                                      // a long one says how far it is
  fake::web = [&](const std::string &) { return fake::Reply{200, big}; };
  const std::string said = cmd("dl http://192.0.2.1/p /big"); OK(contains(said, "  dl 1 of 2 MB")); OK(contains(said, "  dl 2 of 2 MB")); OK(contains(said, "ok dl /big 2500000 B breaks=0"));
  std::string mixed(2500000, 0); for (size_t i = 0; i < mixed.size(); i++) mixed[i] = (char)(i * 31 >> 7);
  fake::web = [&](const std::string &) { return fake::Reply{200, mixed}; };
  fake::requests.clear(); fake::card.failAfter = 1700000;                   // the card refuses one write: again from the last megabyte that is there
  OK(contains(cmd("dl http://192.0.2.1/p /big"), "ok dl /big 2500000 B breaks=1")); OK(fake::card.get("/big") == mixed); EQ(fake::requests.size(), 2u); OK(fake::requests[1].from >= 1000000 && fake::requests[1].from < 1010000);
  for (int lost = 1; lost <= 3; lost++) { fake::card.losesTail = lost; OK(contains(cmd("dl http://192.0.2.1/p /big"), "ok dl /big 2500000 B")); OK(fake::card.get("/big") == mixed); }
  fake::card.put("/places.idx", "old"); fake::card.spaceLeft = 1500000;     // full
  OK(contains(cmd("dl http://192.0.2.1/p /places.idx"), "ok dl: card write failed")); EQS(fake::card.get("/places.idx"), "old"); OK(!fake::card.has("/dl.part")); fake::card.spaceLeft = -1;
  fake::web = [&](const std::string &) { return fake::Reply{404, "no"}; };
  OK(contains(cmd("dl http://192.0.2.1/p /places.idx"), "404")); EQS(fake::card.get("/places.idx"), "old");
}
static void findsPlaces() {
  fake::card.put("/map.pmtiles", world(3, worldTile()));
  boot(true, false); zoom = 2; cmd("center 0 0");
  type("/"); EQ(uiMode, UI_MAP); OK(onScreen("find: no /places.idx"));      // no file: said, and nothing else happens
  type("n"); EQ(zoom, 2);
  fake::card.put("/places.idx", mk::build({{"umeda", "Umeda", "\xE6\xA2\x85\xE7\x94\xB0", 120, PlaceIndex::Station, 1, 34.7030, 135.4980}, {"ume", "Ume", "", 90, PlaceIndex::Town, 0, 10, 20},
    {"umea", "Umea", "", 180, PlaceIndex::City, 0, 63.8258, 20.2630}, {"springfield", "Springfield", "", 150, PlaceIndex::City, 0, 39.7990, -89.6440}}));
  type("/"); EQ(uiMode, UI_FIND); OK(onScreen("/_")); OK(onScreen("type a place"));
  type("ume"); OK(onScreen("/ume_")); OK(onScreen("Ume")); OK(onScreen("Umea")); OK(onScreen("Umeda")); OK(onScreen("station Osaka, JP")); EQ(findN, 3);
  EQS(findHits[0].latin, "Ume"); EQS(findHits[1].latin, "Umea");            // the whole name first, then by importance
  type("x"); OK(onScreen("nothing found")); enter(); EQ(uiMode, UI_FIND); del(); EQ(findN, 3);
  type("..."); EQ(findSel, 2); type(";"); EQ(findSel, 1); enter();
  double lat, lon; auto here = [&] { worldToLatLon(wx18, wy18, ZREF, &lat, &lon); };
  EQ(uiMode, UI_MAP); EQ(zoom, 11); here(); OK(fabs(lat - 63.8258) < 1e-3 && fabs(lon - 20.2630) < 1e-3); OK(onScreen("2/3 Umea")); OK(finder == nullptr);
  EQ(frame.at(120, mapTop() + mapH() / 2 - 11), TFT_WHITE);                // the pin
  type("n"); EQ(zoom, 15); here(); OK(fabs(lat - 34.7030) < 1e-3); type("n"); here(); OK(fabs(lat - 10) < 1e-3); type("N"); here(); OK(fabs(lat - 34.7030) < 1e-3);
  ex("lang ja"); type("/UMEDA"); OK(onScreen("\xE6\xA2\x85\xE7\x94\xB0")); OK(onScreen("駅 大阪府"));
  type("`"); EQ(uiMode, UI_MAP); OK(!findPin); OK(finder == nullptr);
  type("/"); del(); EQ(uiMode, UI_MAP);
  const int32_t x = wx18; { FakeKeyboard::State k; k.word = {'/'}; k.fn = true; fake::keys.push_back(k); settle(); } OK(wx18 > x); EQ(uiMode, UI_MAP);      // the arrow on that key
  const std::string said = cmd("find spring"); OK(contains(said, "Springfield")); OK(contains(said, "Illinois, US")); OK(contains(said, "ok find 1 of 4")); EQ(uiMode, UI_MAP);
  cmd("key /umedax"); cmd("bs"); settle(); EQS(findBuf, "umeda"); cmd("enter"); EQ(uiMode, UI_MAP); EQ(zoom, 15);      // the same from a host
  fake::card.put("/places.idx", "TPI1 not really"); type("/"); EQ(uiMode, UI_MAP);
}
static void vectorOverzoom() {
  // Beyond z14 the z14 tile is enlarged. 35.68N 139.77E is z14/14552/6451.
  std::map<uint64_t, std::string> t;
  mk::Layer w("water"); w.rect(0, 0, 4096, 4096);
  for (uint32_t x = 14551; x <= 14554; x++) for (uint32_t y = 6449; y <= 6453; y++)
    t[pmt::zxyToTileId(14, x, y)] = mk::gzipStored(mk::tile({w}));
  fake::card.put("/map.pmtiles", mk::pmtiles(t, 14));
  boot(true, false);
  for (int z = 14; z <= 18; z++) {
    zoom = z; cmd("center 35.6812 139.7671");
    int sea = 0;
    for (int y = 0; y < 100; y++) for (int x = 0; x < 240; x++) sea += frame.at(x, y) == WATER;
    EQ(sea, 100 * 240);
  }
}
static void vectorLowMemorySaysSo() {
  fake::card.put("/map.pmtiles", world(1, worldTile()));
  boot(true, false);
  uint8_t *w = inf::acquireWindow(); OK(w != nullptr);          // someone else holds it
  fake::largestBlock = 9000; ex("vtclear"); type("r");
  OK(onScreen("low mem: reboot for offline map"));
  inf::releaseWindow(w); type("r"); OK(!onScreen("low mem"));
}
// The card filled up (or lost power) while a tile was being unpacked. What is
// left must not be mistaken for the tile from then on.
static void vectorCardFull() {
  fake::card.put("/map.pmtiles", world(0, worldTile()));
  boot(true, false); ex("vtclear");
  fake::card.nodes.erase("/vtcache");
  for (auto it = fake::card.nodes.begin(); it != fake::card.nodes.end();)
    it = it->first.compare(0, 8, "/vtcache") ? std::next(it) : fake::card.nodes.erase(it);
  fake::card.spaceLeft = 40; dirty = true; settle();
  OK(!fake::card.has("/vtcache/0/0/0.pbf"));
  fake::card.spaceLeft = -1; type("r");
  zoom = 0; cmd("center 0 0");
  EQ(fake::card.get("/vtcache/0/0/0.pbf").size(), worldTile().size());
  EQ(frame.at(60, 60), WATER);
}
static void vectorDamagedCache() {
  // A .pbf cut short by an older firmware: draw what is there, do not hang.
  fake::card.put("/map.pmtiles", world(0, worldTile()));
  fake::card.put("/vtcache/0/0/0.pbf", worldTile().substr(0, 60));
  boot(true, false);
  settle(); OK(fake::pushes > 0); type("l");
  OK(true);
}
static void vectorDamagedArchive() {
  static size_t keep;
  const std::string a = world(1, worldTile());
  for (keep = 0; keep < a.size(); keep += keep < 300 ? 37 : 211)
    scenario("  archive cut short", [] {
      fake::card.put("/map.pmtiles", world(1, worldTile()).substr(0, keep));
      boot(true, false);
      OK(uiMode == UI_MAP); cmd("pmt 1 0 0"); cmd("pmt 0 0 0"); OK(!dirty);
    });
  OK(true);
}
// Label text is cut to fit its record. Japanese is three bytes a character, so
// a cut in the wrong place leaves half of one on the screen.
static void longLabelIsCutBetweenCharacters() {
  std::string name; for (int i = 0; i < 20; i++) name += "国";
  mk::Layer p("place"); p.add(mk::POINT, {{{2048, 2048}}}, {{"name", mk::Layer::str(name)}, {"rank", mk::Layer::integer(1)}});
  fake::card.put("/map.pmtiles", world(0, mk::tile({p})));
  boot(true, false); zoom = 0; cmd("center 0 0");
  const std::string lbl = fake::card.get("/vtcache/0/0/0.en.lbl");
  OK(lbl.size() > 7); EQ((lbl.size() - 7) % 3, 0); EQ((uint8_t)lbl[6], lbl.size() - 7);
}

// Real tiles carry the neighbours' labels in a wide margin. Each belongs to the
// tile it is in: drawn from this one too, it lands on the edge, in the wrong
// place. Seoul was in the Sea of Japan and Tokyo stood beside itself.
static void labelsOfNeighbouringTiles() {
  mk::Layer p("place"); int rank = 1;
  for (mk::P at : {mk::P{-1500, 2048}, mk::P{5000, 2048}, mk::P{2048, -300}, mk::P{2048, 4096}})
    p.add(mk::POINT, {{at}}, {{"name", mk::Layer::str("Else")}, {"rank", mk::Layer::integer(rank++)}});
  p.add(mk::POINT, {{{2048, 1024}}}, {{"name", mk::Layer::str("Here")}, {"rank", mk::Layer::integer(9)}});
  fake::card.put("/map.pmtiles", world(1, mk::tile({p})));
  boot(true, false); zoom = 1; cmd("center 0 0"); type("l");
  const std::string lbl = fake::card.get("/vtcache/1/1/0.en.lbl");
  OK(contains(lbl, "Here")); OK(!contains(lbl, "Else"));
}
// More places than can be held at once: the important ones win, wherever they are stored.
static void labelsKeepTheImportant() {
  mk::Layer p("place");
  for (int i = 0; i < 100; i++)
    p.add(mk::POINT, {{{1500 + i % 10 * 100, 1500 + i / 10 * 80}}}, {{"name", mk::Layer::str("P" + std::to_string(100 - i) + "!")}, {"rank", mk::Layer::integer((uint64_t)(100 - i))}});
  fake::card.put("/map.pmtiles", world(1, mk::tile({p})));
  boot(true, false); zoom = 0; cmd("center 0 0"); OK(onScreen("P1!"));
}
// Labels stay readable: not under the marker, and not lost for a few pixels at the edge.
static void labelsMakeWay() {
  mk::Layer p("place");
  p.add(mk::POINT, {{{2048, 2060}}}, {{"name", mk::Layer::str("Under")}, {"rank", mk::Layer::integer(1)}});
  p.add(mk::POINT, {{{2048 - 1400, 1500}}}, {{"name", mk::Layer::str("AtTheEdge")}, {"rank", mk::Layer::integer(2)}});
  p.add(mk::POINT, {{{3000, 2048 + 52 * 16}}}, {{"name", mk::Layer::str("Low")}, {"rank", mk::Layer::integer(3)}});
  fake::card.put("/map.pmtiles", world(0, mk::tile({p})));
  boot(true, false); zoom = 0; cmd("center 0 0"); ex("gps fake 0 0");
  for (auto &t : fake::shown) if (t.color == TFT_BLACK) OK(t.y + 8 < mapTop() + mapH());   // nor behind the bottom bar
  int sx, sy; OK(toScreen(0, 0, &sx, &sy)); int under = 0, edge = 0;
  for (auto &t : fake::shown) {
    if (t.s == "Under" && t.color == TFT_BLACK) { under++; OK(abs(t.y - sy) >= 15); EQ(t.x, 120); }
    if (t.s == "AtTheEdge" && t.color == TFT_BLACK) { edge++; EQ(t.x, 9 * 8 / 2 + 2); }
  }
  EQ(under, 1); EQ(edge, 1);
}
// The board cannot hold a TLS session. The fake one asks for what mbedTLS does,
// from a heap that must stay untouched so that Wi-Fi can go on receiving.
static void tlsStaysOffTheHeap() {
  boot(); wipeTiles(); fake::tlsHeap = 0;
  for (int i = 0; i < mapN; i++) {
    cmd("maps use " + std::to_string(i)); EQ(lastFailed, 0);
  }
  OK(!contains(Serial.out, "outlived"));
}

// ---- Serial line handling ---------------------------------------------------------
static void serialOverflow() {
  boot(); settle(); Serial.out.clear();
  sendLine("key " + std::string(400, 'l')); const int32_t x = wx18;
  serialPoll(); OK(contains(Serial.out, "err line too long")); EQ(wx18, x);
  OK(contains(cmd("time"), "ok time"));                        // the next line is unaffected
}
static void statLine() {
  boot(); Serial.out.clear(); fake::nowMs += 3100; tick(2);
  OK(contains(Serial.out, "[stat] boots=1 ")); OK(contains(Serial.out, " sd=1 net=1 "));
}

// ---- Anything, in any order -------------------------------------------------------
// Presses and commands at random; whatever happens the state must stay sane. The
// sanitizers turn this into a search for out-of-range accesses.
static uint64_t seed;
static void monkey() {
  fake::card.put("/map.pmtiles", world(2, worldTile()));
  fake::card.put("/wigle.txt", "a:b\n");
  boot();
  fake::aps.push_back({"cafe", "", "AA:BB:CC:00:00:02", -70});
  Rng r(seed);
  static const char keys[] = "hjkl;.,/=-+_zgoicr:`wq\x7f 0A~";
  static const char *cmds[] = {
      ":maps", ":maps-reset", ":wifi", ":wigle", ":gpx", ":log", ":ss", ":vmap", ":intro", ":vtclear", ":", ":zzz",
      "wifi", "wifi list", "wifi connect", "wifi to home", "wifi to nobody", "wifi aps", "wifi export", "wifi import",
      "wifi add x", "wifi add a\tb", "maps", "maps use 3", "maps use 12", "maps use x", "maps reload", "maps sync",
      "maps write", "center 89.9999 180", "center -90 -180", "center 90 0", "center 1e30 -1e30", "center nan nan",
      "center x", "vmap", "pmt 0 0 0", "pmt 2 3 3", "pmt 9 1 1", "pmt -1 -1 -1", "pmt 300 1 1", "vt /map.pmtiles",
      "vtrender /map.pmtiles", "vtrender /nope", "wigle key a:b", "wigle key", "wigle clear", "wigle", "key zz",
      "key ", "ss", "ss ls", "ss dump /nope", "ss dump /maps.txt", "enter", "bs", "time", "track ls", "gpx /nope",
      "log on", "log off", "log", "gps feed $", "gps feed $GPGGA*00", "gps feed", "gps smooth off", "gps smooth on",
      "gps fake 1", "gps fake 6", "gps real", "esprec shot", "?", "dl a b", "vtfetch 1 2 3", "httpget http://x/"};
  for (int i = 0; i < 700; i++) {
    const uint32_t k = r.below(10);
    if (k < 6) { FakeKeyboard::State s; s.word = {keys[r.below(sizeof(keys) - 1)]}; fake::keys.push_back(s); }
    else if (k == 6) { FakeKeyboard::State s; s.enter = r.below(2); s.del = !s.enter; fake::keys.push_back(s); }
    else if (k == 7) sendLine(cmds[r.below(sizeof(cmds) / sizeof(cmds[0]))]);
    else if (k == 8) { fake::nowMs += r.below(3000); fake::setUnix(r.below(2) ? 1785627860 + i : 0); }
    else sendLine("gps feed " + gga((int)r.below(181) - 90, (int)r.below(361) - 180, (int)r.below(7)));
    tick(2 + (int)r.below(14));
    Serial.out.clear();
    if (zoom < 0 || zoom > 18 || srcActive < 0 || srcActive >= mapN || (uiMode == UI_MAPS && mapsSel >= mapN) ||
        wy18 < -(200 << 18) || strlen(exBuf) >= sizeof(exBuf)) {
      printf("  seed %llu step %d: zoom=%d src=%d/%d sel=%d\n", (unsigned long long)seed, i, zoom, srcActive, mapN, mapsSel);
      OK(!"state out of range"); return;
    }
  }
  OK(true);
}

int main() {
#define RUN(f) scenario(#f, f)
  RUN(bootFresh); RUN(bootNoCard); RUN(bootCount); RUN(bootKeepsUserMaps);
  RUN(onboardingFlow); RUN(wifiNavigation); RUN(passwordsStayPrivate);
  RUN(rasterCache); RUN(everyBuiltInSourceDraws); RUN(tilePlacement); RUN(datelineWraps);
  RUN(badRepliesAreNotCached); RUN(cardFullWhileFetching); RUN(renameUnavailable); RUN(corruptCacheHeals); RUN(undecodableTileIsKept); RUN(noCardViaRam);
  RUN(panAndZoom); RUN(prefixKeys); RUN(gotoPosition); RUN(screenBlanking); RUN(escInsideScreensGoesBack); RUN(commandLine);
  RUN(mapsScreen); RUN(selectionSurvivesReordering); RUN(reloadShorterList); RUN(mapsOverSerial);
  RUN(gpsDetected); RUN(gpsAbsent); RUN(clockFromGps); RUN(clockFromGpsWithoutWifi); RUN(fakeGpsIgnoresRealOne);
  RUN(fakeGpsFromTheKeyboard); RUN(fakeGpsIsNotLogged);
  RUN(trackToGpxFile); RUN(trackNeedsCardAndClock); RUN(gpxSkipsTornLine);
  RUN(wigleLocates); RUN(wigleErrorsAreNotCached); RUN(wigleLowMemory); RUN(wigleNoKey);
  RUN(esprecShot); RUN(m5shot); RUN(bmpShot);
  RUN(vectorDraws); RUN(vectorCacheIsReused); RUN(stylesFromTheCard); RUN(findsPlaces); RUN(downloads); RUN(shallowArchiveIsEnlarged); RUN(firstBootWithMapSkipsWifiSetup); RUN(firstBootWithoutMapOffersWifi); RUN(commandLineDoesNotRedrawTheMap); RUN(vectorOverzoom); RUN(vectorLowMemorySaysSo);
  RUN(vectorCardFull); RUN(vectorDamagedCache); RUN(vectorDamagedArchive); RUN(longLabelIsCutBetweenCharacters);
  RUN(labelsOfNeighbouringTiles); RUN(labelsKeepTheImportant); RUN(labelsMakeWay); RUN(tlsStaysOffTheHeap);
  RUN(serialOverflow); RUN(statLine);
  for (seed = 1; seed <= 12; seed++) scenario("monkey", monkey);
  printf("  [info] %d scenarios\n", scenarios);
  return chk::done();
}
