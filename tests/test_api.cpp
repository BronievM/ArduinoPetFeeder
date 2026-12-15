// Тест API для скриптів: журнал подій, HTTP-ядро (токени, права, ліміт спроб, подача) і вебхук (підпис, черга, повтори)
#include "Arduino.h"
#include "Preferences.h"
#include "hw_stubs.h"
#include "settings.h"
#include "config.h"
#include "controller.h"
#include "schedule.h"
#include "events.h"
#include "crypto.h"
#include "api_core.h"
#include "webhook.h"
#include "HTTPClient.h"
#include <cstdlib>
#include <cstdio>
#include <fstream>

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { printf("  ПРОВАЛ рядок %d: %s\n", __LINE__, #c); fails++; } } while (0)
static bool has(const String& s, const char* sub) { return s.s.find(sub) != std::string::npos; }

// чи є рядок синтаксично коректним JSON (перевіряє справжній парсер Python)
static bool validJson(const String& s) {
  FILE* f = fopen("/tmp/api_test.json", "wb"); fwrite(s.s.data(), 1, s.s.size(), f); fclose(f);
  return system("python3 -c \"import json;json.load(open('/tmp/api_test.json',encoding='utf-8'))\" >/dev/null 2>&1") == 0;
}
// незалежний HMAC-SHA256 (Python) для звірки підпису вебхука
static std::string pyHmac(const std::string& key, const std::string& msg) {
  { std::ofstream k("/tmp/hm_key", std::ios::binary); k << key; std::ofstream m("/tmp/hm_msg", std::ios::binary); m << msg; }
  FILE* p = popen("python3 -c \"import hmac,hashlib;print(hmac.new(open('/tmp/hm_key','rb').read(),open('/tmp/hm_msg','rb').read(),hashlib.sha256).hexdigest())\"", "r");
  char buf[128] = {0}; if (p) { fgets(buf, sizeof buf, p); pclose(p); }
  std::string r = buf; while (!r.empty() && (r.back() == '\n' || r.back() == '\r')) r.pop_back(); return r;
}

static ApiResponse call(const char* method, const char* path, const std::string& token = "", const char* query = "") {
  ApiRequest r; r.method = method; r.path = path; r.query = query;
  if (!token.empty()) r.auth = String("Bearer ") + token.c_str();
  return ApiCore::handle(r);
}
static int g_hookCalls = 0;
static void onFeed(const FeedResult&) { g_hookCalls++; }

int main() {
  g_millis = 100000;
  prefs.begin("feeder", false);
  Schedule::load();

  printf("1) журнал подій: порядок, since/limit, екранування, переповнення\n");
  Events::push("a", "\"x\":1");
  Events::push("b", "\"s\":\"Аня \\\"Анна\\\"\\nрядок\"");   // вже екрановано викликачем
  Events::push("c", "\"s\":\"" + Events::esc("лапки \" і \\ і\nперенос") + "\"");
  { String j = Events::since(0, 50); CHECK(validJson(j) && has(j, "\"type\":\"a\"") && has(j, "\"type\":\"c\"") && has(j, "\"last_id\":3")); }
  { String j = Events::since(2, 50); CHECK(validJson(j) && !has(j, "\"type\":\"b\"") && has(j, "\"type\":\"c\"")); }
  { String j = Events::since(0, 1); CHECK(validJson(j) && has(j, "\"type\":\"a\"") && !has(j, "\"type\":\"b\"")); }
  for (int i = 0; i < 40; i++) Events::push("n", "\"i\":" + String(i));
  { String j = Events::since(0, 50); CHECK(validJson(j)); size_t pos = 0; int n = 0; while ((pos = j.s.find("\"type\":\"n\"", pos)) != std::string::npos) { n++; pos++; } CHECK(n == 32); }   // лише останні 32
  { String j; uint32_t id; CHECK(Events::nextPending(j, id) && id == Events::lastId() - 31 && Events::droppedCount() > 0); }
  Events::markAllDelivered();
  { String j; uint32_t id; CHECK(!Events::nextPending(j, id)); }

  printf("2) токени: створюються, різні, за замовчуванням API вимкнено\n");
  ApiCore::begin();
  CHECK(ApiCore::readToken().length() == 32 && ApiCore::controlToken().length() == 32 && ApiCore::readToken() != ApiCore::controlToken());
  CHECK(!ApiCore::enabled() && call("GET", "/api/v1/status").status == 503);
  ApiCore::setEnabled(true);
  const std::string RT = ApiCore::readToken().c_str(), CT = ApiCore::controlToken().c_str();
  ApiCore::setFeedHook(onFeed);

  printf("3) авторизація й права\n");
  CHECK(call("GET", "/api/v1/ping").status == 200 && has(call("GET", "/api/v1/ping").body, "\"ok\":true"));       // ping без токена
  CHECK(call("GET", "/api/v1/status").status == 401);
  CHECK(call("GET", "/api/v1/status", "wrong").status == 401);
  { ApiRequest r; r.method = "GET"; r.path = "/api/v1/status"; r.auth = String(RT.c_str()); CHECK(ApiCore::handle(r).status == 401); }   // без слова Bearer
  { ApiResponse r = call("GET", "/api/v1/status", RT); CHECK(r.status == 200 && validJson(r.body)); }
  { ApiResponse r = call("GET", "/api/v1/status", CT); CHECK(r.status == 200); }
  CHECK(call("POST", "/api/v1/feed", RT).status == 403);                                                           // токен читання не годує
  CHECK(call("GET", "/api/v1/feed", CT).status == 405 && call("POST", "/api/v1/status", CT).status == 405);
  CHECK(call("GET", "/api/v1/nothing", RT).status == 404 && call("GET", "/x", RT).status == 404);

  printf("4) status: всі ключові поля, коректний JSON, нічого зайвого (секретів немає)\n");
  hw.reset(); hw.bowl = 12.5f;
  { ApiResponse r = call("GET", "/api/v1/status", RT);
    CHECK(validJson(r.body) && has(r.body, "\"version\":") && has(r.body, "\"bowl_g\":12.5") && has(r.body, "\"hopper\":{") && has(r.body, "\"portion\":{")
          && has(r.body, "\"modules\":{\"rtc\":\"ok\",\"scale\":\"ok\",\"sonar\":\"absent\"}") && has(r.body, "\"feeds_today\":"));
    CHECK(!has(r.body, RT.c_str()) && !has(r.body, CT.c_str()) && !has(r.body, "TESTTOKEN") && !has(r.body, "password")); }
  hw.scaleUser = false;
  { ApiResponse r = call("GET", "/api/v1/status", RT); CHECK(validJson(r.body) && has(r.body, "\"bowl_g\":null") && has(r.body, "\"scale\":\"off\"")); }
  hw.scaleUser = true;
  { Schedule::add(8, 0); Schedule::add(20, 0); ApiResponse r = call("GET", "/api/v1/schedule", RT); CHECK(validJson(r.body) && has(r.body, "\"08:00\"") && has(r.body, "\"20:00\"")); }

  printf("5) подача через API: успіх, подія, хук (повідомлення в Telegram), кулдаун, миска, force\n");
  hw.reset(); hw.bowl = 0; hw.bowlAfter = 24; cfg.bowlSkipG = 0; g_millis += 60000; g_hookCalls = 0;
  uint32_t before = Events::lastId();
  { ApiResponse r = call("POST", "/api/v1/feed", CT); CHECK(r.status == 200 && validJson(r.body) && has(r.body, "\"ok\":true") && has(r.body, "\"delta_g\":24")); }
  CHECK(hw.motorStarts == 1 && g_hookCalls == 1);
  { String ev = Events::since(before, 5); CHECK(validJson(ev) && has(ev, "\"type\":\"feed\"") && has(ev, "\"actor\":\"api\"") && has(ev, "\"source\":\"manual\"") && has(ev, "\"delta_g\":24.0")); }
  { ApiResponse r = call("POST", "/api/v1/feed", CT); CHECK(r.status == 429 && validJson(r.body) && has(r.body, "cooldown") && has(r.body, "retry_after_s")); }
  CHECK(hw.motorStarts == 1);                                                                                      // другий раз мотор не крутився
  g_millis += 60000; hw.fed = false; cfg.bowlSkipG = 20; hw.bowl = 45; hw.bowlAfter = 69;
  { ApiResponse r = call("POST", "/api/v1/feed", CT); CHECK(r.status == 409 && validJson(r.body) && has(r.body, "bowl_not_empty") && has(r.body, "\"bowl_g\":45")); }
  CHECK(hw.motorStarts == 1);
  { ApiResponse r = call("POST", "/api/v1/feed", CT, "force=1"); CHECK(r.status == 200); }
  CHECK(hw.motorStarts == 2 && g_hookCalls == 2);
  g_millis += 60000; hw.fed = false; hw.motorOk = false; cfg.bowlSkipG = 0;
  { ApiResponse r = call("POST", "/api/v1/feed", CT); CHECK(r.status == 500 && has(r.body, "motor")); }
  hw.motorOk = true; cfg.bowlSkipG = 0;

  printf("6) events через API: since, limit\n");
  { ApiResponse r = call("GET", "/api/v1/events", RT, "since=0&limit=3"); CHECK(r.status == 200 && validJson(r.body)); }
  { String last = String(Events::lastId()); ApiResponse r = call("GET", "/api/v1/events", RT, (String("since=") + last).c_str()); CHECK(validJson(r.body) && has(r.body, "\"events\":[]")); }
  CHECK(ApiCore::queryArg("a=1&since=42&b=x", "since") == "42" && ApiCore::queryArg("a=1", "since") == "" && ApiCore::queryArg("since=7", "since") == "7");

  printf("7) добір токена: після 10 хибних спроб навіть правильний токен чекає хвилину\n");
  g_millis += 120000;
  for (int i = 0; i < 10; i++) CHECK(call("GET", "/api/v1/status", "guess" + std::to_string(i)).status == 401);
  CHECK(call("GET", "/api/v1/status", "guess11").status == 429 && call("GET", "/api/v1/status", RT).status == 429);
  g_millis += 61000;
  CHECK(call("GET", "/api/v1/status", RT).status == 200);

  printf("8) перегенерація токенів і збереження після перезавантаження\n");
  ApiCore::regenerateTokens();
  CHECK(call("GET", "/api/v1/status", RT).status == 401 && call("GET", "/api/v1/status", ApiCore::readToken().c_str()).status == 200);
  std::string RT2 = ApiCore::readToken().c_str(); ApiCore::begin();
  CHECK(ApiCore::readToken() == String(RT2.c_str()) && ApiCore::enabled());
  ApiCore::setEnabled(false); CHECK(call("GET", "/api/v1/status", RT2).status == 503); ApiCore::setEnabled(true);

  printf("9) вебхук: перевірка URL\n");
  String e;
  CHECK(Webhook::validateUrl("https://analytics.example.com/hook", e));
  CHECK(Webhook::validateUrl("http://192.168.1.10:8000/hook", e) && Webhook::validateUrl("http://10.0.0.5/x", e) && Webhook::validateUrl("http://172.20.1.1/x", e));
  CHECK(Webhook::validateUrl("http://homeserver:5000/hook", e) && Webhook::validateUrl("http://nas.local/hook", e));
  CHECK(!Webhook::validateUrl("http://example.com/hook", e) && has(e, "https"));
  CHECK(!Webhook::validateUrl("http://172.32.0.1/x", e) && !Webhook::validateUrl("ftp://server/x", e) && !Webhook::validateUrl("https:///path", e));
  CHECK(!Webhook::validateUrl("https://a b.example.com/x", e) && !Webhook::validateUrl("https://x.com/\"", e) && !Webhook::validateUrl("short", e));

  printf("10) вебхук: доставка, підпис (звірка з Python), порядок, лише нові події\n");
  Webhook::begin();
  CHECK(Webhook::secret().length() == 32 && !Webhook::enabled());
  CHECK(Webhook::setUrl("https://analytics.example.com/hook", e));
  g_net.reset(); Events::push("old", "\"k\":1");                     // подія ДО ввімкнення — не має піти
  Webhook::setEnabled(true);
  g_millis += 1000; Webhook::tick(); CHECK(g_net.postBodies.empty());
  Events::push("feed", "\"ok\":true"); Events::push("hopper_alert", "\"percent\":9");
  g_millis += 1000; Webhook::tick(); g_millis += 1000; Webhook::tick(); g_millis += 1000; Webhook::tick();
  CHECK(g_net.postBodies.size() == 2 && has(g_net.postBodies[0], "\"type\":\"feed\"") && has(g_net.postBodies[1], "\"type\":\"hopper_alert\""));
  CHECK(validJson(g_net.postBodies[0]) && !has(g_net.postBodies[0], "\"type\":\"old\""));
  { auto& h = g_net.postHeaders[0];
    std::string sig = "sha256=" + pyHmac(Webhook::secret().c_str(), h["X-Feeder-Timestamp"] + "." + g_net.postBodies[0]);
    CHECK(h["X-Feeder-Signature"] == sig && h["Content-Type"] == "application/json" && !h["X-Feeder-Event"].empty()); }
  CHECK(g_net.url == "https://analytics.example.com/hook" && Webhook::stats().sent == 2);

  printf("11) вебхук: збій сервера → повтор із паузою, події не губляться й ідуть по порядку\n");
  g_net.postBodies.clear(); g_net.postCode = 503;
  Events::push("feed", "\"n\":1"); Events::push("feed", "\"n\":2");
  g_millis += 1000; Webhook::tick();
  CHECK(g_net.postBodies.size() == 1 && Webhook::stats().failed == 1);                 // одна спроба
  g_millis += 5000; Webhook::tick(); CHECK(g_net.postBodies.size() == 1);              // ще в паузі (30 с)
  g_millis += 30000; Webhook::tick(); CHECK(g_net.postBodies.size() == 2);             // друга спроба тієї ж події
  CHECK(g_net.postBodies[0] == g_net.postBodies[1]);
  g_net.postCode = 200; g_net.postBodies.clear();
  g_millis += 70000; Webhook::tick(); g_millis += 1000; Webhook::tick();
  CHECK(g_net.postBodies.size() == 2 && has(g_net.postBodies[0], "\"n\":1") && has(g_net.postBodies[1], "\"n\":2"));

  printf("12) вебхук: телеметрія за розкладом і тест зв'язку\n");
  g_net.postBodies.clear();
  Webhook::setTelemetryMinutes(5);
  g_millis += 4 * 60000; Webhook::tick(); CHECK(g_net.postBodies.empty());
  g_millis += 90000; Webhook::tick(); g_millis += 1000; Webhook::tick();
  CHECK(g_net.postBodies.size() == 1 && has(g_net.postBodies[0], "\"type\":\"telemetry\"") && has(g_net.postBodies[0], "\"rssi\":") && has(g_net.postBodies[0], "\"bowl_g\":") && validJson(g_net.postBodies[0]));
  Webhook::setTelemetryMinutes(0);
  { String err; CHECK(Webhook::sendTest(err)); g_net.postCode = 500; CHECK(!Webhook::sendTest(err) && has(err, "500")); g_net.postCode = 200; }
  { String old = Webhook::secret(); String nw = Webhook::regenerateSecret(); CHECK(old != nw && nw.length() == 32); }
  Webhook::setEnabled(false); g_net.postBodies.clear(); Events::push("feed", ""); g_millis += 5000; Webhook::tick(); CHECK(g_net.postBodies.empty());

  printf("\n%d перевірок, провалів: %d\n", checks, fails);
  return fails != 0;
}
