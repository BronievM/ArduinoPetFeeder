#pragma once
#include <Arduino.h>

// Оновлення прошивки по мережі (OTA) з відкатом.
//
//  • install()  — качає образ за HTTPS-посиланням і пише в НЕактивний слот flash. Поточна прошивка при цьому
//                 не зачіпається: якщо щось пішло не так, годівниця працює як працювала.
//  • Нова прошивка вважається «на випробуванні», доки не пропрацює OTA_STABLE_MS без аварій.
//    Якщо вона аварійно перезавантажується OTA_MAX_CRASHES разів поспіль — begin() сам повертає
//    попередній слот (esp_ota_set_boot_partition) і перезавантажує. Вимкнення світла аварією не вважається.
//  • Відкат також можна запросити вручну (rollback()).
namespace Ota {
  typedef void (*ProgressFn)(int percent);

  // Останній реліз на GitHub
  struct Release {
    String   tag;               // "v1.2.0"
    String   assetUrl;          // посилання на firmware.bin
    uint32_t assetSize = 0;
    String   notes;             // початок опису релізу
    bool     newer = false;     // новіший за FW_VERSION
  };

  bool signatureRequired();                 // у signing_key.h задано відкритий ключ: приймаються лише підписані прошивки

  bool githubConfigured();                  // у secrets.h задано GITHUB_REPO
  const char* githubRepo();
  bool githubCheck(Release& rel, String& err);   // блокує на 1–3 с
  bool githubUrlAllowed(const String& url);
  int  compareVersions(const String& a, const String& b);   // -1 / 0 / 1; "v1.2.0" == "1.2.0"
  bool markSeen(const String& tag);         // true, якщо про цю версію ще не повідомляли

  void begin();                         // у setup() якнайраніше: може виконати автовідкат і перезавантажити
  void tick();                          // у loop(): «приймає» стабільну прошивку

  const char* version();                // FW_VERSION
  const char* buildId();                // дата й час збірки

  bool     available();                 // у таблиці розділів є другий слот для прошивки
  uint32_t maxImageSize();
  bool     install(const String& url, uint32_t expectedSize, ProgressFn progress, String& err);

  bool pendingConfirmation();           // нова прошивка ще на випробуванні
  bool canRollback();                   // у другому слоті є робоча прошивка
  bool rollback();                      // перемикає завантаження на другий слот; перезавантаження — на виклику

  // Одноразове повідомлення після запуску: «оновлено X → Y» або «відкочено».
  bool takeNotice(String& from, String& to, bool& rolledBack);
}
