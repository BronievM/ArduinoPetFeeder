#pragma once
#include <Arduino.h>
#include <WiFiClientSecure.h>
#include <time.h>

// Перевірка TLS-сертифікатів — за вибором власника (⚙️ Меню → 🔐 Сертифікати), з безпечним відкатом.
//   • корені лежать у trust_roots.h (їх генерує tools/fetch_roots.py), тож API ядра ESP32 не залежить від версії;
//   • потрібен точний годинник (термін дії сертифіката): без нього перевірити неможливо;
//   • Telegram: якщо з перевіркою зв'язку немає, а без неї є — перевірка сама вимикається (див. bot_ui.cpp);
//   • OTA та GitHub: якщо перевірка ввімкнена, але недоступна, — НЕ з'єднуємось (там важливіше безпека, ніж доступність).
namespace Tls {
  enum Group { GROUP_TELEGRAM, GROUP_GITHUB, GROUP_WEBHOOK };
  enum Mode  { VERIFIED,        // сертифікат перевіряється
               INSECURE,        // перевірку вимкнено свідомо
               FALLBACK };      // перевірку ввімкнено, але виконати неможливо (немає кореня або годинник) → з'єднання без перевірки

  bool available(Group g);                          // у trust_roots.h є корінь для групи
  bool verifyEnabled();
  void setVerify(bool on);
  bool systemTimeValid();
  void setClockForTest(time_t (*fn)());                 // лише для тестів: підміна годинника (nullptr — справжній)
  Mode configure(WiFiClientSecure& c, Group g);
  Group groupForUrl(const String& url);
}
