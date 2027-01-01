// The display, the sprite and the board object.
//
// The sprite keeps real pixels, **byte-swapped as LovyanGFX does**, in a buffer
// of exactly w*h: an out-of-range write by the vector blitter is then something
// AddressSanitizer reports. Text is not rasterised; it is recorded, and a test
// asks what the user could read after the last pushSprite().
#pragma once
#include "Arduino.h"
#include "FS.h"

constexpr uint16_t TFT_BLACK = 0x0000, TFT_WHITE = 0xFFFF, TFT_RED = 0xF800, TFT_GREEN = 0x07E0,
                   TFT_YELLOW = 0xFFE0;
enum class textdatum_t { top_left, middle_center };
struct FakeFont { int px; };
namespace fonts { inline const FakeFont lgfxJapanGothic_16{16}, lgfxJapanGothic_12{12}; }

namespace lgfx { namespace v1 {
enum class bus_type_t { bus_unknown, bus_spi };
struct IBus { bus_type_t busType() const { return bus_type_t::bus_spi; } };
struct Bus_SPI : IBus {
  struct Cfg { int spi_host = 2, pin_sclk = 36, pin_mosi = 35, pin_miso = -1; };
  Cfg config() const { return Cfg(); }
};
struct Panel { Bus_SPI bus; IBus *getBus() { return &bus; } };
}}  // namespace lgfx::v1

namespace fake {
struct Text { std::string s; int x, y; uint16_t color; };
struct Png { std::string bytes; int x, y; };
inline std::vector<Text> drawn, shown;   // being composed / visible after the last push
inline std::vector<Png> pngs;
inline int pushes = 0;
inline int brightness = 128;
inline bool pngDecodes = true;
}  // namespace fake

class FakeDisplay : public Print {
 public:
  std::string printed;
  int width() const { return 240; }
  int height() const { return 135; }
  void setRotation(int) {}
  void setTextSize(int) {}
  void setTextColor(uint16_t, uint16_t = 0) {}
  void setCursor(int, int) {}
  void fillRect(int, int, int, int, uint16_t) {}
  void fillScreen(uint16_t) {}
  int getBrightness() const { return fake::brightness; }
  void setBrightness(int b) { fake::brightness = b; }
  lgfx::v1::Panel *getPanel() { return &panel_; }
  using Print::write;
  size_t write(const uint8_t *p, size_t n) override { printed.append((const char *)p, n); return n; }

 private:
  lgfx::v1::Panel panel_;
};

class M5Canvas {
 public:
  explicit M5Canvas(FakeDisplay * = nullptr) {}
  ~M5Canvas() { delete[] buf_; }
  void setColorDepth(int) {}
  void *createSprite(int w, int h) {
    delete[] buf_;
    w_ = w; h_ = h;
    return buf_ = new uint16_t[(size_t)w * (size_t)h]();
  }
  // Whoever takes the buffer paints over it (vector tiles, https), text included
  void *getBuffer() { fake::drawn.clear(); return buf_; }
  int width() const { return w_; }
  int height() const { return h_; }
  // Logical colour of a pixel, for assertions.
  uint16_t at(int x, int y) const { return sw(buf_[y * w_ + x]); }

  static uint16_t color565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
  }
  void fillSprite(uint16_t c) { fake::drawn.clear(); fillRect(0, 0, w_, h_, c); }
  void fillRect(int x, int y, int w, int h, uint16_t c) {
    // Whatever text was under the box can no longer be read.
    auto &d = fake::drawn;
    d.erase(std::remove_if(d.begin(), d.end(), [&](const fake::Text &t) {
      return t.x >= x && t.x < x + w && t.y >= y && t.y < y + h; }), d.end());
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) px(i, j, c);
  }
  void drawFastHLine(int x, int y, int w, uint16_t c) { for (int i = 0; i < w; i++) px(x + i, y, c); }
  void fillRoundRect(int x, int y, int w, int h, int, uint16_t c) { fillRect(x, y, w, h, c); }
  void drawRoundRect(int x, int y, int w, int h, int, uint16_t c) {
    drawFastHLine(x, y, w, c); drawFastHLine(x, y + h - 1, w, c);
  }
  void drawCircle(int x, int y, int r, uint16_t c) { px(x - r, y, c); px(x + r, y, c); px(x, y - r, c); px(x, y + r, c); }
  void fillTriangle(int ax, int ay, int bx, int by, int cx, int cy, uint32_t col) {
    const auto side = [](int ox, int oy, int px, int py, int x, int y) { return (px - ox) * (y - oy) - (py - oy) * (x - ox); };
    for (int y = std::min({ay, by, cy}); y <= std::max({ay, by, cy}); y++) for (int x = std::min({ax, bx, cx}); x <= std::max({ax, bx, cx}); x++) {
      const int a = side(ax, ay, bx, by, x, y), b = side(bx, by, cx, cy, x, y), c = side(cx, cy, ax, ay, x, y);
      if ((a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0)) fillRect(x, y, 1, 1, col);
    }
  }
  void fillCircle(int x, int y, int r, uint16_t c) {
    for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) if (i * i + j * j <= r * r) px(x + i, y + j, c);
  }
  void setTextColor(uint16_t c, uint16_t = 0) { color_ = c; }
  void setFont(const FakeFont *f) { font_ = f; }
  void setTextDatum(textdatum_t) {}
  int textWidth(const char *s) const { return (int)strlen(s) * (font_ ? font_->px / 2 : 6); }
  void drawString(const char *s, int x, int y) { fake::drawn.push_back({s, x, y, color_}); }
  void pushSprite(int, int) { fake::shown = fake::drawn; fake::pushes++; }   // the sprite keeps its contents
  void readRect(int x, int y, int w, int h, uint16_t *out) const {
    for (int j = 0; j < h; j++) memcpy(out + j * w, buf_ + (y + j) * w_ + x, (size_t)w * 2);
  }
  bool drawPng(fs::File *f, int x, int y) {
    std::string b(f->size(), 0);
    f->read((uint8_t *)&b[0], b.size());
    return png(b, x, y);
  }
  bool drawPng(const uint8_t *p, size_t n, int x, int y) { return png(std::string((const char *)p, n), x, y); }

 private:
  static uint16_t sw(uint16_t c) { return (uint16_t)((c << 8) | (c >> 8)); }
  void px(int x, int y, uint16_t c) { if (x >= 0 && y >= 0 && x < w_ && y < h_) buf_[y * w_ + x] = sw(c); }
  bool png(const std::string &b, int x, int y) {
    if (!fake::pngDecodes || b.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8))) return false;
    fake::pngs.push_back({b, x, y});
    return true;
  }
  uint16_t *buf_ = nullptr;
  int w_ = 0, h_ = 0;
  uint16_t color_ = TFT_WHITE;
  const FakeFont *font_ = nullptr;
};

namespace m5 { enum class pin_name_t { sd_spi_sclk, sd_spi_miso, sd_spi_mosi, sd_spi_ss }; }

struct FakePower {
  int level = 80, mv = 3900;
  int getType() const { return 1; }
  int getBatteryLevel() const { return level; }
  int isCharging() const { return 2; }
  int getBatteryVoltage() const { return mv; }
};
struct FakeM5 {
  struct Config {};
  FakeDisplay Display;
  FakePower Power;
  Config config() const { return Config(); }
  int getBoard() const { return 24; }
  bool hasSD() const { return true; }
  int getPin(m5::pin_name_t p) const { static const int v[] = {40, 39, 14, 12}; return v[(int)p]; }
};
inline FakeM5 M5;
