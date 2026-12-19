#include "ota.h"
#include "config.h"
#include "secrets.h"
#include "signing_key.h"
#include "crypto.h"
#include "tls.h"
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <esp_system.h>

#ifndef GITHUB_REPO
#define GITHUB_REPO ""
#endif

namespace Ota {

// Поле chip_id у заголовку образу (байти 12-13): образ для іншого чіпа не прошиваємо.
#if defined(CONFIG_IDF_TARGET_ESP32S3)
static const uint16_t EXPECTED_CHIP_ID = 0x0009;
#elif defined(CONFIG_IDF_TARGET_ESP32S2)
static const uint16_t EXPECTED_CHIP_ID = 0x0002;
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
static const uint16_t EXPECTED_CHIP_ID = 0x0005;
#elif defined(CONFIG_IDF_TARGET_ESP32)
static const uint16_t EXPECTED_CHIP_ID = 0x0000;
#else
static const uint16_t EXPECTED_CHIP_ID = 0xFFFF;      // невідомо — перевірку пропускаємо
#endif

static bool   pendFlag = false;       // нова прошивка ще на випробуванні
static int    noticeKind = 0;         // 0 нічого, 1 оновлено, 2 відкочено
static String noticeFrom, noticeTo;

const char* version() { return FW_VERSION; }
const char* buildId() { return __DATE__ " " __TIME__; }

static bool isCrash(esp_reset_reason_t r) {
  return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
}

// Другий слот, якщо в ньому справжня прошивка.
static const esp_partition_t* otherSlot() {
  const esp_partition_t* run = esp_ota_get_running_partition();
  const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
  if (!other || other == run) return nullptr;
  return other;
}

bool available() { return otherSlot() != nullptr; }

uint32_t maxImageSize() {
  const esp_partition_t* o = otherSlot();
  return o ? o->size : 0;
}

bool canRollback() {
  const esp_partition_t* o = otherSlot();
  if (!o) return false;
  esp_app_desc_t d;
  return esp_ota_get_partition_description(o, &d) == ESP_OK;
}

bool pendingConfirmation() { return pendFlag; }

bool rollback() {
  if (!canRollback()) return false;
  const esp_partition_t* o = otherSlot();

  Preferences pr;
  if (pr.begin("ota", false)) {
    pr.putBool("rb", true);
    pr.putString("rbv", FW_VERSION);          // яку версію відкотили — нова (стара) прошивка про це повідомить
    pr.putBool("pend", false);
    pr.putInt("boots", 0);
    pr.putBool("nt", false);
    pr.end();
  }
  if (esp_ota_set_boot_partition(o) != ESP_OK) {
    Preferences p2;
    if (p2.begin("ota", false)) { p2.putBool("rb", false); p2.end(); }
    return false;
  }
  return true;
}

void begin() {
  Preferences pr;
  if (!pr.begin("ota", false)) return;
  pendFlag = pr.getBool("pend", false);
  int boots = pr.getInt("boots", 0);
  bool nt = pr.getBool("nt", false);
  String prev = pr.getString("prev", "");
  bool rb = pr.getBool("rb", false);
  String rbv = pr.getString("rbv", "");
  pr.end();

  if (rb) { noticeKind = 2; noticeFrom = rbv; noticeTo = FW_VERSION; }
  else if (nt) { noticeKind = 1; noticeFrom = prev; noticeTo = FW_VERSION; }

  if (pendFlag && isCrash(esp_reset_reason())) {
    boots++;
    Serial.printf("[ota] аварія №%d до «прийняття» прошивки\n", boots);
    Preferences p2;
    if (p2.begin("ota", false)) { p2.putInt("boots", boots); p2.end(); }
    if (boots >= OTA_MAX_CRASHES) {
      Serial.println("[ota] прошивка нестабільна — відкат");
      if (rollback()) { delay(300); ESP.restart(); return; }
      pendFlag = false;                             // відкотитись не вдалось — не мучимо цим далі
      Preferences p3;
      if (p3.begin("ota", false)) { p3.putBool("pend", false); p3.putInt("boots", 0); p3.end(); }
    }
  }
}

void tick() {
  if (!pendFlag || millis() < OTA_STABLE_MS) return;
  pendFlag = false;                                  // пропрацювала без аварій — «прийнята»
  Preferences pr;
  if (pr.begin("ota", false)) { pr.putBool("pend", false); pr.putInt("boots", 0); pr.end(); }
}

bool takeNotice(String& from, String& to, bool& rolledBack) {
  if (noticeKind == 0) return false;
  from = noticeFrom;
  to = noticeTo;
  rolledBack = (noticeKind == 2);
  Preferences pr;
  if (pr.begin("ota", false)) {
    if (noticeKind == 2) pr.putBool("rb", false); else pr.putBool("nt", false);
    pr.end();
  }
  noticeKind = 0;
  return true;
}

// ---------------------------------------------------------------------------- GitHub

bool githubConfigured() { return GITHUB_REPO[0] != '\0'; }
const char* githubRepo() { return GITHUB_REPO; }

static void configureHttpTimeouts(WiFiClientSecure& client, HTTPClient& http) {
  client.setHandshakeTimeout(10);  // секунди; інакше ESP32 core чекає до 120 секунд
  http.setConnectTimeout(10000);
  http.setTimeout(15000);
}

bool githubUrlAllowed(const String& url) {
  if (!githubConfigured()) return false;
  String prefix = String("https://github.com/") + GITHUB_REPO + "/releases/download/";
  return url.startsWith(prefix);
}

// "v1.2.3-beta" → {1,2,3,0}; літерний суфікс порівнюється окремо.
static void parseVersion(const String& v, int out[4]) {
  for (int i = 0; i < 4; i++) out[i] = 0;
  unsigned i = 0;
  if (i < v.length() && (v[i] == 'v' || v[i] == 'V')) i++;
  for (int part = 0; part < 4; part++) {
    int n = 0;
    bool any = false;
    while (i < v.length() && v[i] >= '0' && v[i] <= '9') { n = n * 10 + (v[i] - '0'); i++; any = true; }
    if (!any) break;
    out[part] = n;
    if (i < v.length() && v[i] == '.') i++;
    else break;
  }
}

int compareVersions(const String& a, const String& b) {
  int x[4], y[4];
  parseVersion(a, x);
  parseVersion(b, y);
  for (int i = 0; i < 4; i++) {
    if (x[i] < y[i]) return -1;
    if (x[i] > y[i]) return 1;
  }

  // Літерні патч-релізи йдуть після базової версії:
  // 1.0.6 < 1.0.6a < 1.0.6b < 1.0.7.
  auto suffix = [](const String& v) {
    unsigned i = 0;
    if (i < v.length() && (v[i] == 'v' || v[i] == 'V')) i++;
    while (i < v.length()) {
      if (v[i] >= '0' && v[i] <= '9') {
        i++;
        continue;
      }
      if (v[i] == '.') {
        i++;
        continue;
      }
      break;
    }
    String s = v.substring(i);
    s.toLowerCase();
    s.trim();
    if (s.startsWith("-") || s.startsWith("_")) s.remove(0, 1);
    s.trim();
    return s;
  };
  String sa = suffix(a);
  String sb = suffix(b);
  if (sa.length() == 0 && sb.length() > 0) return -1;
  if (sa.length() > 0 && sb.length() == 0) return 1;
  if (sa < sb) return -1;
  if (sa > sb) return 1;
  return 0;
}

static bool isWs(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

// Рядкове поле "key": "value" (з позиції from). GitHub віддає JSON з пробілами або без — враховуємо обидва.
static bool jsonString(const String& j, const char* key, int from, String& out, int* endPos = nullptr) {
  String pat = String("\"") + key + "\"";
  int p = j.indexOf(pat, from);
  int len = (int)j.length();
  while (p >= 0) {
    int q = p + (int)pat.length();
    while (q < len && isWs(j[q])) q++;
    if (q < len && j[q] == ':') {
      q++;
      while (q < len && isWs(j[q])) q++;
      if (q < len && j[q] == '"') {
        q++;
        String v;
        while (q < len && j[q] != '"') {
          char c = j[q];
          if (c == '\\' && q + 1 < len) {
            char n = j[q + 1];
            q += 2;
            if (n == 'n') v += '\n';
            else if (n == 't') v += ' ';
            else if (n == 'u') { q += 4; v += '?'; }
            else if (n != 'r') v += n;
            continue;
          }
          v += c;
          q++;
        }
        out = v;
        if (endPos) *endPos = q;
        return true;
      }
    }
    p = j.indexOf(pat, p + 1);
  }
  return false;
}

static bool jsonNumber(const String& j, const char* key, int from, long& out) {
  String pat = String("\"") + key + "\"";
  int p = j.indexOf(pat, from);
  int len = (int)j.length();
  while (p >= 0) {
    int q = p + (int)pat.length();
    while (q < len && isWs(j[q])) q++;
    if (q < len && j[q] == ':') {
      q++;
      while (q < len && isWs(j[q])) q++;
      if (q < len && j[q] >= '0' && j[q] <= '9') {
        long n = 0;
        while (q < len && j[q] >= '0' && j[q] <= '9') { n = n * 10 + (j[q] - '0'); q++; }
        out = n;
        return true;
      }
    }
    p = j.indexOf(pat, p + 1);
  }
  return false;
}

// Розбір відповіді /releases/latest (окремо від мережі — щоб перевіряти на зразках).
static bool parseRelease(const String& body, Release& rel, String& err) {
  String tag;
  if (!jsonString(body, "tag_name", 0, tag)) { err = "у відповіді GitHub немає тега релізу"; return false; }
  rel.tag = tag;

  int assets = body.indexOf("\"assets\"");
  if (assets < 0) { err = "у релізі немає файлів"; return false; }

  rel.assetUrl = "";
  rel.assetSize = 0;
  int pos = assets;
  String name;
  int end = 0;
  while (jsonString(body, "name", pos, name, &end)) {
    if (name == GITHUB_ASSET) {
      long sz = 0;
      if (jsonNumber(body, "size", end, sz)) rel.assetSize = (uint32_t)sz;
      jsonString(body, "browser_download_url", end, rel.assetUrl);
      break;
    }
    pos = end;
  }
  if (rel.assetUrl.length() == 0) { err = String("у релізі немає файлу ") + GITHUB_ASSET; return false; }
  if (!githubUrlAllowed(rel.assetUrl)) { err = "посилання на файл веде не в репозиторій"; return false; }

  String notes;
  if (jsonString(body, "body", assets, notes)) {
    notes.trim();
    if (notes.length() > 300) notes = notes.substring(0, 300) + "…";
    rel.notes = notes;
  }
  rel.newer = compareVersions(rel.tag, FW_VERSION) > 0;
  return true;
}

bool githubCheck(Release& rel, String& err) {
  err = "";
  if (!githubConfigured()) { err = "репозиторій не налаштовано (GITHUB_REPO у secrets.h)"; return false; }
  if (WiFi.status() != WL_CONNECTED) { err = "немає Wi-Fi"; return false; }

  WiFiClientSecure client;
  Tls::Mode tm = Tls::configure(client, Tls::GROUP_GITHUB);
  if (Tls::verifyEnabled() && tm != Tls::VERIFIED) { err = "перевірка сертифікатів увімкнена, але недоступна (немає коренів GitHub у trust_roots.h або не синхронізовано годинник)"; return false; }
  HTTPClient http;
  configureHttpTimeouts(client, http);
  String url = String("https://api.github.com/repos/") + GITHUB_REPO + "/releases/latest";
  if (!http.begin(client, url)) { err = "не вдалось відкрити з'єднання"; return false; }
  http.addHeader("Accept", "application/vnd.github+json");
  http.addHeader("User-Agent", "feeder-esp32");

  int code = http.GET();
  if (code == 404) { http.end(); err = "релізів поки немає (або репозиторій приватний)"; return false; }
  if (code != 200) {
    http.end();
    err = "GitHub відповів " + String(code) + (code == 403 ? " (ліміт запитів)" : "") + (code < 0 && Tls::verifyEnabled() ? " (помилка TLS: сертифікат чи годинник?)" : "");
    return false;
  }

  String body = http.getString();
  http.end();
  return parseRelease(body, rel, err);
}

bool markSeen(const String& tag) {
  Preferences pr;
  if (!pr.begin("ota", false)) return true;
  String old = pr.getString("seen", "");
  bool isNew = (old != tag);
  if (isNew) pr.putString("seen", tag);
  pr.end();
  return isNew;
}

// ---------------------------------------------------------------------------- завантаження

// ---- підпис прошивки ----------------------------------------------------------------------------
// Підписаний файл: [образ][DER-підпис n байт][n: 2 байти big-endian]["FSIG"] (див. tools/sign_firmware.py).
// Кінець образу заздалегідь невідомий, тому в хеш пускаємо все, крім «вікна» останніх SIG_HOLD байт;
// наприкінці в цьому вікні знаходимо підпис, а решту вікна дохешовуємо.
static const size_t SIG_HOLD = 80;            // ≥ 4 (мітка) + 2 (довжина) + 72 (макс. DER-підпис P-256)

struct SigState {
  Crypto::Sha256 sha;
  uint8_t hold[SIG_HOLD];
  size_t  holdLen = 0;
};

static void sigFeed(SigState& st, const uint8_t* b, size_t n) {       // n ≤ 1460
  uint8_t tmp[SIG_HOLD + 1460];
  memcpy(tmp, st.hold, st.holdLen);
  memcpy(tmp + st.holdLen, b, n);
  size_t total = st.holdLen + n;
  if (total > SIG_HOLD) {
    st.sha.update(tmp, total - SIG_HOLD);
    memcpy(st.hold, tmp + total - SIG_HOLD, SIG_HOLD);
    st.holdLen = SIG_HOLD;
  } else {
    memcpy(st.hold, tmp, total);
    st.holdLen = total;
  }
}

static bool sigVerify(SigState& st, String& err) {
  if (st.holdLen < 6 || memcmp(st.hold + st.holdLen - 4, "FSIG", 4) != 0) { err = "прошивка не підписана"; return false; }
  size_t n = ((size_t)st.hold[st.holdLen - 6] << 8) | st.hold[st.holdLen - 5];
  if (n < 8 || n > 72 || n + 6 > st.holdLen) { err = "підпис пошкоджено"; return false; }
  size_t imageTail = st.holdLen - 6 - n;
  st.sha.update(st.hold, imageTail);
  uint8_t digest[32];
  st.sha.finish(digest);
  if (!Crypto::ecdsaVerify(FW_PUBKEY_PEM, digest, st.hold + imageTail, n)) { err = "підпис прошивки недійсний (не тим ключем?)"; return false; }
  return true;
}

bool signatureRequired() { return FW_PUBKEY_PEM[0] != '\0'; }

static bool failInstall(HTTPClient& http, String& err, const String& msg, bool abortUpdate) {
  if (abortUpdate) Update.abort();
  http.end();
  err = msg;
  return false;
}

bool install(const String& url, uint32_t expectedSize, ProgressFn progress, String& err) {
  err = "";
  if (!url.startsWith("https://")) { err = "некоректне посилання на файл"; return false; }
  // Прошивку беремо лише з Telegram (файл від власника) або з релізів нашого репозиторію на GitHub.
  if (!url.startsWith("https://api.telegram.org/file/bot") && !githubUrlAllowed(url)) {
    err = "джерело не дозволене";
    return false;
  }
  const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
  if (!target) { err = "у таблиці розділів немає слота для оновлення"; return false; }

  WiFiClientSecure client;
  Tls::Mode tm = Tls::configure(client, Tls::groupForUrl(url));
  if (Tls::verifyEnabled() && tm != Tls::VERIFIED) { err = "перевірка сертифікатів увімкнена, але недоступна (немає коренів у trust_roots.h або не синхронізовано годинник)"; return false; }
  HTTPClient http;
  configureHttpTimeouts(client, http);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);     // GitHub віддає файл через редірект на CDN
  if (!http.begin(client, url)) { err = "не вдалось відкрити з'єднання"; return false; }

  int code = http.GET();
  if (code != 200) return failInstall(http, err, "сервер відповів " + String(code), false);

  int len = http.getSize();
  if (len <= 0) return failInstall(http, err, "невідомий розмір файлу", false);
  if (expectedSize && (uint32_t)len != expectedSize)
    return failInstall(http, err, "розмір файлу не збігається з заявленим", false);
  if ((uint32_t)len < OTA_MIN_IMAGE_BYTES)
    return failInstall(http, err, "файл замалий для прошивки (" + String(len / 1024) + " КБ)", false);
  if ((uint32_t)len > target->size)
    return failInstall(http, err, "файл завеликий: " + String(len / 1024) + " КБ при ліміті " +
                                  String(target->size / 1024) + " КБ", false);

  if (!Update.begin(len))
    return failInstall(http, err, "не вдалось підготувати flash: " + String(Update.errorString()), false);

  WiFiClient* stream = http.getStreamPtr();
  uint8_t buf[1460];
  uint8_t head[16];
  const bool needSig = signatureRequired();
  SigState sig;
  if (needSig) sig.sha.begin();
  size_t headLen = 0, total = 0;
  bool headOk = false;
  int lastPct = -1;
  uint32_t start = millis(), lastData = millis();

  while (total < (size_t)len) {
    size_t avail = stream->available();
    if (avail == 0) {
      if (!http.connected()) break;                                   // сервер закрив з'єднання раніше за час
      if (millis() - lastData > OTA_STALL_MS) return failInstall(http, err, "з'єднання зависло", true);
      if (millis() - start > OTA_TOTAL_MS) return failInstall(http, err, "перевищено час завантаження", true);
      delay(2);
      continue;
    }

    size_t want = avail < sizeof(buf) ? avail : sizeof(buf);
    if (want > (size_t)len - total) want = (size_t)len - total;
    size_t n = stream->readBytes(buf, want);
    if (n == 0) { delay(1); continue; }

    // перші 16 байт: це справді образ ESP-IDF для цього чіпа?
    for (size_t i = 0; i < n && headLen < sizeof(head); i++) head[headLen++] = buf[i];
    if (!headOk && headLen >= sizeof(head)) {
      if (head[0] != 0xE9)
        return failInstall(http, err, "файл не схожий на прошивку (це точно app-образ firmware.bin?)", true);
      uint16_t chip = head[12] | (head[13] << 8);
      if (EXPECTED_CHIP_ID != 0xFFFF && chip != EXPECTED_CHIP_ID)
        return failInstall(http, err, "прошивка зібрана для іншого чіпа", true);
      headOk = true;
    }

    if (Update.write(buf, n) != n)
      return failInstall(http, err, "помилка запису у flash: " + String(Update.errorString()), true);
    if (needSig) sigFeed(sig, buf, n);
    total += n;
    lastData = millis();

    int pct = (int)((uint64_t)total * 100 / len);
    if (pct != lastPct) { lastPct = pct; if (progress) progress(pct); }
    if (millis() - start > OTA_TOTAL_MS) return failInstall(http, err, "перевищено час завантаження", true);
    yield();
  }

  if (total != (size_t)len)
    return failInstall(http, err, "отримано " + String((unsigned)total) + " із " + String(len) + " байт", true);
  if (!headOk) return failInstall(http, err, "файл замалий", true);
  if (needSig) {
    String why;
    if (!sigVerify(sig, why)) return failInstall(http, err, why, true);   // до Update.end(): слот не стає завантажувальним
  }

  http.end();
  if (!Update.end(true) || !Update.isFinished()) {
    err = "перевірка образу не пройшла: " + String(Update.errorString());
    Update.abort();
    return false;
  }

  Preferences pr;                                    // нова прошивка — «на випробування»
  if (pr.begin("ota", false)) {
    pr.putBool("pend", true);
    pr.putInt("boots", 0);
    pr.putBool("nt", true);
    pr.putBool("rb", false);
    pr.putString("prev", FW_VERSION);
    pr.end();
  }
  return true;
}

}  // namespace Ota
