// What survives on the card and in NVS: maps.txt, wifi.txt, wigle.txt.
//
// These files are edited by hand on a PC, so the cases are the ones an editor
// produces: no final newline, CRLF, spaces, too many lines.
#include <Preferences.h>
#include <SD.h>

#include "../src/map_defaults.h"
#include "../src/maps_store.h"
#include "../src/wifi_store.h"
#include "../src/wigle_store.h"
#include "support/check.h"

static const std::string U = "/{z}/{x}/{y}.png";
static void fresh(bool sd = true) {
  fake::card.reset(); fake::nvs.clear();
  fake::card.mounted = sd;
  mapsSetSdReady(sd); wifiStoreSetSdReady(sd); wigleStoreSetSdReady(sd);
  mapN = 0; srcActive = 0;
}
static int load(const std::string &txt) { fake::card.put("/maps.txt", txt); return mapsLoadFromSd(); }
static std::string wifiAt(int i) { String s, p; return wifiGet(i, s, p) ? std::string(s.c_str()) + "|" + p.c_str() : "-"; }

static void maps() {
  SECTION("maps.txt parsing");
  fresh();
  EQ(load("# c\r\n\r\n  http://a" + U + "  \r\nnot a url\nftp://b" + U + "\nhttps://c" + U), 2);   // CRLF, padding, no final newline
  EQS(mapSrc[0].url, "http://a" + U); OK(!mapSrc[0].tls);
  EQS(mapSrc[1].url, "https://c" + U); OK(mapSrc[1].tls);
  EQ(load("garbage\n"), 0); EQ(mapN, MAP_DEFAULT_N);            // never left with nothing
  std::string many; for (int i = 0; i < 60; i++) many += "http://h" + std::to_string(i) + U + "\n";
  EQ(load(many), MAP_MAX);

  SECTION("a URL too long to store");
  // Cutting it would keep a source that asks for the wrong tiles.
  EQ(load("http://a/" + std::string(200, 'x') + U + "\nhttp://b" + U + "\n"), 1);
  EQS(mapSrc[0].url, "http://b" + U);
  const std::string fits = "http://a/" + std::string(MAP_URL - 1 - 9 - U.size(), 'x') + U;
  EQ(load(fits + "\n"), 1); EQS(mapSrc[0].url, fits);

  SECTION("version marker");
  load("# maps-version: 3\nhttp://a" + U + "\n# maps-version: 7\n# maps-version: 5\n"); EQ(mapsFileVersion(), 7);
  load("http://a" + U + "\n"); EQ(mapsFileVersion(), 0);
  fresh(false); EQ(mapsFileVersion(), -1); EQ(mapsLoadFromSd(), -1); EQ(mapsReset(), -1); EQ(mapsSyncBuiltins(), -1); OK(!mapsWriteDefault());

  SECTION("sync appends what is missing and nothing else");
  fresh();
  const std::string mine = "# mine\nhttp://a" + U + "\n" + MAP_DEFAULTS[0] + "\n";
  load(mine);
  EQ(mapsSyncBuiltins(), MAP_DEFAULT_N - 1);
  EQS(fake::card.get("/maps.txt").substr(0, mine.size()), mine);
  EQ(mapN, MAP_DEFAULT_N + 1); EQ(mapsFileVersion(), MAPS_VERSION);
  EQ(mapsSyncBuiltins(), 0);                                    // once is enough

  SECTION("sync after a file with no final newline");
  for (int have = 0; have <= MAP_DEFAULT_N; have++) {
    fresh();
    std::string t; for (int i = 0; i < have; i++) t += std::string(MAP_DEFAULTS[i]) + "\n";
    load(t + "http://last" + U);
    mapsSyncBuiltins(); mapsLoadFromSd();
    EQ(mapN, MAP_DEFAULT_N + 1); EQ(mapsFileVersion(), MAPS_VERSION);
    bool kept = false; for (int i = 0; i < mapN; i++) kept |= mapSrc[i].url == "http://last" + U;
    OK(kept);
  }

  SECTION("reset keeps a backup");
  fresh(); load(mine); fake::card.put("/maps.bak.txt", "older");
  EQ(mapsReset(), MAP_DEFAULT_N); OK(mapsBakOk);
  EQS(fake::card.get("/maps.bak.txt"), mine); EQS(fake::card.get("/maps.txt"), MAPS_TXT_TEMPLATE);
  fake::card.renameFails = true; mapsReset(); OK(!mapsBakOk);   // and says so when it could not

  SECTION("the active source survives a list that got shorter");
  auto longList = [&] { fresh(); load(many); srcActive = MAP_MAX - 1; };
  longList(); load("http://only" + U + "\n"); EQ(srcActive, 0);
  longList(); mapsReset(); OK(srcActive < mapN);
  longList(); mapLoadDefaults(); OK(srcActive < mapN);
  longList(); load("http://a" + U + "\n" + many); EQ(srcActive, MAP_MAX - 1);   // still in range: left alone

  SECTION("https needs a card");
  fresh(false); mapLoadDefaults();
  for (int i = 0; i < mapN; i++) EQ(srcUsable(i), !mapSrc[i].tls);
  OK(!mapSrc[srcFirstUsable()].tls);
  srcActive = 0; mapsSaveSel(); srcActive = srcFirstUsable();
  const int before = srcActive; mapsRestoreSel(); EQ(srcActive, before);   // a remembered https source is not usable now
}

