// Тест: не годувати, якщо в мисці ще є корм (логіка feeder.cpp з підміненим залізом)
#include "Arduino.h"
#include "Preferences.h"
#include "WiFi.h"
#include "Adafruit_NeoPixel.h"
#include "settings.h"
#include "config.h"
#include "feeder.h"
#include "scale.h"
#include "sonar.h"
#include "stepper.h"
#include "schedule.h"
#include "timekeeper.h"
static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { printf("  ПРОВАЛ рядок %d: %s\n", __LINE__, #c); fails++; } } while (0)

// ---- підміна заліза ----
static bool g_scaleOn = true, g_scaleReads = true, g_scaleCalibrated = true; static float g_bowl = 0, g_bowlAfter = 0; static int g_reads = 0;
static int g_motorStarts = 0; static bool g_motorOk = true;
namespace Scale {
  bool enabled() { return g_scaleOn; }
  bool calibrated() { return g_scaleCalibrated; }
  bool read(float& g, uint8_t) { g_reads++; if (!g_scaleReads) return false; g = (g_reads % 2) ? g_bowl : g_bowlAfter; return true; }
}
bool stepperStart(float) { g_motorStarts++; return true; }
void stepperTick() {}
bool stepperFinished() { return true; }
bool stepperResult() { return g_motorOk; }
namespace Sonar { bool enabled() { return false; } float readCm() { return -1; } bool calibrated() { return false; } int levelPercent(float) { return -1; } }
namespace Schedule { int enabledCount() { return 2; } }
namespace Timekeeper { bool now(struct tm& t) { memset(&t, 0, sizeof t); t.tm_hour = 12; t.tm_yday = 100; return true; } }

static void reset() { g_millis += 60000; g_reads = 0; g_motorStarts = 0; g_motorOk = true; g_scaleOn = true; g_scaleReads = true; g_scaleCalibrated = true; g_bowl = 0; g_bowlAfter = 24; cfg.revsSinceRefill = 0; }

int main() {
  prefs.begin("feeder", false);
  cfg.portionRev = 3.0f; cfg.gramsPerRev = 8.0f;

  printf("0) межа порції — максимум 300 г\n");
  { DoseResult dr = Dosing::setGrams(301); CHECK(dr == DOSE_OUT_OF_RANGE); }
  { DoseResult dr = Dosing::setGrams(300); CHECK(dr == DOSE_OK); }
  cfg.portionRev = 3.0f; cfg.gramsPerRev = 8.0f; cfg.portionTargetG = 0;

  printf("1) ліміт вимкнено (0) — годуємо як завжди, навіть із повною мискою\n");
  reset(); cfg.bowlSkipG = 0; g_bowl = 80; g_bowlAfter = 104;
  { FeedResult r = Feeder::feed(false); CHECK(!r.skipped && r.motorOk && g_motorStarts == 1); }

  printf("2) у мисці 45 г при ліміті 20 г → пропуск: мотор не крутиться, лічильники не рухаються\n");
  reset(); cfg.bowlSkipG = 20; g_bowl = 45;
  { int feedsBefore = Feeder::feedsToday(); uint32_t cd = 0;
    FeedResult r = Feeder::feed(false);
    CHECK(r.skipped && !r.motorOk && g_motorStarts == 0 && r.bowlG > 44.9f && r.bowlG < 45.1f);
    CHECK(cfg.revsSinceRefill == 0 && Feeder::feedsToday() == feedsBefore && !Feeder::cooldownActive(cd)); }   // кулдаун не вмикається

  printf("3) рівно на межі й нижче\n");
  reset(); cfg.bowlSkipG = 20; g_bowl = 20;
  { FeedResult r = Feeder::feed(false); CHECK(r.skipped && g_motorStarts == 0); }       // ≥ ліміту — пропуск
  reset(); cfg.bowlSkipG = 20; g_bowl = 19.9f;
  { FeedResult r = Feeder::feed(false); CHECK(!r.skipped && r.motorOk && g_motorStarts == 1); }
  reset(); cfg.bowlSkipG = 20; g_bowl = 3;                                                 // шум порожньої миски
  { FeedResult r = Feeder::feed(false); CHECK(!r.skipped && r.motorOk); }

  printf("4) людина підтвердила (force) — годуємо попри корм у мисці\n");
  reset(); cfg.bowlSkipG = 20; g_bowl = 60; g_bowlAfter = 84;
  { FeedResult r = Feeder::feed(true, true); CHECK(!r.skipped && r.motorOk && g_motorStarts == 1); }

  printf("5) вага недоступна: останній показник вище ліміту зберігає захист планової подачі\n");
  reset(); cfg.bowlSkipG = 20; g_bowl = 2; g_bowlAfter = 69;
  { FeedResult r = Feeder::feed(false); CHECK(!r.skipped && r.motorOk && g_motorStarts == 1); }
  int motorStartsBeforeUnavailable = g_motorStarts;
  g_millis += 60000; g_scaleReads = false;
  { FeedResult r = Feeder::feed(false);
    CHECK(r.skipped && r.weightKnown && g_motorStarts == motorStartsBeforeUnavailable); }
  reset(); cfg.bowlSkipG = 20; g_bowl = 2; g_bowlAfter = 69;
  { FeedResult r = Feeder::feed(false); CHECK(!r.skipped && r.motorOk && g_motorStarts == 1); }
  motorStartsBeforeUnavailable = g_motorStarts;
  g_millis += 60000; g_scaleOn = false;
  { FeedResult r = Feeder::feed(false);
    CHECK(r.skipped && r.weightKnown && g_motorStarts == motorStartsBeforeUnavailable); }

  printf("6) звичайна подача після пропуску працює, лічильники рахують лише її\n");
  reset(); cfg.bowlSkipG = 20; g_bowl = 50;
  Feeder::feed(false);                                       // пропуск
  g_bowl = 2; g_reads = 0; g_bowlAfter = 26;
  { FeedResult r = Feeder::feed(false); CHECK(!r.skipped && r.motorOk && cfg.revsSinceRefill > 2.99f && cfg.revsSinceRefill < 3.01f); }

  printf("7) вага не відкалібрована — жодна подача не запускається\n");
  reset(); g_scaleCalibrated = false; g_bowl = 0;
  { FeedResult r = Feeder::feed(false); CHECK(r.skipped && r.scaleBlocked && g_motorStarts == 0); }
  reset(); g_scaleCalibrated = false; g_bowl = 0;
  { FeedResult r = Feeder::feed(true, true); CHECK(r.skipped && r.scaleBlocked && g_motorStarts == 0); }

  printf("8) основну миску знято (від'ємна вага) — жодна подача не запускається\n");
  reset(); g_bowl = -12.5f;
  { FeedResult r = Feeder::feed(false); CHECK(r.skipped && r.bowlRemoved && r.bowlG < 0 && g_motorStarts == 0); }
  reset(); g_bowl = -12.5f;
  { FeedResult r = Feeder::feed(true, true); CHECK(r.skipped && r.bowlRemoved && g_motorStarts == 0); }

  printf("%d перевірок, провалів: %d\n", checks, fails);
  return fails != 0;
}
