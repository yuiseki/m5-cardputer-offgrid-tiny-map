// The pure text and number helpers at their edges: short buffers, hostile lines,
// and values that must survive being written and read back.
//
// Buffers are heap blocks of exactly the size passed in, so with SAN=1 a write
// or a read one byte past the end is an error rather than luck.
#include <math.h>

#include <algorithm>
#include <memory>

#include "../src/b64.h"
#include "../src/ex_cmd.h"
#include "../src/geo.h"
#include "../src/gps_smooth.h"
#include "../src/map_url.h"
#include "../src/nmea.h"
#include "../src/power_view.h"
#include "../src/track_log.h"
#include "../src/utf8.h"
#include "../src/wigle.h"
#include "support/check.h"

struct Str {                                                   // a C string in an exact-size block
  std::unique_ptr<char[]> p;
  Str(const std::string &s) : p(new char[s.size() + 1]) { memcpy(p.get(), s.c_str(), s.size() + 1); }
  operator char *() { return p.get(); }
};
template <class F> static void everySize(const char *what, F f) {
  for (size_t n = 1; n <= 80; n++) {
    std::unique_ptr<char[]> b(new char[n]); memset(b.get(), 'Z', n); f(b.get(), n);
    if (!memchr(b.get(), 0, n)) { chk::okAt(__FILE__, __LINE__, what, false); return; }
  }
  chk::okAt(__FILE__, __LINE__, what, true);
}

