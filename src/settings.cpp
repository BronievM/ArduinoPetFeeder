#include "settings.h"
#include "dosing.h"

Settings cfg;
Preferences prefs;

void settingsLoad() {
  prefs.begin("feeder", false);
  cfg.portionRev      = prefs.getFloat("portionRev", 3.0f);
  cfg.portionTargetG  = prefs.getFloat("portTgtG", 0);
  cfg.useRTC          = prefs.getBool("enRTC", false);
  cfg.useScale        = prefs.getBool("enScale", false);
  cfg.useSonar        = prefs.getBool("enSonar", false);
  cfg.calFactor       = prefs.getFloat("calFactor", -420.0f);
  cfg.scaleOffset     = prefs.getLong("scaleOffset", 0);
  cfg.scaleCalibrated = prefs.getBool("scaleCal", cfg.calFactor != 0 && cfg.calFactor != -420.0f);
  cfg.ledMode         = prefs.getInt("ledMode", 2);
  cfg.bowlSkipG       = prefs.getFloat("bowlSkipG", 0);
  cfg.otaAllowed      = prefs.getBool("otaOk", true);
  cfg.otaNotify       = prefs.getBool("otaNtf", false);
  cfg.setupDone       = prefs.getBool("setupDone", false);
  cfg.tlsVerify       = prefs.getBool("tlsVer", false);
  cfg.sonarEmptyCm    = prefs.getFloat("sonEmpty", 0);
  cfg.sonarFullCm     = prefs.getFloat("sonFull", 0);
  cfg.hopperCapacityG = prefs.getFloat("hopCapG", 1000.0f);
  cfg.gramsPerRev     = prefs.getFloat("gPerRev", 0);
  cfg.revsSinceRefill = prefs.getFloat("revSince", 0);
  cfg.lowAlertPct     = prefs.getInt("lowPct", 15);

  if (cfg.portionTargetG > Dosing::MAX_PORTION_G) cfg.portionTargetG = Dosing::MAX_PORTION_G;
  if (cfg.gramsPerRev > 0) {
    float maxRev = Dosing::MAX_PORTION_G / cfg.gramsPerRev;
    if (cfg.portionRev > maxRev) cfg.portionRev = maxRev;
  }
}

void settingsSave() {
  prefs.putFloat("portionRev", cfg.portionRev);
  prefs.putFloat("portTgtG", cfg.portionTargetG);
  prefs.putBool("enRTC", cfg.useRTC);
  prefs.putBool("enScale", cfg.useScale);
  prefs.putBool("enSonar", cfg.useSonar);
  prefs.putFloat("calFactor", cfg.calFactor);
  prefs.putLong("scaleOffset", cfg.scaleOffset);
  prefs.putBool("scaleCal", cfg.scaleCalibrated);
  prefs.putInt("ledMode", cfg.ledMode);
  prefs.putFloat("bowlSkipG", cfg.bowlSkipG);
  prefs.putBool("otaOk", cfg.otaAllowed);
  prefs.putBool("otaNtf", cfg.otaNotify);
  prefs.putBool("setupDone", cfg.setupDone);
  prefs.putBool("tlsVer", cfg.tlsVerify);
  prefs.putFloat("sonEmpty", cfg.sonarEmptyCm);
  prefs.putFloat("sonFull", cfg.sonarFullCm);
  prefs.putFloat("hopCapG", cfg.hopperCapacityG);
  prefs.putFloat("gPerRev", cfg.gramsPerRev);
  prefs.putFloat("revSince", cfg.revsSinceRefill);
  prefs.putInt("lowPct", cfg.lowAlertPct);
}

void settingsClearAll() {
  prefs.clear();
}
