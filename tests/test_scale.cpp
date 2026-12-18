#include <cassert>
#include "scale.h"
#include "settings.h"

int main() {
  Preferences stored;
  assert(stored.begin("feeder", false));
  stored.putLong("scaleOffset", 123456);
  stored.end();

  settingsLoad();
  cfg.useScale = true;
  g_digitalReadValue = LOW;
  Scale::begin();
  assert(Scale::enabled());
  assert(g_hxAppliedOffset == 123456);

  g_hxTareRaw = 234567;
  assert(Scale::tare());
  assert(cfg.scaleOffset == 234567);

  cfg = Settings();
  settingsLoad();
  assert(cfg.scaleOffset == 234567);

  g_hxRaw = 334567;
  assert(Scale::calibrate(100));
  assert(cfg.calFactor == 1000);
  assert(cfg.scaleCalibrated);
  cfg = Settings();
  settingsLoad();
  assert(cfg.calFactor == 1000);
}
