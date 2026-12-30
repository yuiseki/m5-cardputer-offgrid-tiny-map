#pragma once
#include "WiFiClient.h"

class WiFiClientSecure : public WiFiClient {
 public:
  bool secure() const override { return true; }
  void setInsecure() {}
};
