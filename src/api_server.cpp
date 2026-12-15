#include "api_server.h"
#include "api_core.h"
#include "config.h"
#include <WebServer.h>
#include <WiFi.h>

namespace Api {

static WebServer* server = nullptr;

static void onRequest() {
  ApiRequest rq;
  HTTPMethod m = server->method();
  rq.method = (m == HTTP_GET) ? "GET" : (m == HTTP_POST ? "POST" : "OTHER");
  rq.path = server->uri();
  String q;
  for (int i = 0; i < server->args(); i++) {
    if (i) q += "&";
    q += server->argName(i) + "=" + server->arg(i);
  }
  rq.query = q;
  rq.auth = server->header("Authorization");

  ApiResponse r = ApiCore::handle(rq);
  server->sendHeader("Cache-Control", "no-store");
  server->send(r.status, "application/json", r.body);
}

void tick() {
  bool want = ApiCore::enabled() && WiFi.status() == WL_CONNECTED;
  if (want && !server) {
    server = new WebServer(API_PORT);
    const char* keys[] = {"Authorization"};
    server->collectHeaders(keys, 1);
    server->onNotFound(onRequest);
    server->begin();
  } else if (!want && server) {
    server->stop();
    delete server;
    server = nullptr;
  }
  if (server) server->handleClient();
}

String baseUrl() { return "http://" + WiFi.localIP().toString() + ":" + String(API_PORT); }

}  // namespace Api
