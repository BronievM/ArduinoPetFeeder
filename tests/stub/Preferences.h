#pragma once
#include "Arduino.h"
inline std::map<std::string, std::map<std::string, long long>> g_nvs;
inline std::map<std::string, std::map<std::string, std::string>> g_nvs_s;
inline std::map<std::string, std::map<std::string, float>> g_nvs_f;
class Preferences {
  std::string ns;
 public:
  bool begin(const char* n, bool ro = false) {
    if (ro && !g_nvs.count(n) && !g_nvs_s.count(n) && !g_nvs_f.count(n)) return false;
    ns = n; return true;
  }
  void end() {}
  void clear() { g_nvs[ns].clear(); g_nvs_s[ns].clear(); g_nvs_f[ns].clear(); }
  bool remove(const char* k) { g_nvs[ns].erase(k); g_nvs_s[ns].erase(k); g_nvs_f[ns].erase(k); return true; }
  uint32_t getUInt(const char* k, uint32_t d = 0) { auto& m = g_nvs[ns]; return m.count(k) ? (uint32_t)m[k] : d; }
  size_t putUInt(const char* k, uint32_t v) { g_nvs[ns][k] = v; return 4; }
  int getInt(const char* k, int d = 0) { auto& m = g_nvs[ns]; return m.count(k) ? (int)m[k] : d; }
  size_t putInt(const char* k, int v) { g_nvs[ns][k] = v; return 4; }
  int32_t getLong(const char* k, int32_t d = 0) { auto& m = g_nvs[ns]; return m.count(k) ? (int32_t)m[k] : d; }
  size_t putLong(const char* k, int32_t v) { g_nvs[ns][k] = v; return 4; }
  bool getBool(const char* k, bool d = false) { auto& m = g_nvs[ns]; return m.count(k) ? m[k] != 0 : d; }
  size_t putBool(const char* k, bool v) { g_nvs[ns][k] = v; return 1; }
  float getFloat(const char* k, float d = 0) { auto& m = g_nvs_f[ns]; return m.count(k) ? m[k] : d; }
  size_t putFloat(const char* k, float v) { g_nvs_f[ns][k] = v; return 4; }
  String getString(const char* k, String d = String()) { auto& m = g_nvs_s[ns]; return m.count(k) ? String(m[k]) : d; }
  size_t putString(const char* k, const String v) { g_nvs_s[ns][k] = v.s; return v.length(); }
};