static void urls() {
  static const char *const list[] = {"https://tile.openstreetmap.org/{z}/{x}/{y}.png", "http://h/styles/a/256/{z}/{x}/{y}.png", "http://h", "http://h/{", "http://h/{z",
                                     "//", "", "{", "http:///{z}{x}{y}", "http://h/styles/", "http://h//////{z}/{x}/{y}", "{z}//{x}{y}"};
  SECTION("short buffers");
  for (auto u : list) {
    Str s(u);
    everySize("host", [&](char *b, size_t n) { mapUrlHost(s, b, n); });
    everySize("style", [&](char *b, size_t n) { mapUrlStyle(s, b, n); });
    everySize("dir", [&](char *b, size_t n) { mapUrlCacheDir(s, b, n); });
    everySize("format", [&](char *b, size_t n) { mapUrlFormat(s, 18, 262143, 262143, b, n); });
  }
  SECTION("cache directory names are safe on FAT");
  Rng r(5);
  for (int i = 0; i < 3000; i++) {
    std::string u = "http://"; for (uint32_t k = r.below(60); k--;) u += (char)(1 + r.below(255));
    char d[110]; Str s(u + "/{z}/{x}/{y}"); mapUrlCacheDir(s, d, sizeof(d));
    for (char *p = d; *p; p++) if (!strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.-_/", *p)) { OK(!"character FAT rejects"); break; }
  }
}
static void geo() {
  SECTION("round trip through world pixels");
  for (double lat = -85; lat <= 85; lat += 4.7) for (double lon = -180; lon < 180; lon += 7.3) {
    int32_t x, y; double la, lo; geoLatLonToWorld(lat, lon, 18, &x, &y); geoWorldToLatLon(x, y, 18, &la, &lo);
    OK(fabs(la - lat) < 1e-5 && fabs(lo - lon) < 1e-5);
  }
  SECTION("poles and nonsense stay on the map");
  for (double lat : {90.0, -90.0, 89.9999, -89.9999, 85.06, 1e30, -1e30, (double)INFINITY, (double)NAN})
    for (double lon : {0.0, 180.0, -180.0, 540.0, 1e30, -1e30, (double)INFINITY, (double)NAN}) {
      int32_t x = -7, y = -7; geoLatLonToWorld(lat, lon, 18, &x, &y);
      OK(x >= 0 && x <= geoWorldSizeRef() && y >= 0 && y <= geoWorldSizeRef());
    }
  { int32_t x, y; geoLatLonToWorld(90, 0, 18, &x, &y); EQ(y, 0); geoLatLonToWorld(-90, 0, 18, &x, &y); EQ(y, geoWorldSizeRef()); }
  SECTION("wrap and clamp");
  Rng r(2); const int32_t ws = geoWorldSizeRef();
  for (int i = 0; i < 2000; i++) {
    const int32_t v = (int32_t)r.next(), w = geoWrapX(v, ws); OK(w >= 0 && w < ws && ((int64_t)v - w) % ws == 0);
    const int32_t h = (int32_t)r.below((uint32_t)ws), c = geoClampY(v, ws, h); OK(c >= 0 && c <= ws);
  }
}
static void nmea() {
  SECTION("hostile sentences");
  Rng r(9); static const char set[] = "$,*.GPGSVRMCA0123456789ABNSEW-";
  for (int i = 0; i < 60000; i++) {
    std::string b; if (r.below(4)) b = r.below(2) ? "GPGGA," : r.below(2) ? "GPRMC," : "GPGSV,";
    for (uint32_t k = r.below(60); k--;) b += set[r.below(sizeof(set) - 1)];
    if (r.below(2)) b.erase(std::remove(b.begin(), b.end(), '*'), b.end());
    uint8_t x = 0; for (char c : b) x ^= (uint8_t)c;
    char t[8]; snprintf(t, sizeof(t), "*%02X", x); const std::string line = "$" + b + t;
    Str s(line); NmeaFix f; nmeaParse(s, line.size(), &f);
    if (f.hasPos && !(f.lat || f.lon)) OK(!"0,0 taken for a position");
  }
  OK(true);
  SECTION("nothing outside the globe is a position");
  for (const char *b : {"GPGGA,1,9959.0,N,13945.0,E,1,9,1,1,M", "GPGGA,1,3539.0,N,99945.0,E,1,9,1,1,M"}) {
    uint8_t x = 0; for (const char *p = b; *p; p++) x ^= (uint8_t)*p;
    char l[120]; snprintf(l, sizeof(l), "$%s*%02X", b, x); NmeaFix f; nmeaParse(l, strlen(l), &f); OK(!f.hasPos);
  }
  SECTION("a date that is not digits is not a time");
  for (const char *b : {"GPRMC,ab4420,A,,,,,,,010826", "GPRMC,234420,A,,,,,,,01xx26", "GPRMC,234420,A,,,,,,,003926", "GPRMC,994420,A,,,,,,,010826"}) {
    uint8_t x = 0; for (const char *p = b; *p; p++) x ^= (uint8_t)*p;
    char l[120]; snprintf(l, sizeof(l), "$%s*%02X", b, x); NmeaFix f; OK(nmeaParse(l, strlen(l), &f)); OK(!f.hasTime);
  }
  SECTION("epoch agrees with libc, and with its own inverse");
  for (long long t = 0; t < 4102444800ll; t += 86400ll * 13 + 3607) {
    time_t tt = (time_t)t; struct tm g; gmtime_r(&tt, &g);
    if (nmeaEpoch(g.tm_year + 1900, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, g.tm_sec) != t) { OK(!"epoch"); break; }
  }
}
static void track() {
  SECTION("CSV round trip");
  Rng r(4);
  for (int i = 0; i < 2000; i++) {
    const double la = (r.below(180000001) - 90000000.0) / 1e6, lo = (r.below(360000001) - 180000000.0) / 1e6, al = r.below(90000) / 10.0 - 400;
    const bool ha = r.below(2); const long long t = 1785627860ll + r.below(1u << 30); const int q = (int)r.below(9), n = (int)r.below(40);
    char l[80]; trackFormatCsv(t, la, lo, ha, al, q, n, l, sizeof(l)); TrackPoint p;
    OK(trackParseCsv(l, &p) && p.unixtime == t && fabs(p.lat - la) < 1e-6 && fabs(p.lon - lo) < 1e-6 && p.hasAlt == ha && (!ha || fabs(p.alt - al) < .06) && p.fixq == q && p.sats == n);
  }
  SECTION("short buffers");
  TrackPoint p = {1785627860, 35, 139, true, 12, 1, 9};
  everySize("csv", [&](char *b, size_t n) { trackFormatCsv(1, 2, 3, true, 4, 5, 6, b, n); });
  everySize("trkpt", [&](char *b, size_t n) { trackFormatTrkpt(&p, b, n); });
  everySize("iso", [&](char *b, size_t n) { trackIso8601(1785627860, b, n); });
  { char b[160]; TrackPoint w = {4102444799ll, -89.123456, -179.123456, true, -12345.6, 1, 9}; trackFormatTrkpt(&w, b, sizeof(b)); OK(strstr(b, "</trkpt>\n")); }   // the size main.cpp uses
}
static void wigle() {
  SECTION("cache line round trip"); Rng r(6);
  for (int i = 0; i < 1000; i++) {
    const double la = r.below(180000001) / 1e6 - 90, lo = r.below(360000001) / 1e6 - 180; char l[48]; bool h = false; double a, o;
    wigleFormatCache(true, la, lo, l, sizeof(l)); OK(wigleParseCache(l, &h, &a, &o) && h && fabs(a - la) < 1e-6 && fabs(o - lo) < 1e-6);
  }
  SECTION("estimate stays inside its inputs");
  for (int i = 0; i < 500; i++) {
    WigleAp a[8]; const int n = 1 + (int)r.below(8); double lo = 1e9, hi = -1e9, la, ln;
    for (int k = 0; k < n; k++) { a[k] = {35 + r.below(1000) / 1e5, 139 + r.below(1000) / 1e5, -(int)r.below(100)}; lo = std::min(lo, a[k].lat); hi = std::max(hi, a[k].lat); }
    OK(wigleEstimate(a, n, &la, &ln) && la >= lo - 1e-9 && la <= hi + 1e-9);
  }
  SECTION("short buffers");
  char n[4], t[4]; OK(!wigleParseKey("toolong:x", n, sizeof(n), t, sizeof(t)));
  everySize("cache", [](char *b, size_t k) { wigleFormatCache(true, 35, 139, b, k); });
  for (size_t k = 1; k < 40; k++) { std::unique_ptr<char[]> b(new char[k]); EQ(wigleCachePath("aabbccddeeff", b.get(), k), k > 28); }
}
static void misc() {
  SECTION("base64 in any chunking"); Rng r(8);
  for (int i = 0; i < 300; i++) {
    std::string d; for (uint32_t k = r.below(400); k--;) d += (char)r.next();
    auto sink = [](const char *p, size_t k, void *c) { ((std::string *)c)->append(p, k); };
    std::string a, b; B64Enc e; b64Begin(&e, sink, &a); b64Write(&e, (const uint8_t *)d.data(), d.size()); b64End(&e);
    b64Begin(&e, sink, &b); for (size_t o = 0; o < d.size();) { const size_t k = std::min<size_t>(d.size() - o, 1 + r.below(7)); b64Write(&e, (const uint8_t *)d.data() + o, k); o += k; } b64End(&e);
    OK(a == b); size_t chars = 0; for (char c : a) chars += c != '\n'; EQ(chars, (d.size() + 2) / 3 * 4);
  }
  SECTION("power label"); 
  everySize("power", [](char *b, size_t n) { pwrLabel(b, n, false, 1, 100, 4200); });
  PwrSmooth s; pwrSmoothInit(&s); for (int i = 0; i < 3000; i++) { pwrSmoothUpdate(&s, (int)r.below(102) - 1); OK(s.shown >= -1 && s.shown <= 100); }
  PwrTrend t; pwrTrendInit(&t); for (int i = 0; i < 60; i++) pwrTrendPush(&t, 3700 + i * 5); EQ(t.trend, 1); for (int i = 0; i < 60; i++) pwrTrendPush(&t, 4000 - i * 5); EQ(t.trend, -1);
  SECTION("smoothing never leaves the fixes behind");
  GpsSmooth g; gpsSmoothReset(&g); double la, lo; for (int i = 0; i < 4000; i++) { const double a = 35 + i * 1e-5; gpsSmoothUpdate(&g, a, 139, &la, &lo); OK(gpsSmoothDistM(la, lo, a, 139) < 15); }
  SECTION("commands are matched whole");
  for (const char *c : {"map", "mapss", "maps ", "MAPS", "gpx x", "vtclea"}) OK(parseExCmd(c) == ExCmd::Unknown);
  SECTION("UTF-8 is cut between characters");
  const std::string j = "aé国😀z"; const size_t ends[] = {0, 1, 3, 6, 10, 11};
  for (size_t n = 0; n <= j.size(); n++) { size_t want = 0; for (size_t e : ends) if (e <= n) want = e; Str s2(j.substr(0, n)); utf8TrimTail(s2); EQ(strlen(s2), want); }
}
int main() { chk::watchdog(60); urls(); geo(); nmea(); track(); wigle(); misc(); return chk::done(); }
