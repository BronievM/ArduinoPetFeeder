// Тест модуля перевірки сертифікатів. ROOTS_EXPECTED=1 — збірка з коренями, 0 — з порожнім trust_roots.h
#include "Arduino.h"
#include "Preferences.h"
#include "WiFiClientSecure.h"
#include "settings.h"
#include "tls.h"
#include <cstring>
static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { printf("  ПРОВАЛ рядок %d: %s\n", __LINE__, #c); fails++; } } while (0)
static time_t clockBad() { return 1000; }
static time_t clockGood() { return 1800000000; }
static int countCerts(const char* pem) { int n = 0; for (const char* p = pem; (p = strstr(p, "BEGIN CERTIFICATE")); p++) n++; return n; }

int main() {
  prefs.begin("feeder", false);
  WiFiClientSecure c;
  Tls::setClockForTest(clockGood);

  printf("1) за замовчуванням перевірку вимкнено — поведінка як раніше\n");
  CHECK(!Tls::verifyEnabled() && Tls::configure(c, Tls::GROUP_TELEGRAM) == Tls::INSECURE && c.insecure && !c.ca);

  printf("2) увімкнено\n");
  Tls::setVerify(true);
#if ROOTS_EXPECTED
  CHECK(Tls::available(Tls::GROUP_TELEGRAM) && Tls::available(Tls::GROUP_GITHUB) && !Tls::available(Tls::GROUP_WEBHOOK));
  CHECK(Tls::configure(c, Tls::GROUP_TELEGRAM) == Tls::VERIFIED && c.ca && !c.insecure && strstr(c.ca, "BEGIN CERTIFICATE"));
  WiFiClientSecure g; CHECK(Tls::configure(g, Tls::GROUP_GITHUB) == Tls::VERIFIED && countCerts(g.ca) == 2);   // кілька коренів в одному рядку
  WiFiClientSecure w; CHECK(Tls::configure(w, Tls::GROUP_WEBHOOK) == Tls::FALLBACK && w.insecure);            // для вебхука кореня нема — працює через HMAC
  Tls::setClockForTest(clockBad);                                                                              // годинник не синхронізовано
  WiFiClientSecure t; CHECK(Tls::configure(t, Tls::GROUP_TELEGRAM) == Tls::FALLBACK && t.insecure && !t.ca);
  Tls::setClockForTest(clockGood);
#else
  CHECK(!Tls::available(Tls::GROUP_TELEGRAM) && !Tls::available(Tls::GROUP_GITHUB));
  CHECK(Tls::configure(c, Tls::GROUP_TELEGRAM) == Tls::FALLBACK && c.insecure && !c.ca);                       // корені не вшито — чесно FALLBACK
#endif

  printf("3) групи за URL\n");
  CHECK(Tls::groupForUrl("https://api.telegram.org/file/bot1/x.bin") == Tls::GROUP_TELEGRAM);
  CHECK(Tls::groupForUrl("https://github.com/o/r/releases/download/v1/firmware.bin") == Tls::GROUP_GITHUB);
  CHECK(Tls::groupForUrl("https://api.github.com/repos/o/r/releases/latest") == Tls::GROUP_GITHUB);
  CHECK(Tls::groupForUrl("https://objects.githubusercontent.com/abc?x=1") == Tls::GROUP_GITHUB);
  CHECK(Tls::groupForUrl("https://analytics.example.com/hook") == Tls::GROUP_WEBHOOK);

  printf("4) налаштування зберігається\n");
  cfg = Settings(); settingsLoad();
  CHECK(Tls::verifyEnabled());
  Tls::setVerify(false); cfg = Settings(); settingsLoad();
  CHECK(!Tls::verifyEnabled());

  printf("%d перевірок, провалів: %d\n", checks, fails);
  return fails != 0;
}
