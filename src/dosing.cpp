#include "dosing.h"
#include "settings.h"
#include <math.h>

namespace Dosing {

static float clampRev(float r) {
  return r < MIN_REV ? MIN_REV : (r > MAX_REV ? MAX_REV : r);
}

float gramsPerPortion() { return cfg.gramsPerRev > 0 ? cfg.gramsPerRev * cfg.portionRev : 0; }
float minGrams()        { return cfg.gramsPerRev > 0 ? cfg.gramsPerRev * MIN_REV : 0; }
float maxGrams()        { return cfg.gramsPerRev > 0 ? cfg.gramsPerRev * MAX_REV : 0; }

void setRevolutions(float revs) {
  cfg.portionRev = clampRev(revs);
  cfg.portionTargetG = 0;
  settingsSave();
}

DoseResult setGrams(float grams) {
  if (cfg.gramsPerRev <= 0) return DOSE_NEEDS_CAL;
  float rev = grams / cfg.gramsPerRev;
  if (!(rev >= MIN_REV && rev <= MAX_REV)) return DOSE_OUT_OF_RANGE;   // це ловить і NaN
  cfg.portionTargetG = grams;
  cfg.portionRev = rev;
  settingsSave();
  return DOSE_OK;
}

// Перерахунок обертів під цільові грами. force=false — ігноруємо коливання < 2 %,
// щоб шум вимірювань не смикав порцію щоразу.
static void recompute(bool force) {
  if (cfg.portionTargetG <= 0 || cfg.gramsPerRev <= 0) return;
  float rev = cfg.portionTargetG / cfg.gramsPerRev;
  if (!(rev >= MIN_REV && rev <= MAX_REV)) return;                 // поза межами дозатора — лишаємо як є
  if (!force && fabsf(rev - cfg.portionRev) / cfg.portionRev < 0.02f) return;
  cfg.portionRev = rev;
}

void calibrateFromPortion(float grams) {
  if (cfg.portionRev <= 0 || grams <= 0) return;
  cfg.gramsPerRev = grams / cfg.portionRev;
  recompute(true);
  settingsSave();
}

void onGramsPerRevChanged() {
  recompute(false);
  settingsSave();
}

}  // namespace Dosing
