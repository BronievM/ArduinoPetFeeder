#include "credentials.h"
#include "secrets.h"
#include <Preferences.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>

namespace Credentials {

static String ssid, pass, token, owner;
static WebServer* portalServer = nullptr;
static DNSServer* portalDns = nullptr;
static bool portalRunning = false;

static void saveWifi(const String& newSsid, const String& newPass) {
  ssid = newSsid;
  pass = newPass;
  Preferences pr;
  if (pr.begin("creds", false)) {
    pr.putString("ssid", ssid);
    pr.putString("pass", pass);
    pr.putBool("portal", true);
    pr.end();
  }
}

// compiled непорожнє → воно головніше й запам'ятовується; порожнє → беремо збережене.
static String resolve(Preferences* pr, const char* key, const char* compiled) {
  String c = compiled ? compiled : "";
  if (!pr) return c;
  if (c.length() > 0) {
    if (pr->getString(key, "") != c) pr->putString(key, c);
    return c;
  }
  return pr->getString(key, "");
}

void beginWith(const char* s, const char* p, const char* t, const char* o) {
  Preferences pr;
  bool ok = pr.begin("creds", false);
  Preferences* prp = ok ? &pr : nullptr;
  bool portalConfigured = ok && pr.getBool("portal", false);
  ssid  = portalConfigured ? pr.getString("ssid", "") : resolve(prp, "ssid", s);
  pass  = portalConfigured ? pr.getString("pass", "") : resolve(prp, "pass", p);
  token = resolve(prp, "token", t);
  owner = resolve(prp, "owner", o);
  if (ok) pr.end();
}

void begin() {
  beginWith(WIFI_SSID, WIFI_PASSWORD, BOT_TOKEN, ALLOWED_CHAT_ID);
  if (!complete()) Serial.println("[creds] УВАГА: не всі секрети відомі — заповни secrets.h і прошивай кабелем");
}

String wifiSsid()     { return ssid; }
String wifiPassword() { return pass; }
String botToken()     { return token; }
String ownerChatId()  { return owner; }
bool   complete()     { return ssid.length() && token.length() && owner.length(); }   // Wi-Fi без пароля буває

void startCaptivePortal() {
  if (portalRunning) return;

  WiFi.disconnect();
  WiFi.mode(WIFI_AP);
  String apName = "AutoFeeder-Setup";
  uint64_t mac = ESP.getEfuseMac();
  apName += "-";
  apName += String((uint32_t)(mac & 0xFFFF), HEX);
  apName.toUpperCase();
  WiFi.softAP(apName.c_str());

  portalDns = new DNSServer();
  portalDns->start(53, "*", WiFi.softAPIP());

  portalServer = new WebServer(80);
  portalServer->on("/", HTTP_GET, []() {
    String html =
      "<html><head><meta charset='utf-8'><meta name='viewport' "
      "content='width=device-width,initial-scale=1'><title>AutoFeeder Wi-Fi</title>"
      "<style>body{font-family:sans-serif;max-width:420px;margin:30px auto;padding:16px}"
      "input,button{box-sizing:border-box;width:100%;font-size:18px;padding:12px;margin:8px 0}"
      "button{cursor:pointer}</style></head><body>"
      "<h2>Налаштування Wi-Fi</h2>"
      "<form method='POST' action='/save'>"
      "<label>Назва мережі (SSID)</label>"
      "<input name='ssid' maxlength='32' required>"
      "<label>Пароль Wi-Fi</label>"
      "<input name='pass' type='password' maxlength='64'>"
      "<button type='submit'>Підключити</button></form>"
      "<p>Після збереження пристрій перезавантажить Wi-Fi-підключення.</p>"
      "</body></html>";
    portalServer->send(200, "text/html; charset=utf-8", html);
  });
  portalServer->on("/save", HTTP_POST, []() {
    String newSsid = portalServer->arg("ssid");
    String newPass = portalServer->arg("pass");
    newSsid.trim();
    if (!newSsid.length()) {
      portalServer->send(400, "text/plain", "SSID cannot be empty");
      return;
    }
    saveWifi(newSsid, newPass);
    portalServer->send(200, "text/html; charset=utf-8",
      "<html><body><h2>Дані збережено</h2>"
      "<p>Пристрій підключається до мережі. Точку доступу буде вимкнено.</p></body></html>");

    portalDns->stop();
    delete portalDns;
    portalDns = nullptr;
    portalServer->stop();
    delete portalServer;
    portalServer = nullptr;
    portalRunning = false;
    WiFi.disconnect();
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), pass.c_str());
  });
  portalServer->onNotFound([]() {
    portalServer->sendHeader("Location", "/", true);
    portalServer->send(302, "text/plain", "");
  });
  portalServer->begin();
  portalRunning = true;
  Serial.println("[wifi] Captive portal started");
  Serial.print("[wifi] AP SSID: ");
  Serial.println(apName);
}

void portalTick() {
  if (!portalRunning) return;
  if (portalDns) portalDns->processNextRequest();
  if (portalServer) portalServer->handleClient();
}

bool portalActive() { return portalRunning; }

}  // namespace Credentials
