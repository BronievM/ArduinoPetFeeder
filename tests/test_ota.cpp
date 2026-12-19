// Тест OTA: завантаження, перевірка образу, відкат, GitHub (розбір релізу, версії, дозволені джерела)
#include "Arduino.h"
#include "Preferences.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "WiFi.h"
#include "Update.h"
#include "HTTPClient.h"
#include "config.h"
#include "ota.h"
#include "tls.h"
#include "settings.h"
static time_t clockBad() { return 1000; }
static time_t clockGood() { return 1800000000; }

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { printf("  ПРОВАЛ рядок %d: %s\n", __LINE__, #c); fails++; } } while (0)
static bool has(const String& s, const char* sub) { return s.s.find(sub) != std::string::npos; }
static const char* TG = "https://api.telegram.org/file/botX/documents/file_1.bin";

static std::vector<uint8_t> image(size_t n, uint8_t magic = 0xE9, uint8_t chipLo = 9) {
  std::vector<uint8_t> v(n);
  for (size_t i = 0; i < n; i++) v[i] = (uint8_t)(i * 31 + 7);
  v[0] = magic; v[12] = chipLo; v[13] = 0;
  return v;
}
static std::vector<int> g_pct;
static void onProgress(int p) { g_pct.push_back(p); }
static void fresh(std::vector<uint8_t> img) { g_net.reset(); g_pages.clear(); g_handshakeTimeoutSeconds = 0; Update.reset(); g_pct.clear(); g_millis = 100000; g_net.data = img; }
static bool flag(const char* k) { Preferences p; p.begin("ota", false); return p.getBool(k, false); }
static int  iflag(const char* k) { Preferences p; p.begin("ota", false); return p.getInt(k, -1); }
static void setPend(bool pend, int boots) { Preferences p; p.begin("ota", false); p.putBool("pend", pend); p.putInt("boots", boots); }
static void clearAll() { g_nvs.clear(); g_nvs_s.clear(); }

static const char* RELEASE_PRETTY = R"({
  "url": "https://api.github.com/repos/owner/repo/releases/1",
  "tag_name": "v1.2.0",
  "name": "Release 1.2.0",
  "draft": false,
  "prerelease": false,
  "assets": [
    {
      "url": "https://api.github.com/repos/owner/repo/releases/assets/9",
      "id": 9,
      "name": "firmware.bin.sha256",
      "size": 90,
      "browser_download_url": "https://github.com/owner/repo/releases/download/v1.2.0/firmware.bin.sha256"
    },
    {
      "url": "https://api.github.com/repos/owner/repo/releases/assets/10",
      "id": 10,
      "name": "firmware.bin",
      "uploader": { "login": "someone", "id": 1 },
      "content_type": "application/octet-stream",
      "state": "uploaded",
      "size": 1234567,
      "download_count": 0,
      "browser_download_url": "https://github.com/owner/repo/releases/download/v1.2.0/firmware.bin"
    }
  ],
  "body": "## Що нового\r\n- Порція в грамах\r\n- \"OTA\" з GitHub"
})";
static const char* RELEASE_MIN = R"({"tag_name":"v1.2.0","assets":[{"name":"firmware.bin","size":1234567,"browser_download_url":"https://github.com/owner/repo/releases/download/v1.2.0/firmware.bin"}],"body":"x"})";

