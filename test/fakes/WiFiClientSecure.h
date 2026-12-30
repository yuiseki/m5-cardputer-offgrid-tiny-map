#pragma once
#include <vector>

#include "WiFiClient.h"
#include "mbedtls/platform.h"

// A session allocates as mbedTLS does: small state, two 16.7 KB record buffers,
// and a handshake that is freed again. Without the memory there is no connection.
class WiFiClientSecure : public WiFiClient {
 public:
  ~WiFiClientSecure() { stop(); }
  bool secure() const override { return true; }
  void setInsecure() {}
  bool handshake() override {
    stop();
    bool ok = true;
    auto get = [&](size_t n) { void *p = fake::tlsCalloc(1, n); if (p) held_.push_back(p); return p != nullptr; };
    for (int i = 0; i < 40; i++) ok = ok && get(150);
    ok = ok && get(16717) && get(16717) && get(9000);
    if (ok) { fake::tlsFree(held_.back()); held_.pop_back(); } else stop();
    return ok;
  }
  void stop() { for (void *p : held_) fake::tlsFree(p); held_.clear(); }

 private:
  std::vector<void *> held_;
};
