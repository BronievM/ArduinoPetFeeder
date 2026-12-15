#include "webhook.h"
#include "controller.h"
#include "events.h"
#include "crypto.h"
#include "tls.h"
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <time.h>

namespace Webhook {

static bool on = false;
static String urlStr, secretStr;
static int telMin = 0;
static uint32_t nextTry = 0, nextTelemetry = 0;
static int failures = 0;
static Stats st;

static void save() {
  Preferences pr;
  if (pr.begin("hook", false)) {
    pr.putString("url", urlStr);
    pr.putString("secret", secretStr);
    pr.putBool("on", on);
    pr.putInt("tel", telMin);
    pr.end();
  }
}

void begin() {
  Preferences pr;
  if (pr.begin("hook", false)) {
    urlStr = pr.getString("url", "");
    secretStr = pr.getString("secret", "");
    on = pr.getBool("on", false);
    telMin = pr.getInt("tel", 0);
    pr.end();
  }
  if (secretStr.length() == 0) { secretStr = Crypto::randomHex(16); save(); }
  nextTelemetry = millis() + (uint32_t)telMin * 60000UL;
}

bool enabled() { return on; }
String url() { return urlStr; }
String secret() { return secretStr; }
int telemetryMinutes() { return telMin; }
Stats stats() { return st; }

void setEnabled(bool v) {
  if (v && !on) Events::markAllDelivered();       // не заливаємо сервер старими подіями
  on = v;
  failures = 0;
  nextTry = 0;
  save();
}

String regenerateSecret() { secretStr = Crypto::randomHex(16); save(); return secretStr; }

void setTelemetryMinutes(int m) {
  telMin = m < 0 ? 0 : m;
  nextTelemetry = millis() + (uint32_t)telMin * 60000UL;
  save();
}

static bool isPrivateHost(const String& host) {
  if (host.startsWith("10.") || host.startsWith("192.168.") || host.startsWith("127.")) return true;
  if (host.startsWith("172.")) {
    int dot = host.indexOf('.', 4);
    int second = host.substring(4, dot < 0 ? host.length() : dot).toInt();
    if (second >= 16 && second <= 31) return true;
  }
  return host.endsWith(".local") || host.indexOf('.') < 0;       // «homeserver» без крапки — локальна назва
}

bool validateUrl(const String& u, String& err) {
  if (u.length() < 10 || u.length() > 200) { err = "довжина URL 10–200 символів"; return false; }
  for (size_t i = 0; i < u.length(); i++) if (u[i] <= ' ' || u[i] == '"' || u[i] == '\\') { err = "у URL є пробіл чи недопустимий символ"; return false; }
  bool https = u.startsWith("https://");
  bool http = u.startsWith("http://");
  if (!https && !http) { err = "URL має починатися з https:// (або http:// для локальної мережі)"; return false; }
  String rest = u.substring(https ? 8 : 7);
  int end = rest.length();
  for (int i = 0; i < (int)rest.length(); i++) if (rest[i] == '/' || rest[i] == ':' || rest[i] == '?') { end = i; break; }
  String host = rest.substring(0, end);
  if (host.length() == 0) { err = "немає адреси сервера"; return false; }
  if (http && !isPrivateHost(host)) { err = "http дозволено лише для локальних адрес; для інтернету потрібен https://"; return false; }
  return true;
}

bool setUrl(const String& u, String& err) {
  if (!validateUrl(u, err)) return false;
  urlStr = u;
  failures = 0;
  nextTry = 0;
  save();
  return true;
}

static int post(const String& body, uint32_t eventId) {
  String ts = String((uint32_t)time(nullptr));
  String signed_ = ts + "." + body;
  uint8_t mac[32];
  Crypto::hmacSha256((const uint8_t*)secretStr.c_str(), secretStr.length(), (const uint8_t*)signed_.c_str(), signed_.length(), mac);

  WiFiClientSecure sclient;
  WiFiClient plain;
  HTTPClient http;
  http.setTimeout(4000);
  bool ok;
  if (urlStr.startsWith("https://")) { Tls::configure(sclient, Tls::GROUP_WEBHOOK); ok = http.begin(sclient, urlStr); }   // без кореня — як раніше: підпис HMAC гарантує автентичність
  else ok = http.begin(plain, urlStr);
  if (!ok) return -1;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Feeder-Event", String(eventId));
  http.addHeader("X-Feeder-Timestamp", ts);
  http.addHeader("X-Feeder-Signature", "sha256=" + Crypto::hex(mac, 32));
  int code = http.POST(body);
  http.end();
  return code;
}

static void pushTelemetry() {
  String f = "\"rssi\":" + String(WiFi.RSSI()) + ",\"free_heap\":" + String((unsigned long)ESP.getFreeHeap()) +
             ",\"feeds_today\":" + String(Controller::feedsToday());
  float bowl;
  if (Controller::readScale(bowl, 3)) f += ",\"bowl_g\":" + String(bowl, 1);
  HopperInfo h = Controller::hopper();
  if (h.known) f += ",\"hopper_percent\":" + String(h.percent) + ",\"hopper_g\":" + String(h.remainingG, 0);
  Events::push("telemetry", f);
}

void tick() {
  if (!on || urlStr.length() == 0 || WiFi.status() != WL_CONNECTED) return;
  uint32_t now = millis();

  if (telMin > 0 && (int32_t)(now - nextTelemetry) >= 0) {
    pushTelemetry();
    nextTelemetry = now + (uint32_t)telMin * 60000UL;
  }

  if ((int32_t)(now - nextTry) < 0) return;
  String json;
  uint32_t id;
  if (!Events::nextPending(json, id)) return;

  int code = post(json, id);
  st.lastCode = code;
  if (code >= 200 && code < 300) {
    Events::markDelivered(id);
    st.sent++;
    failures = 0;
    nextTry = now + 200;                          // наступну — майже одразу
  } else {
    st.failed++;
    failures++;
    uint32_t backoff = 30000UL << (failures > 5 ? 5 : failures - 1);   // 30 с → 15 хв
    nextTry = now + (backoff > 900000UL ? 900000UL : backoff);
  }
}

bool sendTest(String& err) {
  if (urlStr.length() == 0) { err = "URL не задано"; return false; }
  if (WiFi.status() != WL_CONNECTED) { err = "немає Wi-Fi"; return false; }
  String body = "{\"id\":0,\"t\":" + String((uint32_t)time(nullptr)) + ",\"type\":\"test\",\"message\":\"перевірка зв'язку\"}";
  int code = post(body, 0);
  st.lastCode = code;
  if (code >= 200 && code < 300) return true;
  err = code > 0 ? "сервер відповів " + String(code) : String("немає з'єднання");
  return false;
}

}  // namespace Webhook
