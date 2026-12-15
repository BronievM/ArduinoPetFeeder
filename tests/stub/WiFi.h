#pragma once
#include "Arduino.h"
#define WL_CONNECTED 3
inline int g_restarts = 0;
inline uint32_t g_freeHeap = 200000;
#define WIFI_STA 1
inline int g_wifiBegins = 0;
struct IPStub { String toString() const { return "192.168.1.50"; } };
struct WiFiStub { IPStub localIP() { return IPStub(); } int status() { return 3; } int RSSI() { return -60; } void mode(int) {} void disconnect() {} void begin(const char*, const char*) { g_wifiBegins++; } };
inline WiFiStub WiFi;
struct EspStub { void restart() { g_restarts++; } uint32_t getFreeHeap() { return g_freeHeap; } };
inline EspStub ESP;
