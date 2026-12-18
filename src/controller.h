#pragma once
#include <Arduino.h>
#include <time.h>
#include "feeder.h"
#include "dosing.h"
#include "ota.h"
#include "module_state.h"

// Єдина точка входу для дій, що змінюють стан пристрою або читають його стан.
// bot_ui.cpp (і будь-який майбутній інтерфейс — HTTP, MQTT, кнопка на корпусі)
// викликає ТІЛЬКИ ці функції, а не лізе напряму в Feeder/Scale/Sonar/Timekeeper.
// Сьогодні це тонка обгортка; завтра сюди можна додати чергу команд між ядрами
// ESP32-S3 без зміни решти коду.
namespace Controller {

  enum Module { MODULE_RTC, MODULE_SCALE, MODULE_SONAR };

  // ---- годування ----
  // force: годувати, навіть якщо в мисці є корм. actor — хто (для журналу подій): ім'я, "api", "schedule".
  FeedResult feed(bool manual, bool force = false, const String& actor = "");
  bool feedCooldown(uint32_t& secondsLeft);   // true — ще рано годувати вдруге
  int  feedsToday();
  const char* lastFeedTime();

  // ---- вага ----
  bool readScale(float& grams, uint8_t samples = 5);
  bool tare();
  bool calibrateScale(float knownGrams);
  bool scaleCalibrated();

  // ---- бункер і сонар ----
  HopperInfo  hopper();                       // робить вимір сонара (~0.2 с)
  HopperAlert checkHopperAlert(HopperInfo& info);
  void  markRefilled();
  float captureSonarFull();                   // відстань у см, або -1 при помилці
  float captureSonarEmpty();
  bool  sonarCalibrated();

  // ---- час ----
  bool  now(struct tm& t);                    // false, якщо час невідомий
  const char* timeSource();                   // "RTC" / "NTP" / "—"
  bool  rtcLostPower();
  bool  syncTime();                           // NTP (+ оновлює RTC); блокує до 10 с
  bool  setRtcTime(int y, int mo, int d, int h, int mi, int s);

  // ---- налаштування ----
  void  setPortion(float revolutions);        // порція в обертах
  DoseResult setPortionGrams(float grams);    // порція в грамах (потрібне калібрування дозатора)
  float portionRevolutions();                 // що реально крутить двигун
  float portionTargetGrams();                 // 0 = порцію задано в обертах
  float gramsPerPortion();                    // 0 = невідомо
  float gramsPerRevolution();                 // 0 = невідомо
  float portionMinGrams();                    // межі дозатора в грамах (0 = невідомо)
  float portionMaxGrams();
  void  setGramsPerPortion(float grams);      // «поточна порція важить N г» → калібрування дозатора
  void  setHopperCapacity(float grams);
  void  setLowAlertPct(int pct);

  // ---- модулі ----
  ModState moduleState(Module m);
  bool     moduleUserEnabled(Module m);       // чи не вимкнено вручну
  void     setModuleEnabled(Module m, bool on);
  void     detectModule(Module m);
  void     detectAllModules();

  // ---- зручності ----
  void  setBowlSkip(float grams);             // 0 = вимкнено
  float bowlSkipGrams();
  int   ledMode();                            // 0 вимкнено, 1 лише помилки, 2 усі стани
  void  setLedMode(int mode);
  bool  setupDone();
  void  markSetupDone(bool done);

  // ---- прошивка (OTA) ----
  bool  otaAllowed();
  void  setOtaAllowed(bool on);
  bool  otaNotifyEnabled();
  void  setOtaNotify(bool on);
  bool  githubConfigured();
  const char* githubRepo();
  bool  otaCheckGithub(Ota::Release& rel, String& err);
  bool  otaMarkSeen(const String& tag);
  const char* firmwareVersion();
  const char* firmwareBuild();
  bool     otaAvailable();                                  // є другий слот для прошивки
  uint32_t otaMaxImageSize();
  bool     otaCanStart(String& why);                        // false + причина (немає слота, мало пам'яті, скоро подача)
  bool     otaInstall(const String& url, uint32_t size, void (*progress)(int), String& err);
  bool     otaSignatureRequired();                          // у signing_key.h є відкритий ключ → приймаються лише підписані прошивки
  bool     otaPendingConfirmation();
  bool     otaCanRollback();
  bool     otaRollback();                                   // true — перемкнуто; перезавантаження викликає UI
  bool     otaTakeNotice(String& from, String& to, bool& rolledBack);
  void     restart();

  // ---- службове ----
  void resetAllSettings();                    // стирає налаштування і перезавантажується (не повертається)

  struct DeviceInfo {
    ModState rtc, scale, sonar;
    bool     wifiUp;
    const char* timeSource;
  };
  DeviceInfo getDeviceInfo();

}  // namespace Controller
