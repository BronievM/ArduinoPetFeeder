#include "scale.h"
#include "config.h"
#include "settings.h"
#include <HX711.h>
#include <math.h>

namespace Scale {

static HX711 hx;
static bool initialized = false;
static bool present = false;

// HX711 тягне DOUT вниз, коли готовий до читання. Без модуля пін підтягнутий вгору й
// ніколи не опуститься. Перевіряємо ДО hx.begin(), щоб бібліотека не зависла на відсутньому чипі.
static bool probePins() {
  pinMode(HX_SCK, OUTPUT);
  digitalWrite(HX_SCK, LOW);
  pinMode(HX_DT, INPUT_PULLUP);
  uint32_t t = millis();
  while (millis() - t < 600) {
    if (digitalRead(HX_DT) == LOW) return true;
    delay(5);
  }
  return false;
}

bool detect() {
  present = probePins();
  if (present && !initialized) {
    hx.begin(HX_DT, HX_SCK);
    hx.set_scale(cfg.calFactor);
    hx.set_offset(cfg.scaleOffset);
    initialized = true;
  }
  return present;
}

void begin() { detect(); }

bool userEnabled() { return cfg.useScale; }
bool enabled() { return cfg.useScale && present && initialized; }

ModState state() {
  if (!cfg.useScale) return MOD_OFF;
  return (present && initialized) ? MOD_OK : MOD_ABSENT;
}

void setEnabled(bool on) {
  cfg.useScale = on;
  settingsSave();
  if (on && !present) detect();
}

bool read(float& grams, uint8_t samples) {
  if (!enabled()) return false;
  if (!hx.wait_ready_timeout(100)) return false;
  grams = hx.get_units(samples);
  return true;
}

bool tare() {
  if (!enabled()) return false;
  if (!hx.wait_ready_timeout(100)) return false;
  hx.tare();
  cfg.scaleOffset = hx.get_offset();
  settingsSave();
  return true;
}

bool calibrated() {
  return cfg.scaleCalibrated ||
         (cfg.calFactor != 0 && !isnan(cfg.calFactor) &&
          !isinf(cfg.calFactor) && cfg.calFactor != -420.0f);
}

bool calibrate(float knownGrams) {
  if (!enabled() || knownGrams <= 0) return false;
  if (!hx.wait_ready_timeout(1000)) return false;
  float raw = hx.get_value(10);          // сире значення мінус offset після tare()
  float factor = raw / knownGrams;
  if (factor == 0 || isnan(factor) || isinf(factor)) return false;
  cfg.calFactor = factor;
  cfg.scaleCalibrated = true;
  hx.set_scale(factor);
  settingsSave();
  return true;
}

}  // namespace Scale
