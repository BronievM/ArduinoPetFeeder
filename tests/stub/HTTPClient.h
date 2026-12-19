#pragma once
#include "WiFiClientSecure.h"
enum followRedirects_t { HTTPC_DISABLE_FOLLOW_REDIRECTS, HTTPC_STRICT_FOLLOW_REDIRECTS, HTTPC_FORCE_FOLLOW_REDIRECTS };
// Імітація мережі: що «віддає сервер» і коли «зависає». Відповіді залежать від URL (для GitHub-перевірки).
struct FakeNet {
  int code = 200;
  long sizeHeader = -2;               // -2 = дорівнює data.size()
  std::vector<uint8_t> data;
  size_t chunk = 700;
  size_t stallAt = (size_t)-1;
  size_t closeAt = (size_t)-1;
  size_t pos = 0;
  std::string url;
  std::map<std::string, std::string> headers;       // що надіслав клієнт
  int32_t connectTimeout = 0;
  uint16_t readTimeout = 0;
  bool followed = false;
  int postCode = 200;                                // що відповідає сервер на POST
  std::vector<std::string> postBodies;
  std::vector<std::map<std::string, std::string>> postHeaders;
  void reset() { *this = FakeNet(); }
};
inline FakeNet g_net;
inline std::map<std::string, std::string> g_pages;   // URL → тіло (якщо задано, має пріоритет над data)
struct FakeStream : WiFiClient {
  int available() override {
    size_t lim = g_net.data.size();
    if (g_net.stallAt < lim) lim = g_net.stallAt;
    if (g_net.closeAt < lim) lim = g_net.closeAt;
    if (g_net.pos >= lim) return 0;
    size_t n = lim - g_net.pos;
    return (int)(n < g_net.chunk ? n : g_net.chunk);
  }
  size_t readBytes(uint8_t* b, size_t n) override {
    size_t a = (size_t)available();
    if (n > a) n = a;
    for (size_t i = 0; i < n; i++) b[i] = g_net.data[g_net.pos + i];
    g_net.pos += n;
    return n;
  }
};
inline FakeStream g_stream;
struct HTTPClient {
  void setTimeout(uint16_t timeout) { g_net.readTimeout = timeout; }
  void setConnectTimeout(int32_t timeout) { g_net.connectTimeout = timeout; }
  void setFollowRedirects(followRedirects_t f) { g_net.followed = (f != HTTPC_DISABLE_FOLLOW_REDIRECTS); }
  void addHeader(const String& k, const String& v) { g_net.headers[k.s] = v.s; }
  bool begin(WiFiClient&, const String& url) {
    g_net.url = url.s; g_net.pos = 0;
    auto it = g_pages.find(url.s);
    if (it != g_pages.end()) { g_net.data.assign(it->second.begin(), it->second.end()); g_net.code = 200; g_net.sizeHeader = -2; }
    return true;
  }
  int GET() { return g_net.code; }
  String getString() { return String(std::string(g_net.data.begin(), g_net.data.end())); }
  int getSize() { return g_net.sizeHeader == -2 ? (int)g_net.data.size() : (int)g_net.sizeHeader; }
  WiFiClient* getStreamPtr() { return &g_stream; }
  bool connected() { return g_net.pos < g_net.closeAt; }
  void end() {}
  int POST(const String& body) { g_net.postBodies.push_back(body.s); g_net.postHeaders.push_back(g_net.headers); return g_net.postCode; }
};
