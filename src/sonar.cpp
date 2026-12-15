#include "sonar.h"
#include "config.h"
#include "settings.h"

namespace Sonar {

static bool present = false;

static float singleShotCm() {
  if (!present) return -1;
  digitalWrite(HCSR04_TRIG, LOW);  delayMicroseconds(2);
  digitalWrite(HCSR04_TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(HCSR04_TRIG, LOW);
  unsigned long d = pulseIn(HCSR04_ECHO, HIGH, 5000UL); // Короткий таймаут 5мс
  if (d == 0) return -1;
  return d * 0.0343f / 2.0f;
}

bool detect() {
  if (!cfg.useSonar) {
    present = false;
    return false;
  }
  pinMode(HCSR04_TRIG, OUTPUT);
  pinMode(HCSR04_ECHO, INPUT_PULLUP);
  
  digitalWrite(HCSR04_TRIG, LOW); delayMicroseconds(2);
  digitalWrite(HCSR04_TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(HCSR04_TRIG, LOW);
  unsigned long d = pulseIn(HCSR04_ECHO, HIGH, 3000UL);
  
  present = (d > 0);
  return present;
}

void begin() {
  detect();
}

bool userEnabled() { return cfg.useSonar; }
bool enabled() { return cfg.useSonar && present; }

ModState state() {
  if (!cfg.useSonar) return MOD_OFF;
  return present ? MOD_OK : MOD_ABSENT;
}

void setEnabled(bool on) {
  cfg.useSonar = on;
  settingsSave();
  if (on) detect();
  else present = false;
}

float readCm() {
  if (!enabled()) return -1;
  return singleShotCm();
}

bool calibrated() {
  return cfg.sonarFullCm > 0 && cfg.sonarEmptyCm > cfg.sonarFullCm + 2.0f;
}

int levelPercent(float cm) {
  if (cm < 0 || !calibrated()) return -1;
  float p = (cfg.sonarEmptyCm - cm) / (cfg.sonarEmptyCm - cfg.sonarFullCm) * 100.0f;
  if (p < 0) p = 0;
  if (p > 100) p = 100;
  return (int)(p + 0.5f);
}

float captureFull() {
  float d = readCm();
  if (d < 0) return -1;
  cfg.sonarFullCm = d;
  settingsSave();
  return d;
}

float captureEmpty() {
  float d = readCm();
  if (d < 0) return -1;
  cfg.sonarEmptyCm = d;
  settingsSave();
  return d;
}

}  // namespace Sonar