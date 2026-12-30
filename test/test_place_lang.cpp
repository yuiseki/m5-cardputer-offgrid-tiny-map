// `src/place_lang.cpp`: which name a place gets, what the font cannot draw, and the clock.
#include "../src/place_lang.h"
#include "../src/vtile.h"

#include "support/build.h"
#include "support/check.h"

static std::string fold(std::string s) { foldLatin(&s[0]); return s.c_str(); }
struct One : vtile::Sink {
  std::string lang, out; explicit One(std::string l) : lang(std::move(l)) {}
  bool wantTags() override { return true; }
  void feature(vtile::GeomType, const vtile::Tags &t) override { char b[24]; out = placeName(t, lang.c_str(), b, sizeof(b)) ? b : "(none)"; }
  void part(const vtile::Pt *, int, vtile::GeomType, bool) override {}
};
static std::string pick(const char *lang, const std::map<std::string, std::string> &names) {
  std::map<std::string, std::string> tags; for (auto &n : names) tags[n.first] = mk::Layer::str(n.second);
  mk::Layer p("place"); p.add(mk::POINT, {{{1, 1}}}, tags); const std::string t = mk::tile({p});
  MemSource src((const uint8_t *)t.data(), t.size()); One s(lang); vtile::walk(src, s); return s.out;
}
static std::string posix(const char *s) { int m; char b[16]; if (!tzParse(s, &m)) return "no"; tzPosix(m, b, sizeof(b)); return b; }

int main() {
  chk::watchdog(30);
  SECTION("which name");
  const std::map<std::string, std::string> seoul = {{"name", "서울"}, {"name:ja", "ソウル"}, {"name:en", "Seoul"}, {"name:latin", "Seoul"}, {"name:de", "Söul"}};
  EQS(pick("en", seoul), "Seoul"); EQS(pick("ja", seoul), "ソウル"); EQS(pick("de", seoul), "Soul");
  EQS(pick("en", {{"name", "村"}, {"name:latin", "Mura"}}), "Mura"); EQS(pick("ja", {{"name", "村"}, {"name:latin", "Mura"}}), "村");
  EQS(pick("fr", {{"name", "Ville"}}), "Ville"); EQS(pick("en", {{"class", "city"}}), "(none)");
  EQS(pick("ja", {{"name", "ああああああああああ"}}), "あああああああ");   // cut between characters
  SECTION("accents");
  EQS(fold("São Paulo"), "Sao Paulo"); EQS(fold("Łódź Zürich Ærø Straße"), "Lodz Zurich Aro Strase"); EQS(fold("Hồ Chí Minh Đà Nẵng"), "Ho Chi Minh Da Nang");
  EQS(fold("Reykjavík İzmir Iași București"), "Reykjavik Izmir Iasi Bucuresti"); EQS(fold("Hawaiʻi"), "Hawai'i"); EQS(fold("Cote\xCC\x82"), "Cote");
  EQS(fold("東京 Москва Αθήνα 서울"), "東京 Москва Αθήνα 서울"); EQS(fold(""), "");
  for (const char *cut : {"\xC3", "\xE1", "\xE1\xBA", "a\xC5"}) EQS(fold(cut), cut);
  for (unsigned cp = 0xC0; cp < 0x180; cp++) { const std::string f = fold({(char)(0xC0 | cp >> 6), (char)(0x80 | (cp & 63))}); OK(f.size() == 1 && f[0] > 0); }
  SECTION("languages"); OK(langOk("en") && langOk("fil")); for (const char *b : {"", "e", "EN", "e1", "engl", "../", "en "}) OK(!langOk(b));
  SECTION("offsets");
  EQS(posix("+9"), "UTC-9:00"); EQS(posix("9"), "UTC-9:00"); EQS(posix("-3:30"), "UTC+3:30"); EQS(posix("+5:45 "), "UTC-5:45"); EQS(posix("0"), "UTC+0:00"); EQS(posix("-0:30"), "UTC+0:30"); EQS(posix("+14"), "UTC-14:00");
  for (const char *b : {"", "+", "x", "+15", "-13", "9:", "9:6", "9:60", "9:300", "99999999999", "9h", "JST"}) EQS(posix(b), "no");
  return chk::done();
}
