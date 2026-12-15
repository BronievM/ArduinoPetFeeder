#pragma once
#include <Arduino.h>

// Вебхук для окремого сервера/аналітики: годівниця сама шле події (подачі, тривоги, ресети, оновлення, телеметрія)
// POST-запитом на ваш URL. Нічого не відкриває ззовні — працює через NAT. Кожен запит підписано:
//   X-Feeder-Timestamp: <epoch>          X-Feeder-Event: <номер події>
//   X-Feeder-Signature: sha256=<hex>     = HMAC-SHA256(секрет, "<timestamp>.<тіло>")
// Сервер перевіряє підпис тим самим секретом — так він упевнений, що подію прислала саме годівниця (навіть без перевірки TLS).
// Недоставлені події лишаються в черзі (до 32) і надсилаються пізніше з наростаючою паузою.
namespace Webhook {
  void begin();
  void tick();                                    // у loop()

  bool   enabled();
  void   setEnabled(bool on);
  String url();
  bool   validateUrl(const String& url, String& err);   // https:// або http:// лише для локальних адрес
  bool   setUrl(const String& url, String& err);
  String secret();
  String regenerateSecret();
  int    telemetryMinutes();                      // 0 = вимкнено
  void   setTelemetryMinutes(int m);              // 0, 5, 15, 60, 360
  bool   sendTest(String& err);

  struct Stats { uint32_t sent = 0, failed = 0; int lastCode = 0; };
  Stats stats();
}
