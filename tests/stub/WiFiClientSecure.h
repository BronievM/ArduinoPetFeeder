#pragma once
#include "WiFi.h"
inline unsigned long g_handshakeTimeoutSeconds = 0;
struct WiFiClient {
  virtual ~WiFiClient() {}
  virtual int available() { return 0; }
  virtual size_t readBytes(uint8_t*, size_t) { return 0; }
};
struct WiFiClientSecure : WiFiClient {
  const char* ca = nullptr;                          // чи налаштовано перевірку сертифіката
  bool insecure = false; int stops = 0;
  void setInsecure() { insecure = true; ca = nullptr; }
  void setCACert(const char* pem) { ca = pem; insecure = false; }
  void setHandshakeTimeout(unsigned long seconds) { g_handshakeTimeoutSeconds = seconds; }
  void stop() { stops++; }
};