int main() {
  String err;

  printf("1) завантаження: байти цілі, прогрес 0→100, прапорці нової прошивки, редірект ввімкнено\n");
  clearAll(); fresh(image(300000));
  CHECK(Ota::install(TG, 300000, onProgress, err) && Update.ended && Update.data == g_net.data && g_net.followed);
  CHECK(g_net.connectTimeout == 10000 && g_net.readTimeout == 15000 && g_handshakeTimeoutSeconds == 10);
  CHECK(!g_pct.empty() && g_pct.back() == 100 && flag("pend") && flag("nt") && iflag("boots") == 0);

  printf("2) дрібні шматки (<16 байт у першому) — заголовок усе одно перевіряється\n");
  clearAll(); fresh(image(250000)); g_net.chunk = 7;
  CHECK(Ota::install(TG, 0, nullptr, err) && Update.data == g_net.data);
  clearAll(); fresh(image(250000, 0x00)); g_net.chunk = 7;
  CHECK(!Ota::install(TG, 0, nullptr, err) && has(err, "не схожий") && Update.aborted);

  printf("3) відмови: старий слот і налаштування цілі\n");
  clearAll(); fresh(image(300000, 0xE9, 0));
  CHECK(!Ota::install(TG, 0, nullptr, err) && has(err, "іншого чіпа") && !flag("pend"));
  clearAll(); fresh(image(300000)); g_net.code = 404;
  CHECK(!Ota::install(TG, 0, nullptr, err) && has(err, "404") && !Update.begun);
  clearAll(); fresh(image(100000));
  CHECK(!Ota::install(TG, 0, nullptr, err) && has(err, "замалий"));
  clearAll(); fresh(image(2200000));
  CHECK(!Ota::install(TG, 0, nullptr, err) && has(err, "завеликий") && !Update.begun);
  clearAll(); fresh(image(300000));
  CHECK(!Ota::install(TG, 123456, nullptr, err) && has(err, "не збігається"));
  clearAll(); fresh(image(300000)); g_net.closeAt = 150000;
  CHECK(!Ota::install(TG, 0, nullptr, err) && has(err, "отримано") && Update.aborted && !flag("pend"));
  clearAll(); fresh(image(300000)); g_net.stallAt = 100000; uint32_t t0 = g_millis;
  CHECK(!Ota::install(TG, 0, nullptr, err) && has(err, "зависло") && g_millis - t0 >= OTA_STALL_MS && g_millis - t0 < OTA_STALL_MS + 2000);
  clearAll(); fresh(image(300000)); Update.failWrite = true;
  CHECK(!Ota::install(TG, 0, nullptr, err) && has(err, "запису") && Update.aborted);
  clearAll(); fresh(image(300000)); Update.failEnd = true;
  CHECK(!Ota::install(TG, 0, nullptr, err) && has(err, "перевірка") && !flag("pend"));

  printf("4) дозволені джерела: Telegram і релізи нашого репозиторію; решта — ні\n");
  clearAll(); fresh(image(300000));
  CHECK(!Ota::install("https://evil.example/firmware.bin", 0, nullptr, err) && has(err, "не дозволене") && !Update.begun);
  CHECK(!Ota::install("http://api.telegram.org/file/botX/a.bin", 0, nullptr, err) && has(err, "посилання"));
  CHECK(!Ota::install("https://github.com/other/repo/releases/download/v1/firmware.bin", 0, nullptr, err) && has(err, "не дозволене"));
  CHECK(!Ota::install("https://github.com/owner/repo.evil.com/releases/download/v1/firmware.bin", 0, nullptr, err));
  CHECK(Ota::githubUrlAllowed("https://github.com/owner/repo/releases/download/v1.2.0/firmware.bin"));
  CHECK(!Ota::githubUrlAllowed("https://github.com/owner/repo/archive/main.zip"));
  CHECK(!Ota::githubUrlAllowed("https://github.com/other/repo/releases/download/v1/firmware.bin"));
  clearAll(); fresh(image(300000));
  CHECK(Ota::install("https://github.com/owner/repo/releases/download/v1.2.0/firmware.bin", 300000, nullptr, err) && g_net.followed);

  printf("5) версії\n");
  CHECK(Ota::compareVersions("v1.2.0", "1.0.0") == 1 && Ota::compareVersions("1.0.0", "v1.0.0") == 0);
  CHECK(Ota::compareVersions("1.10.0", "1.9.9") == 1 && Ota::compareVersions("1.0", "1.0.0") == 0);
  CHECK(Ota::compareVersions("2.0.0-beta", "1.9") == 1 && Ota::compareVersions("1.0.0", "1.0.1") == -1);
  CHECK(Ota::compareVersions("1.0.6a", "1.0.6") == 1);
  CHECK(Ota::compareVersions("1.0.6b", "1.0.6a") == 1);
  CHECK(Ota::compareVersions("1.0.7", "1.0.6z") == 1);
  CHECK(Ota::compareVersions("v1.0.6a", "1.0.6a") == 0);
  CHECK(Ota::compareVersions("garbage", "1.0.0") == -1);

  printf("6) GitHub: розбір релізу (з пробілами й мінімізований), помилки\n");
  clearAll(); fresh({}); g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = RELEASE_PRETTY;
  Ota::Release rel;
  CHECK(Ota::githubConfigured() && String(Ota::githubRepo()) == "owner/repo");
  CHECK(Ota::githubCheck(rel, err));
  CHECK(g_net.connectTimeout == 10000 && g_net.readTimeout == 15000 && g_handshakeTimeoutSeconds == 10);
  CHECK(rel.tag == "v1.2.0" && rel.assetSize == 1234567 && rel.newer);
  CHECK(rel.assetUrl == "https://github.com/owner/repo/releases/download/v1.2.0/firmware.bin");   // не sha256-файл
  CHECK(has(rel.notes, "Що нового") && has(rel.notes, "\"OTA\"") && has(rel.notes, "\n"));        // екранування знято
  CHECK(g_net.headers["Accept"] == "application/vnd.github+json" && g_net.headers["User-Agent"] == "feeder-esp32");
  g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = RELEASE_MIN;
  CHECK(Ota::githubCheck(rel, err) && rel.tag == "v1.2.0" && rel.assetSize == 1234567 && rel.newer);
  { std::string cur = std::string("{\"tag_name\":\"v") + FW_VERSION + "\",\"assets\":[{\"name\":\"firmware.bin\",\"size\":5,\"browser_download_url\":\"https://github.com/owner/repo/releases/download/x/firmware.bin\"}]}";
    g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = cur;
    CHECK(Ota::githubCheck(rel, err) && !rel.newer); }                                              // та сама версія — не «нова»
  g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = "{\"tag_name\":\"v9\",\"assets\":[{\"name\":\"other.bin\",\"size\":1,\"browser_download_url\":\"https://github.com/owner/repo/releases/download/v9/other.bin\"}]}";
  CHECK(!Ota::githubCheck(rel, err) && has(err, "firmware.bin"));
  g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = "{\"tag_name\":\"v9\",\"assets\":[{\"name\":\"firmware.bin\",\"size\":1,\"browser_download_url\":\"https://evil.example/firmware.bin\"}]}";
  CHECK(!Ota::githubCheck(rel, err) && has(err, "не в репозиторій"));
  g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = "<html>oops</html>";
  CHECK(!Ota::githubCheck(rel, err) && has(err, "тега"));
  g_pages.clear(); g_net.reset(); g_net.code = 404;
  CHECK(!Ota::githubCheck(rel, err) && has(err, "релізів поки немає"));
  g_net.reset(); g_net.code = 403;
  CHECK(!Ota::githubCheck(rel, err) && has(err, "403") && has(err, "ліміт"));
  clearAll();
  CHECK(Ota::markSeen("v1.2.0") && !Ota::markSeen("v1.2.0") && Ota::markSeen("v1.3.0"));

  printf("7) слоти й відкат\n");
  CHECK(Ota::available() && Ota::maxImageSize() == 1900u * 1024u && Ota::canRollback());
  g_hasOther = false;
  CHECK(!Ota::available() && Ota::maxImageSize() == 0 && !Ota::canRollback());
  clearAll(); fresh(image(300000));
  CHECK(!Ota::install(TG, 0, nullptr, err) && has(err, "слота"));
  g_hasOther = true;

  clearAll();
  { Preferences p; p.begin("ota", false); p.putBool("pend", true); p.putBool("nt", true); p.putString("prev", "0.9.0"); p.putInt("boots", 0); }
  g_reason = ESP_RST_SW; g_millis = 5000; g_restarts = 0;
  Ota::begin();
  CHECK(Ota::pendingConfirmation());
  { String f, t; bool rb = true; CHECK(Ota::takeNotice(f, t, rb) && f == "0.9.0" && t == FW_VERSION && !rb); CHECK(!Ota::takeNotice(f, t, rb)); }
  Ota::tick(); CHECK(Ota::pendingConfirmation());
  g_millis = OTA_STABLE_MS + 1; Ota::tick();
  CHECK(!Ota::pendingConfirmation() && !flag("pend"));

  clearAll(); setPend(true, 0); g_millis = 5000;
  for (int i = 0; i < 5; i++) { g_reason = ESP_RST_POWERON; Ota::begin(); }
  CHECK(iflag("boots") == 0 && g_restarts == 0 && g_bootSet == nullptr);          // блекаут аварією не вважається

  clearAll(); setPend(true, 0); g_restarts = 0; g_bootSet = nullptr; g_millis = 5000;
  g_reason = ESP_RST_PANIC; Ota::begin();
  CHECK(iflag("boots") == 1 && g_restarts == 0);
  g_reason = ESP_RST_TASK_WDT; Ota::begin();
  CHECK(g_restarts == 1 && g_bootSet == &g_partB && flag("rb") && !flag("pend"));  // друга аварія → відкат
  g_reason = ESP_RST_SW; Ota::begin();
  { String f, t; bool rb = false; CHECK(Ota::takeNotice(f, t, rb) && rb && f == FW_VERSION); }

  clearAll(); setPend(true, 1); g_restarts = 0; g_bootSet = nullptr; g_otherValid = false; g_reason = ESP_RST_PANIC;
  Ota::begin();
  CHECK(g_restarts == 0 && g_bootSet == nullptr && !flag("pend") && !flag("rb"));
  g_otherValid = true;
  clearAll(); g_bootSet = nullptr;
  CHECK(Ota::rollback() && g_bootSet == &g_partB && flag("rb"));

  printf("8) перевірка сертифікатів: OTA і GitHub не з'єднуються «наосліп», якщо вона ввімкнена, але недоступна\n");
  Tls::setVerify(true); Tls::setClockForTest(clockBad);
  clearAll(); fresh(image(300000));
  CHECK(!Ota::install(TG, 0, nullptr, err) && has(err, "перевірка сертифікатів") && !Update.begun);
  g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = RELEASE_MIN;
  CHECK(!Ota::githubCheck(rel, err) && has(err, "перевірка сертифікатів"));
  Tls::setClockForTest(clockGood);                                   // годинник є, корені в тестовій збірці вшито
  clearAll(); fresh(image(300000));
  CHECK(Ota::install(TG, 0, nullptr, err) && Update.ended);
  g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = RELEASE_MIN;
  CHECK(Ota::githubCheck(rel, err) && rel.tag == "v1.2.0");
  g_pages.clear(); g_net.reset(); g_net.code = -1;
  CHECK(!Ota::githubCheck(rel, err) && has(err, "помилка TLS"));       // підказка саме про сертифікат
  Tls::setVerify(false); Tls::setClockForTest(nullptr); g_net.reset();
  g_pages["https://api.github.com/repos/owner/repo/releases/latest"] = RELEASE_MIN;
  CHECK(Ota::githubCheck(rel, err));                                 // вимкнено — працює як раніше

  printf("\n%d перевірок, провалів: %d\n", checks, fails);
  return fails != 0;
}
