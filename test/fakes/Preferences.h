// NVS. Keeps the two limits that bite: 15-character names, and a read-only open
// of a namespace nobody has written yet fails (getters then return the default).
#pragma once
#include <map>

#include "Arduino.h"

namespace fake {
inline std::map<std::string, std::map<std::string, std::string>> nvs;
}

class Preferences {
 public:
  bool begin(const char *ns, bool readOnly = false) {
    check(ns);
    open_ = !(readOnly && !fake::nvs.count(ns));
    ro_ = readOnly;
    ns_ = ns;
    if (open_ && !readOnly) fake::nvs[ns_];
    return open_;
  }
  void end() { open_ = false; }
  bool clear() { if (!w()) return false; fake::nvs[ns_].clear(); return true; }
  bool isKey(const char *k) { check(k); return open_ && fake::nvs[ns_].count(k); }
  size_t putString(const char *k, const String &v) { return put(k, v.c_str()) ? v.length() : 0; }
  size_t putInt(const char *k, int32_t v) { return put(k, std::to_string(v)) ? 4 : 0; }
  int32_t getInt(const char *k, int32_t def = 0) { return isKey(k) ? (int32_t)strtol(fake::nvs[ns_][k].c_str(), nullptr, 10) : def; }
  size_t putUInt(const char *k, uint32_t v) { return put(k, std::to_string(v)) ? 4 : 0; }
  String getString(const char *k, const char *def = "") {
    return isKey(k) ? String(fake::nvs[ns_][k]) : String(def);
  }
  uint32_t getUInt(const char *k, uint32_t def = 0) {
    return isKey(k) ? (uint32_t)strtoul(fake::nvs[ns_][k].c_str(), nullptr, 10) : def;
  }

 private:
  static void check(const char *s) {
    if (strlen(s) > 15) { ::printf("FATAL NVS name longer than 15: %s\n", s); abort(); }
  }
  bool w() const { return open_ && !ro_; }
  bool put(const char *k, const std::string &v) {
    check(k);
    if (!w()) return false;
    fake::nvs[ns_][k] = v;
    return true;
  }
  bool open_ = false, ro_ = false;
  std::string ns_;
};
