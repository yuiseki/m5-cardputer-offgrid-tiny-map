#pragma once
#include "WiFiClient.h"

enum { WIFI_STA = 1 };
enum wl_status_t { WL_IDLE_STATUS = 0, WL_CONNECTED = 3, WL_DISCONNECTED = 6 };
enum WiFiEvent_t { ARDUINO_EVENT_WIFI_STA_DISCONNECTED = 5 };
struct WiFiEventInfo_t { struct { uint8_t reason; } wifi_sta_disconnected; };

namespace fake {
struct Ap { std::string ssid, pass, bssid; int rssi; };
inline std::vector<Ap> aps;            // what is on the air right now
inline int wifiBegins = 0;
}  // namespace fake

class FakeWiFi {
 public:
  struct Ip { String toString() const { return String("192.0.2.7"); } };
  void onEvent(void (*cb)(WiFiEvent_t, WiFiEventInfo_t)) { cb_ = cb; }
  void mode(int) {}
  void setSleep(bool) {}
  void disconnect() { st_ = WL_DISCONNECTED; cur_ = ""; }
  // Scanning drops the connection, which is why :wigle has to reconnect.
  int scanNetworks() { disconnect(); scan_ = fake::aps; return (int)scan_.size(); }
  void scanDelete() { scan_.clear(); }
  void begin(const char *ssid, const char *pass) {
    fake::wifiBegins++;
    disconnect();
    for (auto &a : fake::aps)
      if (a.ssid == ssid && a.pass == pass) { st_ = WL_CONNECTED; cur_ = ssid; return; }
    if (cb_) cb_(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, WiFiEventInfo_t{{15}});
  }
  wl_status_t status() const { return st_; }
  String SSID() const { return String(cur_); }
  String SSID(int i) const { return in(i) ? String(scan_[(size_t)i].ssid) : String(); }
  String BSSIDstr(int i) const { return in(i) ? String(scan_[(size_t)i].bssid) : String(); }
  int RSSI(int i) const { return in(i) ? scan_[(size_t)i].rssi : 0; }
  Ip localIP() const { return Ip(); }

 private:
  bool in(int i) const { return i >= 0 && (size_t)i < scan_.size(); }
  std::vector<fake::Ap> scan_;
  wl_status_t st_ = WL_IDLE_STATUS;
  std::string cur_;
  void (*cb_)(WiFiEvent_t, WiFiEventInfo_t) = nullptr;
};
inline FakeWiFi WiFi;
