#pragma once
#include <memory>
#include "Arduino.h"
inline std::string toStr(const String& v) { return v.s; }
inline std::string toStr(const char* v) { return v; }
inline std::string toStr(bool v) { return v ? "true" : "false"; }
inline std::string toStr(int v) { return std::to_string(v); }
struct JV {
  std::shared_ptr<std::map<std::string, std::string>> m;
  std::string path;
  JV() : m(std::make_shared<std::map<std::string, std::string>>()) {}
  JV(std::shared_ptr<std::map<std::string, std::string>> mm, std::string p) : m(mm), path(p) {}
  template <class T> JV& operator=(const T& v) { (*m)[path] = toStr(v); return *this; }
  JV operator[](const char* k) { return JV(m, path.empty() ? k : path + "." + k); }
  JV createNestedObject(const char* k) { return (*this)[k]; }
};
typedef JV JsonObject;
struct DynamicJsonDocument : JV {
  DynamicJsonDocument(size_t) {}
  template <class T> T as() { return JV(m, ""); }
};
template <class T> const T& serialized(const T& x) { return x; }
inline String serialized(const char* x) { return String(x); }
