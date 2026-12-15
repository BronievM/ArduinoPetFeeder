#pragma once
#include <Arduino.h>

// Секрети (Wi-Fi, токен бота, id власника) живуть у пам'яті пристрою (NVS), а не лише в прошивці.
//
//  • Перша прошивка кабелем: заповни secrets.h — значення потраплять і в збірку, і в пам'ять пристрою.
//  • Далі можна збирати БЕЗ секретів (у secrets.h порожні ""): прошивка візьме їх із пам'яті пристрою.
//    Саме таку збірку безпечно викладати на GitHub — у ній немає ні пароля Wi-Fi, ні токена бота.
//  • Якщо в secrets.h значення непорожнє — воно головніше за збережене (змінив пароль → прошив кабелем).
namespace Credentials {
  void begin();                                   // у setup() до Wi-Fi і бота
  void beginWith(const char* ssid, const char* pass, const char* token, const char* owner);   // для тестів

  String wifiSsid();
  String wifiPassword();
  String botToken();
  String ownerChatId();
  bool   complete();                              // відомі всі чотири значення

  void startCaptivePortal();
  void portalTick();
  bool portalActive();
}
