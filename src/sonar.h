#pragma once
#include <Arduino.h>
#include "module_state.h"

namespace Sonar {
  void begin();                 // піни + автовизначення
  bool detect();                // повторний пошук (~0.4 с)
  ModState state();
  bool userEnabled();
  bool enabled();               // увімкнено І знайдено
  void setEnabled(bool on);

  // медіана з 5 вимірів, см; -1 якщо модуль вимкнено/відсутній/не відповідає
  float readCm();

  // true, якщо збережено і "повний", і "порожній" (порожній далі від датчика)
  bool calibrated();
  // 0..100, або -1 якщо немає калібрування / вимір невдалий
  int levelPercent(float cm);

  // зчитує відстань і зберігає; повертає її, або -1 при помилці
  float captureFull();
  float captureEmpty();
}
