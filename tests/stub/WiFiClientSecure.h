#pragma once
#include "WiFi.h"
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
  void stop() { stops++; }
};