static void wifi() {
  SECTION("slots");
  fresh(); EQ(wifiCount(), 0);
  OK(!wifiAdd("", "x"));
  for (int i = 0; i < WIFI_MAX; i++) OK(wifiAdd(String(("n" + std::to_string(i)).c_str()), "p"));
  wifiAdd("n1", "new"); EQ(wifiCount(), WIFI_MAX); EQS(wifiAt(1), "n1|new");       // same name replaces
  wifiAdd("extra", "q"); EQ(wifiCount(), WIFI_MAX); EQS(wifiAt(WIFI_MAX - 1), "extra|q");
  EQS(wifiAt(-1), "-"); EQS(wifiAt(WIFI_MAX), "-");

  SECTION("restore after a firmware update wipes NVS");
  // Each of these is a legal network, and what is written must read back.
  static const char *const nets[][2] = {{"plain", "password"}, {"with space", "pass word"}, {"open network", ""},
                                        {"trailing", "secret "}, {"leading", " secret"}, {" padded name ", "x"}, {"日本語", "ぱす"}};
  for (auto &n : nets) {
    fresh(); wifiAdd("first", "1"); wifiAdd(n[0], n[1]);
    fake::nvs.clear(); EQ(wifiCount(), 0);
    EQ(wifiImportFromSd(), 2); EQS(wifiAt(1), std::string(n[0]) + "|" + n[1]);
  }

  SECTION("a hand-written file");
  fresh(); fake::card.put("/wifi.txt", "# c\r\n\r\nhome\tpw\r\nno tab here\n\tno name\nlast\tend");
  EQ(wifiImportFromSd(), 2); EQS(wifiAt(0), "home|pw"); EQS(wifiAt(1), "last|end");
  EQS(fake::card.get("/wifi.txt").substr(0, 5), "# c\r\n");       // importing does not rewrite the file it is reading

  SECTION("forget");
  wifiSetLast("home"); EQS(wifiGetLast().c_str(), "home");
  wifiClear(); EQ(wifiCount(), 0); OK(!fake::card.has("/wifi.txt")); EQS(wifiGetLast().c_str(), "");
  EQ(wifiImportFromSd(), -1);
  fresh(false); OK(wifiAdd("a", "b")); EQ(wifiCount(), 1); EQ(wifiExportToSd(), -1);   // works without a card
}

static void wigle() {
  String n, t;
  SECTION("import deletes the plaintext");
  fresh(); OK(!wigleHasKey()); OK(!wigleImportFromSd());
  fake::card.put("/wigle.txt", "name:to:ken\r\nrest\n"); OK(wigleImportFromSd());
  OK(!fake::card.has("/wigle.txt")); OK(wigleGetKey(n, t)); EQS(n.c_str(), "name"); EQS(t.c_str(), "to:ken");
  SECTION("a key on the device wins");
  fake::card.put("/wigle.txt", "other:key"); OK(!wigleImportFromSd()); OK(fake::card.has("/wigle.txt"));
  wigleGetKey(n, t); EQS(n.c_str(), "name");
  SECTION("clear removes both");
  wigleClearKey(); OK(!wigleHasKey()); OK(!fake::card.has("/wigle.txt"));
  SECTION("an unreadable key file is kept for the user to fix");
  fake::card.put("/wigle.txt", "no colon"); OK(!wigleImportFromSd()); OK(fake::card.has("/wigle.txt"));
}

int main() { chk::watchdog(30); maps(); wifi(); wigle(); return chk::done(); }
