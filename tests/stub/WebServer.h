#pragma once
#include "WiFi.h"
enum HTTPMethod { HTTP_GET, HTTP_POST, HTTP_PUT };
struct WebServer {
  WebServer(int) {}
  void collectHeaders(const char**, int) {}
  void onNotFound(void (*)()) {}
  void begin() {}
  void stop() {}
  void handleClient() {}
  HTTPMethod method() { return HTTP_GET; }
  String uri() { return ""; }
  int args() { return 0; }
  String argName(int) { return ""; }
  String arg(int) { return ""; }
  String arg(const char*) { return ""; }
  String header(const char*) { return ""; }
  void sendHeader(const char*, const char*) {}
  void send(int, const char*, const String&) {}
};
