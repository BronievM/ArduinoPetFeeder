#include "api_core.h"
#include "controller.h"
#include "events.h"
#include "crypto.h"
#include "config.h"
#include "schedule.h"
#include "settings.h"
#include <Preferences.h>
#include <WiFi.h>

namespace ApiCore {

static String rToken, cToken;
static bool on = false;
static FeedHook hook = nullptr;

// захист від добору токена: більше 10 хибних спроб за хвилину → 429 до кінця хвилини
static uint32_t failWindowStart = 0;
static int failCount = 0;
static const int MAX_FAILS = 10;
static const uint32_t FAIL_WINDOW_MS = 60000;

void setFeedHook(FeedHook h) { hook = h; }
bool enabled() { return on; }
String readToken() { return rToken; }
String controlToken() { return cToken; }

static void save() {
  Preferences pr;
  if (pr.begin("api", false)) {
    pr.putString("rt", rToken);
    pr.putString("ct", cToken);
    pr.putBool("en", on);
    pr.end();
  }
}

void regenerateTokens() {
  rToken = Crypto::randomHex(16);                 // 128 біт
  cToken = Crypto::randomHex(16);
  save();
}

void begin() {
  Preferences pr;
  if (pr.begin("api", false)) {
    rToken = pr.getString("rt", "");
    cToken = pr.getString("ct", "");
    on = pr.getBool("en", false);                 // за замовчуванням вимкнено
    pr.end();
  }
  if (rToken.length() == 0 || cToken.length() == 0) regenerateTokens();
}

void setEnabled(bool v) { on = v; save(); }

String queryArg(const String& q, const char* key) {
  String k = String(key) + "=";
  int p = 0;
  while (p <= (int)q.length()) {
    int e = q.indexOf('&', p);
    if (e < 0) e = q.length();
    String pair = q.substring(p, e);
    if (pair.startsWith(k)) return pair.substring(k.length());
    p = e + 1;
  }
  return "";
}

// ---------------------------------------------------------------- JSON
static String jstr(const String& s) { return "\"" + Events::esc(s) + "\""; }
static String jbool(bool b) { return b ? "true" : "false"; }
static String jnum(float v, int dec = 1) { return String(v, dec); }

static const char* stateName(ModState s) { return s == MOD_OK ? "ok" : (s == MOD_ABSENT ? "absent" : "off"); }

static String statusJson() {
  HopperInfo h = Controller::hopper();
  float bowl = 0;
  bool haveBowl = Controller::readScale(bowl, 3);
  struct tm t;
  bool haveTime = Controller::now(t);
  char ts[48] = "";
  if (haveTime) snprintf(ts, sizeof(ts), "%04d-%02d-%02dT%02d:%02d:%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);

  String j = "{";
  j += "\"version\":" + jstr(Controller::firmwareVersion());
  j += ",\"uptime_s\":" + String(millis() / 1000);
  j += ",\"time\":" + (haveTime ? jstr(ts) : String("null"));
  j += ",\"time_source\":" + jstr(Controller::timeSource());
  j += ",\"wifi_rssi\":" + String(WiFi.RSSI());
  j += ",\"free_heap\":" + String((unsigned long)ESP.getFreeHeap());
  j += ",\"feeds_today\":" + String(Controller::feedsToday());
  j += ",\"last_feed\":" + jstr(Controller::lastFeedTime());
  j += ",\"bowl_g\":" + (haveBowl ? jnum(bowl) : String("null"));
  j += ",\"bowl_skip_g\":" + jnum(Controller::bowlSkipGrams());
  j += ",\"hopper\":{\"known\":" + jbool(h.known);
  if (h.known) {
    j += ",\"source\":" + jstr(h.fromSonar ? "sonar" : "counter");
    j += ",\"percent\":" + String(h.percent);
    j += ",\"remaining_g\":" + jnum(h.remainingG, 0);
    j += ",\"portions_left\":" + (h.portionsLeft >= 0 ? jnum(h.portionsLeft, 1) : String("null"));
    j += ",\"days_left\":" + (h.daysLeft >= 0 ? jnum(h.daysLeft, 1) : String("null"));
  }
  j += "}";
  float gp = Controller::gramsPerPortion(), tg = Controller::portionTargetGrams();
  j += ",\"portion\":{\"revolutions\":" + jnum(Controller::portionRevolutions(), 2) +
       ",\"grams\":" + (gp > 0 ? jnum(gp) : String("null")) + ",\"target_g\":" + (tg > 0 ? jnum(tg) : String("null")) + "}";
  j += ",\"modules\":{\"rtc\":" + jstr(stateName(Controller::moduleState(Controller::MODULE_RTC))) +
       ",\"scale\":" + jstr(stateName(Controller::moduleState(Controller::MODULE_SCALE))) +
       ",\"sonar\":" + jstr(stateName(Controller::moduleState(Controller::MODULE_SONAR))) + "}";
  j += ",\"ota\":{\"allowed\":" + jbool(Controller::otaAllowed()) + ",\"pending_confirmation\":" + jbool(Controller::otaPendingConfirmation()) + "}";
  j += "}";
  return j;
}

static String scheduleJson() {
  String j = "{\"slots\":[";
  bool first = true;
  for (int i = 0; i < MAX_SCHED; i++) {
    const SchedSlot& s = Schedule::slot(i);
    if (s.hour < 0) continue;
    char b[8];
    snprintf(b, sizeof(b), "%02d:%02d", s.hour, s.minute);
    if (!first) j += ",";
    first = false;
    j += "{\"time\":" + jstr(b) + ",\"enabled\":" + jbool(s.enabled) + "}";
  }
  return j + "]}";
}

static ApiResponse reply(int status, const String& body) { ApiResponse r; r.status = status; r.body = body; return r; }
static ApiResponse error(int status, const char* code) { return reply(status, String("{\"error\":\"") + code + "\"}"); }

static ApiResponse doFeed(bool force) {
  uint32_t left;
  if (Controller::feedCooldown(left))
    return reply(429, "{\"error\":\"cooldown\",\"retry_after_s\":" + String(left) + "}");

  FeedResult r = Controller::feed(true, force, "api");
  if (r.scaleBlocked)
    return reply(409, "{\"error\":\"scale_not_calibrated\",\"hint\":\"спочатку відкалібруй вагу в меню годівниці\"}");
  if (r.bowlRemoved)
    return reply(409, "{\"error\":\"bowl_removed\",\"bowl_g\":" + jnum(r.bowlG) +
                      ",\"hint\":\"поверни основну миску на вагу й повтори подачу\"}");
  if (r.skipped)
    return reply(409, "{\"error\":\"bowl_not_empty\",\"bowl_g\":" + jnum(r.bowlG) + ",\"limit_g\":" + jnum(Controller::bowlSkipGrams()) +
                      ",\"hint\":\"повтори з ?force=1, щоб годувати попри корм у мисці\"}");
  if (!r.motorOk) return error(500, "motor");
  if (hook) hook(r);

  String j = "{\"ok\":true,\"portion_rev\":" + jnum(Controller::portionRevolutions(), 2);
  if (r.weightKnown) j += ",\"bowl_g\":" + jnum(r.bowlG) + ",\"delta_g\":" + jnum(r.deltaG);
  if (r.suspectJam) j += ",\"suspect_jam\":true";
  return reply(200, j + "}");
}

ApiResponse handle(const ApiRequest& q) {
  if (!on) return error(503, "api_disabled");

  if (q.path == "/api/v1/ping") return reply(200, "{\"ok\":true}");
  if (!q.path.startsWith("/api/v1/")) return error(404, "not_found");

  uint32_t now = millis();
  if (now - failWindowStart > FAIL_WINDOW_MS) { failWindowStart = now; failCount = 0; }
  if (failCount >= MAX_FAILS) return error(429, "too_many_attempts");

  // авторизація: Bearer <токен>
  String token;
  if (q.auth.startsWith("Bearer ")) token = q.auth.substring(7);
  token.trim();
  bool isControl = token.length() > 0 && Crypto::constTimeEquals(token, cToken);
  bool isRead = token.length() > 0 && Crypto::constTimeEquals(token, rToken);
  if (!isControl && !isRead) { failCount++; return error(401, "unauthorized"); }

  if (q.path == "/api/v1/status")   return q.method == "GET" ? reply(200, statusJson()) : error(405, "method_not_allowed");
  if (q.path == "/api/v1/schedule") return q.method == "GET" ? reply(200, scheduleJson()) : error(405, "method_not_allowed");
  if (q.path == "/api/v1/events") {
    if (q.method != "GET") return error(405, "method_not_allowed");
    uint32_t since = (uint32_t)queryArg(q.query, "since").toInt();
    int limit = queryArg(q.query, "limit").length() ? (int)queryArg(q.query, "limit").toInt() : 20;
    return reply(200, Events::since(since, limit));
  }
  if (q.path == "/api/v1/feed") {
    if (q.method != "POST") return error(405, "method_not_allowed");
    if (!isControl) return error(403, "forbidden");
    return doFeed(queryArg(q.query, "force") == "1");
  }
  return error(404, "not_found");
}

}  // namespace ApiCore
