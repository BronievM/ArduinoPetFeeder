#pragma once
#include <string>
#include <map>
#include <vector>
#include <type_traits>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <ctime>
#include <cstring>

class String {
 public:
  std::string s;
  String() {}
  String(const char* c) : s(c ? c : "") {}
  String(const std::string& x) : s(x) {}
  String(char c) : s(1, c) {}
  template <class T, typename std::enable_if<std::is_integral<T>::value && !std::is_same<T, char>::value, int>::type = 0>
  String(T v, int = 10) : s(std::to_string(v)) {}
  template <class T, typename std::enable_if<std::is_floating_point<T>::value, int>::type = 0>
  String(T v, int dec = 2) { char b[64]; snprintf(b, sizeof b, "%.*f", dec, (double)v); s = b; }
  size_t length() const { return s.size(); }
  const char* c_str() const { return s.c_str(); }
  void reserve(size_t n) { s.reserve(n); }
  char operator[](size_t i) const { return i < s.size() ? s[i] : 0; }
  String& operator+=(const String& o) { s += o.s; return *this; }
  String& operator+=(const char* o) { s += o; return *this; }
  String& operator+=(char c) { s += c; return *this; }
  String operator+(const String& o) const { return String(s + o.s); }
  String operator+(const char* o) const { return String(s + o); }
  bool operator==(const String& o) const { return s == o.s; }
  bool operator==(const char* o) const { return s == o; }
  bool operator!=(const String& o) const { return s != o.s; }
  bool operator!=(const char* o) const { return s != o; }
  void trim() {
    size_t a = s.find_first_not_of(" \t\r\n"); if (a == std::string::npos) { s.clear(); return; }
    size_t b = s.find_last_not_of(" \t\r\n"); s = s.substr(a, b - a + 1);
  }
  bool startsWith(const String& p) const { return s.compare(0, p.s.size(), p.s) == 0; }
  bool endsWith(const String& p) const { return s.size() >= p.s.size() && s.compare(s.size() - p.s.size(), p.s.size(), p.s) == 0; }
  String substring(size_t from, size_t to = std::string::npos) const {
    if (from >= s.size()) return String();
    return String(to == std::string::npos ? s.substr(from) : s.substr(from, to - from));
  }
  int indexOf(const String& p, size_t from = 0) const { auto r = s.find(p.s, from); return r == std::string::npos ? -1 : (int)r; }
  int indexOf(char c, size_t from = 0) const { auto r = s.find(c, from); return r == std::string::npos ? -1 : (int)r; }
  int lastIndexOf(char c) const { auto r = s.rfind(c); return r == std::string::npos ? -1 : (int)r; }
  void replace(char a, char b) { for (auto& ch : s) if (ch == a) ch = b; }
  void toLowerCase() { for (auto& ch : s) ch = (char)tolower((unsigned char)ch); }
  long toInt() const { return atol(s.c_str()); }
  float toFloat() const { return (float)atof(s.c_str()); }
};
inline String operator+(const char* a, const String& b) { return String(std::string(a) + b.s); }

inline uint32_t g_millis = 0;
inline uint32_t millis() { return g_millis; }
inline void delay(unsigned ms) { g_millis += ms; }
inline void yield() {}
inline bool setCpuFrequencyMhz(uint32_t) { return true; }
inline int g_digitalReadValue = 0;
constexpr int INPUT_PULLUP = 2, OUTPUT = 1, LOW = 0, HIGH = 1;
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
inline int digitalRead(int) { return g_digitalReadValue; }
struct SerialStub {
  void printf(const char* f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); }
  void println(const char* s) { puts(s); }
  void begin(int) {}
};
inline SerialStub Serial;
