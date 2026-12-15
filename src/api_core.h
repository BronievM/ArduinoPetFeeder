#pragma once
#include <Arduino.h>
#include "feeder.h"

// Ядро HTTP API для сторонніх скриптів (Home Assistant, curl, аналітика). Не залежить від веб-сервера:
// приймає опис запиту, повертає відповідь — тому перевіряється тестами. Прив'язка до WebServer — в api_server.cpp.
//
//   GET  /api/v1/ping                — без токена, лише {"ok":true}
//   GET  /api/v1/status              — стан: бункер, миска, порція, розклад, датчики, прошивка
//   GET  /api/v1/events?since=N      — події після номера N (подачі, тривоги, ресети, оновлення)
//   GET  /api/v1/schedule            — розклад
//   POST /api/v1/feed[?force=1]      — погодувати (потрібен токен керування)
//
// Заголовок:  Authorization: Bearer <токен>.  Токен читання — лише GET; токен керування — GET і POST /feed.
struct ApiRequest  { String method, path, query, auth; };
struct ApiResponse { int status = 200; String body; };

namespace ApiCore {
  void begin();                              // читає/створює токени в NVS
  bool enabled();
  void setEnabled(bool on);
  String readToken();
  String controlToken();
  void regenerateTokens();

  ApiResponse handle(const ApiRequest& req);

  // Викликається після успішної подачі через API — щоб повідомити людей у Telegram.
  typedef void (*FeedHook)(const FeedResult& r);
  void setFeedHook(FeedHook hook);

  String queryArg(const String& query, const char* key);   // значення параметра з "a=1&b=2" (порожньо, якщо немає)
}
