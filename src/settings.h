#pragma once
#include <Arduino.h>
#include <Preferences.h>

struct Settings {
  // мотор
  float portionRev       = 3.0f;      // обертів шнека на порцію (те, що реально крутить двигун)
  float portionTargetG   = 0;         // >0 = порцію задано в грамах; оберти підбираються автоматично

  // модулі: дозвіл користувача (true = далі вирішує автовизначення, чи вони підключені)
  bool  useRTC           = true; 
  bool  useScale         = true; 
  bool  useSonar         = true; 

  // вага
  float calFactor        = -420.0f;
  int32_t scaleOffset    = 0;          // HX711 tare offset
  bool  scaleCalibrated  = false;       // калібрування ваги завершено хоча б один раз

  // зручності
  int   ledMode          = 2;         // світлодіод: 0 вимкнено, 1 лише помилки, 2 усі стани
  float bowlSkipG        = 0;         // не годувати, якщо в мисці вже ≥ стільки грамів (0 = вимкнено)
  bool  otaAllowed       = true;      // оновлення по мережі дозволено
  bool  otaNotify        = false;     // повідомляти про нові версії на GitHub
  bool  setupDone        = false;     // початковий майстер налаштування пройдено або пропущено
  bool  tlsVerify        = false;     // перевіряти TLS-сертифікати (потрібні корені з trust_roots.h)

  // сонар (відстань від датчика до поверхні корму)
  float sonarEmptyCm     = 0;         // 0 = не відкалібровано
  float sonarFullCm      = 0;

  // бункер
  float hopperCapacityG  = 1000.0f;   // ємність у грамах
  float gramsPerRev      = 0;         // грам корму на 1 оберт шнека (0 = невідомо)
  float revsSinceRefill  = 0;         // лічильник обертів від останнього наповнення
  int   lowAlertPct      = 15;        // поріг сповіщення, %
};

extern Settings cfg;
extern Preferences prefs;

void settingsLoad();
void settingsSave();      // NVS не перезаписує однакові значення, тож можна викликати часто
void settingsClearAll();  // повне скидання (разом із розкладом)
