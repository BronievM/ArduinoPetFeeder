// Тест секретів: збірка із секретами сіє пам'ять, збірка без секретів бере з пам'яті
#include "Arduino.h"
#include "Preferences.h"
#include "credentials.h"
static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { printf("  ПРОВАЛ рядок %d: %s\n", __LINE__, #c); fails++; } } while (0)
int main() {
  printf("1) перша прошивка кабелем: значення з secrets.h потрапляють у збірку й у пам'ять пристрою\n");
  Credentials::beginWith("HomeWiFi", "pw123", "123:TOKEN", "555");
  CHECK(Credentials::wifiSsid() == "HomeWiFi" && Credentials::wifiPassword() == "pw123");
  CHECK(Credentials::botToken() == "123:TOKEN" && Credentials::ownerChatId() == "555" && Credentials::complete());

  printf("2) збірка БЕЗ секретів (її безпечно викладати на GitHub): береться з пам'яті пристрою\n");
  Credentials::beginWith("", "", "", "");
  CHECK(Credentials::wifiSsid() == "HomeWiFi" && Credentials::wifiPassword() == "pw123");
  CHECK(Credentials::botToken() == "123:TOKEN" && Credentials::ownerChatId() == "555" && Credentials::complete());

  printf("3) змінив пароль Wi-Fi і прошив кабелем: нове значення головніше, решта лишається\n");
  Credentials::beginWith("HomeWiFi", "newpass", "", "");
  CHECK(Credentials::wifiPassword() == "newpass" && Credentials::botToken() == "123:TOKEN");
  Credentials::beginWith("", "", "", "");
  CHECK(Credentials::wifiPassword() == "newpass");                                   // і зберіглось

  printf("4) пристрій без жодних секретів: годівниця не вдає, що все гаразд\n");
  g_nvs_s.clear();
  Credentials::beginWith("", "", "", "");
  CHECK(!Credentials::complete() && Credentials::botToken().length() == 0);
  Credentials::beginWith("Net", "", "t", "1");                                       // відкрита мережа без пароля теж дозволена
  CHECK(Credentials::complete() && Credentials::wifiPassword().length() == 0);

  printf("%d перевірок, провалів: %d\n", checks, fails);
  return fails != 0;
}
