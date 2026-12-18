#pragma once
#include <Arduino.h>
#include "module_state.h"

namespace Scale {
  void begin();                 // автовизначення HX711
  bool detect();                // повторний пошук (~0.6 с, якщо модуля немає)
  ModState state();
  bool userEnabled();           // чи не вимкнено вручну
  bool enabled();               // увімкнено І знайдено
  void setEnabled(bool on);

  // true, якщо вдалось виміряти
  bool read(float& grams, uint8_t samples = 5);
  bool tare();
  bool calibrated();
  // викликати після tare() з відомим вантажем на вазі
  bool calibrate(float knownGrams);
}
